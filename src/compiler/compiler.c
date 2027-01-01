#include "compiler/compiler.h"
#include "common/errors.h"
#include "common/vector.h"
#include "compiler/analyzer/aggregate_reference.h"
#include "compiler/analyzer/analyzer.h"
#include "compiler/analyzer/recovery.h"
#include "compiler/ast/ast.h"
#include "compiler/generator/emitter.h"
#include "compiler/generator/generator.h"
#include "compiler/generator/storage_layout.h"
#include "compiler/optimizer/ast_optimizer.h"
#include "compiler/optimizer/bytecode_optimizer.h"
#include "compiler/parser/parser.h"
#include "compiler/scope.h"
#include "runtime/code_object.h"
#include "runtime/function_object.h"
#include "runtime/module_object.h"
#include "runtime/string_object.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef void (*CompileStatements)(Compiler* compiler, Vector* nodes);

static void append_program_statement(Vector* statements, ASTNode* ast, bool declarations_only);

static void discard_repl_statements(Compiler* compiler, size_t start)
{
    Vector* statements = &compiler->ast->compound.statements;

    while (statements->count > start) {
        ASTNode* ast = pop_vector_item(statements);

        free_ast_node(ast);
    }

    compiler->statements.count = 0;
}

static bool contains_function(Vector* functions, ASTNode* ast)
{
    if (!ast) {
        return true;
    }

    return contains_vector_item(functions, ast);
}

static void truncate_compiled_functions(Vector* functions, size_t count)
{
    while (functions->count > count) {
        FunctionObject* function = pop_vector_item(functions);

        free_function_object(function);
    }
}

static void discard_abandoned_functions(Compiler* compiler, Vector* functions)
{
    Vector* references = &compiler->function_references;
    size_t count = 0;

    while (count < references->count && contains_function(functions, references->data[count])) {
        count++;
    }

    truncate_compiled_functions(&compiler->module->functions, count);

    references->count = count;
}

static void recover_function_results(Compiler* compiler, const StorageLayout* previous)
{
    for (size_t i = 0; i < compiler->function_references.count; i++) {
        ASTNode* function = compiler->function_references.data[i];
        OwnedMembers members = get_function_result_owned_members(previous, function);

        set_function_result_owned_members(&compiler->layout, function, members);
    }
}

static void recover_global(Compiler* compiler, const StorageLayout* previous, ASTNode* binding)
{
    bool allocation = has_binding_allocation(previous, binding);

    assign_global_position(&compiler->layout, binding, &compiler->module->global_count);
    set_binding_allocation(&compiler->layout, binding, allocation);
}

static void recover_storage_layout(Compiler* compiler)
{
    StorageLayout previous = compiler->layout;
    compiler->module->global_count = 0;

    init_storage_layout(&compiler->layout);

    for (size_t i = 0; i < previous.globals.count; i++) {
        recover_global(compiler, &previous, previous.globals.data[i]);
    }

    recover_function_results(compiler, &previous);
    free_storage_layout(&previous);
}

static void recover_compiler(Compiler* compiler)
{
    Vector functions;

    rebuild_analyzer(&compiler->analyzer, &compiler->repl_submission_boundaries, &functions);
    discard_abandoned_functions(compiler, &functions);
    free_vector(&functions);
    recover_storage_layout(compiler);

    compiler->function = compiler->module->functions.data[0];
    compiler->register_count = 0;
    compiler->frame_base_count = 0;
    compiler->peephole_barrier = 0;
    compiler->loop_jumps = NULL;
    compiler->block_cleanup = NULL;
    compiler->result_owned_members = OwnedMembersNone;
    compiler->function->max_stack_count = 0;
}

static void prepend_initializers(CodeObject* code, const CodeObject* initializers)
{
    size_t size = initializers->count;

    if (!size) {
        return;
    }

    reserve_code_object(code, code->count + size);
    memmove(code->data + size, code->data, code->count);
    memcpy(code->data, initializers->data, size);

    code->count += size;
}

static void compile_statement_bytecode(Compiler* compiler, CompileStatements compile_statements)
{
    CodeObject* code = get_current_code_object(compiler);

    compiler->function->max_stack_count = 0;
    clear_code_object(code);
    clear_code_object(&compiler->initializers);

    compiler->peephole_barrier = 0;
    compiler->loop_jumps = NULL;
    compiler->block_cleanup = NULL;

    if (compile_statements) {
        compiler->statement_index = 0;
        compile_statements(compiler, &compiler->statements);
    }

    if (!compiler->repl_mode || !compile_statements) {
        compile_global_cleanup(compiler, &compiler->layout.globals);
    }

    emit_hlt(compiler);
    prepend_initializers(code, &compiler->initializers);
    optimize_bytecode(compiler->module, code, compiler->register_count);
}

static bool has_unused_compiled_functions(Compiler* compiler)
{
    bool unused = false;

    for (size_t i = 1; i < compiler->function_references.count; i++) {
        ASTNode* ast = compiler->function_references.data[i];
        unused = unused || (ast && !ast->function_definition.call_count);
    }

    return unused;
}

static void discard_compiled_functions(Compiler* compiler)
{
    truncate_compiled_functions(&compiler->module->functions, 1);

    compiler->function_references.count = 1;
    compiler->module->global_count = 0;
    compiler->layout.globals.count = 0;
    compiler->function->max_stack_count = 0;
    compiler->register_count = 0;
    compiler->frame_base_count = 0;
}

static void eliminate_compile_time_functions(Compiler* compiler)
{
    if (compiler->repl_mode) {
        return;
    }

    mark_reachable_functions(&compiler->statements);

    if (!has_unused_compiled_functions(compiler)) {
        return;
    }

    discard_compiled_functions(compiler);
    compile_statement_bytecode(compiler, compile_top_level_statements);
}

static void append_imported_statements(Vector* statements, ASTNode* file, bool declarations_only)
{
    Vector* nodes = &file->compound.statements;

    for (size_t i = 0; i < nodes->count; i++) {
        append_program_statement(statements, nodes->data[i], declarations_only);
    }
}

static void append_program_statement(Vector* statements, ASTNode* ast, bool declarations_only)
{
    if (ast->type == ASTUse && ast->use.source) {
        append_imported_statements(statements, ast->use.file, declarations_only);
    }

    bool declaration = ast->type == ASTFunctionDefinition || ast->type == ASTBinding || ast->type == ASTTestBlock;

    if (!declarations_only || declaration) {
        push_vector_item(statements, ast);
    }
}

static ASTNode* get_selected_test(Compiler* compiler)
{
    Vector* nodes = &compiler->ast->compound.statements;

    if (compiler->test_index >= nodes->count) {
        fatal_error("Test block index is out of range");
    }

    ASTNode* ast = nodes->data[compiler->test_index];

    if (ast->type != ASTTestBlock) {
        fatal_error("Selected statement is not a test block");
    }

    return ast->test_block.function;
}

static void append_test_call(Compiler* compiler)
{
    ASTNode* test = get_selected_test(compiler);
    StringObject* id = test->function_definition.id;
    Token token = test->function_definition.token;
    token.chars = id->chars;
    token.length = id->length;

    ASTNode* call = create_function_call_node(token);
    call->function_call.symbol = test;
    call->function_call.scope = compiler->ast->compound.scope;

    push_vector_item(&compiler->ast->compound.statements, call);
    push_vector_item(&compiler->statements, call);
}

static void collect_statements(Compiler* compiler, size_t start)
{
    Vector* nodes = &compiler->ast->compound.statements;
    compiler->statements.count = 0;

    for (size_t i = start; i < nodes->count; i++) {
        bool declarations_only = compiler->test_mode && i >= compiler->test_index;

        append_program_statement(&compiler->statements, nodes->data[i], declarations_only);
    }

    if (compiler->test_mode) {
        append_test_call(compiler);
    }
}

static bool compile_source(Compiler* compiler, const char* source, CompileStatements compile_statements)
{
    if (!compiler->module) {
        return false;
    }

    compiler->repl_mode = compile_statements == compile_repl_statements;

    size_t start = count_vector(&compiler->ast->compound.statements);

    compiler->parser.files = compiler->analyzer.files;

    if (!parse(&compiler->parser, source)) {
        return false;
    }

    if (compiler->parser.stack_size) {
        compiler->module->stack_size = compiler->parser.stack_size;
    }

    analyze(&compiler->analyzer, start, compiler->repl_mode);

    collect_statements(compiler, start);
    optimize_ast(&compiler->statements);

    if (compile_statements == compile_top_level_statements) {
        remove_discarded_reads(&compiler->statements);
        mark_reachable_functions(&compiler->statements);
    }

    compile_statement_bytecode(compiler, compile_statements);
    eliminate_compile_time_functions(compiler);

    return true;
}

bool compile(Compiler* compiler, const char* source)
{
    return compile_source(compiler, source, compile_top_level_statements);
}

CompileResult compile_repl(Compiler* compiler, const char* source)
{
    ErrorContext context;
    size_t stack_size = compiler->module->stack_size;
    size_t globals = compiler->layout.globals.count;
    size_t start = compiler->ast->compound.statements.count;

    begin_error_context(&context, NULL);

    if (setjmp(context.jump) != 0) {
        end_error_context(&context);
        discard_repl_statements(compiler, start);

        compiler->module->stack_size = stack_size;
        compiler->layout.globals.count = globals;

        recover_compiler(compiler);

        return CompileError;
    }

    bool complete = compile_source(compiler, source, compile_repl_statements);

    end_error_context(&context);

    if (!complete) {
        discard_repl_statements(compiler, start);

        return CompileIncomplete;
    }

    size_t end = compiler->ast->compound.statements.count;

    if (end > start) {
        push_vector_item(&compiler->repl_submission_boundaries, (void*)(uintptr_t)end);
    }

    return CompileSuccess;
}

void compile_repl_cleanup(Compiler* compiler)
{
    compiler->register_count = 0;

    compile_statement_bytecode(compiler, NULL);
}

bool compile_test(Compiler* compiler, const char* source, size_t test_index)
{
    compiler->test_mode = true;
    compiler->test_index = test_index;

    return compile_source(compiler, source, compile_top_level_statements);
}

void free_compiler(Compiler* compiler)
{
    free_code_object(&compiler->initializers);
    free_storage_layout(&compiler->layout);
    free_vector(&compiler->function_references);
    free_vector(&compiler->repl_submission_boundaries);
    free_vector(&compiler->statements);
    free_ast_node(compiler->ast);
    free_tuple_types(&compiler->analyzer.tuple_types);
    free_vector_items(&compiler->analyzer.array_types);
    free_vector(&compiler->analyzer.escaping_allocations);
    free_vector_items(&compiler->analyzer.enum_types);
    free_vector_items(&compiler->analyzer.nominal_types);
    free_aggregate_reference_states(&compiler->analyzer);
}

void init_compiler(Compiler* compiler, ModuleObject* module)
{
    init_code_object(&compiler->initializers);
    init_storage_layout(&compiler->layout);
    init_vector(&compiler->function_references);
    init_vector(&compiler->statements);
    init_vector(&compiler->repl_submission_boundaries);

    for (size_t i = 0; i < count_vector(&module->functions); i++) {
        push_vector_item(&compiler->function_references, NULL);
    }

    Scope* scope = create_scope(NULL);
    ASTNode* ast = create_compound_node(scope);

    init_parser(&compiler->parser, ast);
    init_analyzer(&compiler->analyzer, ast);

    compiler->module = module;
    compiler->function = get_vector_at(&module->functions, 0);
    compiler->ast = ast;
    compiler->peephole_barrier = 0;
    compiler->loop_jumps = NULL;
    compiler->block_cleanup = NULL;
    compiler->register_count = 0;
    compiler->frame_base_count = 0;
    compiler->repl_mode = false;
    compiler->result_owned_members = OwnedMembersNone;
    compiler->test_mode = false;
    compiler->test_index = 0;
}
