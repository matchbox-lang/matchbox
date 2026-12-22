#include "compiler/generator/generator.h"
#include "builtin/builtin.h"
#include "common/errors.h"
#include "common/vector.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/generator/array.h"
#include "compiler/generator/constant.h"
#include "compiler/generator/constructor.h"
#include "compiler/generator/control_flow.h"
#include "compiler/generator/emitter.h"
#include "compiler/generator/expression.h"
#include "compiler/generator/function.h"
#include "compiler/generator/index.h"
#include "compiler/generator/iteration.h"
#include "compiler/generator/match.h"
#include "compiler/generator/memory.h"
#include "compiler/generator/operand.h"
#include "compiler/generator/scope_cleanup.h"
#include "compiler/generator/slice.h"
#include "compiler/generator/storage_layout.h"
#include "compiler/generator/tuple.h"
#include "compiler/generator/value_ownership.h"
#include "compiler/generator/variable.h"
#include "runtime/function_object.h"
#include <stddef.h>
#include <stdint.h>

static _Noreturn void unresolved_repl_expression_type_error(void)
{
    fatal_error("Cannot display expression with an unresolved type");
}

static bool compile_discarded_elements(Compiler* compiler, Vector* elements)
{
    for (size_t i = 0; i < elements->count; i++) {
        compile_expression(compiler, elements->data[i], true);
    }

    return true;
}

static bool compile_discarded_prefix(Compiler* compiler, ASTNode* ast)
{
    if (ast->prefix.operator.type == TokenKeywordConst) {
        return false;
    }

    compile_expression(compiler, ast->prefix.expr, true);

    return true;
}

static bool compile_discarded_array_binary(Compiler* compiler, ASTNode* ast)
{
    Type left_type = get_node_representation(ast->binary.left_expr);
    TokenType operator_type = ast->binary.operator.type;
    bool division = operator_type == TokenSlash || operator_type == TokenPercent;
    Type operand_type = ast->binary.operand_type;
    operand_type = get_type_representation(operand_type);

    if (!is_array_type(left_type.kind) || operand_type.kind == TypeTuple
        || (division && is_integer_type(operand_type.kind))) {
        return false;
    }

    compile_expression(compiler, ast->binary.left_expr, true);
    compile_expression(compiler, ast->binary.right_expr, true);

    return true;
}

static bool compile_discarded_expression(Compiler* compiler, ASTNode* ast)
{
    switch (ast->type) {
        case ASTBinary:
            return compile_discarded_array_binary(compiler, ast);
        case ASTArray:
            return compile_discarded_elements(compiler, &ast->array.elements);
        case ASTTuple:
            return compile_discarded_elements(compiler, &ast->tuple.elements);
        case ASTBoolean:
        case ASTCharacter:
        case ASTFloat:
        case ASTInteger:
        case ASTString:
        case ASTIdentifier:
            return true;
        case ASTPrefix:
            return compile_discarded_prefix(compiler, ast);
        default:
            return false;
    }
}

static Operand compile_value_expression(Compiler* compiler, ASTNode* ast)
{
    switch (ast->type) {
        case ASTSlice:
            return compile_slice(compiler, ast);
        case ASTArray:
            return compile_array(compiler, ast);
        case ASTTuple:
            return compile_tuple(compiler, ast);
        case ASTIndex:
            return compile_index(compiler, ast);
        case ASTBinary:
            return compile_binary(compiler, ast);
        case ASTString:
            return compile_string(compiler, ast);
        case ASTCharacter:
            return compile_character(compiler, ast);
        case ASTBoolean:
            return compile_boolean(compiler, ast);
        case ASTConditional:
            return compile_conditional(compiler, ast, false);
        case ASTMatch:
            return compile_match(compiler, ast, false);
        case ASTConstructorCall:
            return compile_constructor_call(compiler, ast);
        case ASTBuiltinConstant:
            return compile_value_expression(compiler, ast->builtin_constant.literal);
        case ASTFloat:
            return compile_float(compiler, ast);
        case ASTInteger:
            return compile_integer_value(compiler, ast->integer_literal.value, ast->integer_literal.type_id);
        case ASTPrefix:
            return compile_prefix(compiler, ast);
        case ASTIdentifier:
            return compile_identifier(compiler, ast);
        default:
            return no_operand();
    }
}

static void compile_test_block(Compiler* compiler, ASTNode* ast)
{
    if (!compiler->test_mode) {
        return;
    }

    compile_function_definition(compiler, ast->test_block.function);
}

static void finish_top_level_statement(Compiler* compiler, ASTNode* ast)
{
    if (ast->type != ASTBinding) {
        return;
    }

    size_t slots = get_node_slot_count(ast);
    size_t position = get_global_position(&compiler->layout, ast);
    size_t count = position + slots;

    if (count > (size_t)UINT16_MAX + 1) {
        global_index_overflow_error();
    }

    compiler->module->global_count = count;
}

static bool should_display_repl_statement(ASTNode* ast, bool is_last)
{
    if (!is_last || !is_expression_statement(ast)) {
        return false;
    }

    Type type = get_node_representation(ast);

    return type.kind != TypeVoid;
}

static void compile_repl_print(Compiler* compiler, ASTNode* ast, Operand value)
{
    Type argument_type = get_node_representation(ast);
    void* items[] = {ast};
    Vector args = {.data = items, .capacity = 1, .count = 1};
    const Builtin* builtin = resolve_builtin("print", &argument_type, 1);
    size_t position = find_builtin_call_position(compiler, builtin, &args);

    if (position == SIZE_MAX) {
        position = add_builtin_call(compiler, builtin, &args);
    }

    FunctionObject* function = get_vector_at(&compiler->module->functions, position);

    compile_call_with_argument(compiler, function, position, value, true);
}

static void compile_repl_statement(Compiler* compiler, ASTNode* ast, bool is_last)
{
    bool display = should_display_repl_statement(ast, is_last);

    if (display && get_node_representation(ast).kind == TypeUnknown) {
        unresolved_repl_expression_type_error();
    }

    Operand value = compile_statement(compiler, ast, !display);

    if (!display) {
        return;
    }

    if (!value.allocation) {
        compile_repl_print(compiler, ast, value);

        return;
    }

    Operand argument = value;
    argument.temporary = false;

    compile_repl_print(compiler, ast, argument);
    discard_value(compiler, value);
}

static bool falls_through(const ASTNode* statement)
{
    return statement->type != ASTReturn && statement->type != ASTBreak && statement->type != ASTContinue;
}

static void compile_block(Compiler* compiler, BlockCleanup* block)
{
    while (block->count < block->nodes->count) {
        ASTNode* statement = get_vector_at(block->nodes, block->count);

        compile_statement(compiler, statement, true);

        block->count++;
    }
}

void compile_block_level_statements(Compiler* compiler, Vector* nodes)
{
    BlockCleanup block = {.previous = compiler->block_cleanup, .nodes = nodes};

    compiler->block_cleanup = &block;

    compile_block(compiler, &block);

    ASTNode* last = block.count ? nodes->data[block.count - 1] : NULL;

    if (last && falls_through(last)) {
        emit_scope_cleanup(compiler, block.previous);
    }

    compiler->block_cleanup = block.previous;
}

void compile_block_with_bindings(Compiler* compiler, const Vector* bindings, Vector* nodes)
{
    const BlockCleanup* outer = compiler->block_cleanup;
    BlockCleanup prefix = {.previous = outer, .nodes = bindings, .count = bindings->count};
    BlockCleanup block = {.previous = &prefix, .nodes = nodes};

    compiler->block_cleanup = &block;
    compile_block(compiler, &block);

    ASTNode* last = block.count ? nodes->data[block.count - 1] : NULL;

    if (!last || falls_through(last)) {
        emit_scope_cleanup(compiler, outer);
    }

    compiler->block_cleanup = outer;
}

static void discard_expression_result(Compiler* compiler, ASTNode* ast, Operand value)
{
    Type type = get_node_representation(ast);

    if (type.kind == TypeTuple && value.owned_members != OwnedMembersNone) {
        emit_tuple_cleanup(compiler, type, value.reg, value.owned_members);
    }

    discard_value(compiler, value);
}

Operand compile_expression(Compiler* compiler, ASTNode* ast, bool discard)
{
    if (discard && compile_discarded_expression(compiler, ast)) {
        return no_operand();
    }

    if (ast->type == ASTBuiltinCall) {
        return compile_builtin_call(compiler, ast, discard);
    }

    if (ast->type == ASTFunctionCall) {
        return compile_function_call(compiler, ast, discard);
    }

    Operand result = compile_value_expression(compiler, ast);

    if (discard) {
        discard_expression_result(compiler, ast, result);

        return no_operand();
    }

    return result;
}

static Operand compile_temporary_reference(Compiler* compiler, ASTNode* ast)
{
    Operand value = compile_expression(compiler, ast, false);
    int value_register = allocate_registers(compiler, value.slots);

    emit_operand_mov(compiler, value_register, value);
    emit_instruction(compiler, OpRefl, value.reg, value_register, 0);

    return make_operand(value.reg, true);
}

static Operand compile_prefix_reference(Compiler* compiler, ASTNode* expression)
{
    if (expression->type == ASTIndex) {
        return compile_index_address(compiler, expression, NULL);
    }

    return reference_variable(compiler, expression->identifier.symbol);
}

static Operand compile_reference_call(Compiler* compiler, ASTNode* ast)
{
    uint16_t position = get_function_position(compiler, ast->function_call.symbol);
    FunctionObject* function = get_vector_at(&compiler->module->functions, position);
    Vector* params = &ast->function_call.symbol->function_definition.params;

    return compile_call(compiler, function, position, &ast->function_call.args, params, false);
}

Operand compile_reference_expression(Compiler* compiler, ASTNode* ast)
{
    Type type = get_node_representation(ast);

    if (ast->type == ASTConstructorCall && get_reference_type(ast) != RefNone) {
        return compile_reference_expression(compiler, ast->constructor_call.expr);
    }

    if (ast->type == ASTIndex && get_reference_type(ast) != RefNone) {
        return compile_tuple_index(compiler, ast, true);
    }

    if (is_slice_type(type.kind)) {
        return compile_expression(compiler, ast, false);
    }

    if (ast->type == ASTConditional) {
        return compile_conditional(compiler, ast, true);
    }

    if (ast->type == ASTMatch) {
        return compile_match(compiler, ast, true);
    }

    if (get_reference_type(ast) == RefNone && ast->type != ASTIdentifier) {
        return compile_temporary_reference(compiler, ast);
    }

    if (ast->type == ASTPrefix) {
        return compile_prefix_reference(compiler, ast->prefix.expr);
    }

    if (ast->type == ASTIdentifier) {
        return reference_variable(compiler, ast->identifier.symbol);
    }

    if (ast->type == ASTFunctionCall) {
        return compile_reference_call(compiler, ast);
    }

    return no_operand();
}

void compile_global_cleanup(Compiler* compiler, Vector* nodes)
{
    for (size_t i = nodes->count; i > 0; i--) {
        ASTNode* binding = get_vector_at(nodes, i - 1);

        if (!is_binding_node(binding) || !has_binding_allocation(&compiler->layout, binding)) {
            continue;
        }

        emit_binding_cleanup(compiler, binding);
    }
}

void compile_repl_statements(Compiler* compiler, Vector* nodes)
{
    size_t count = count_vector(nodes);

    while (compiler->statement_index < count) {
        ASTNode* ast = nodes->data[compiler->statement_index++];
        bool is_last = compiler->statement_index == count;

        compile_repl_statement(compiler, ast, is_last);
        finish_top_level_statement(compiler, ast);
    }
}

Operand compile_statement(Compiler* compiler, ASTNode* ast, bool discard)
{
    switch (ast->type) {
        case ASTIndexAssignment:
            compile_index_assignment(compiler, ast);
            return no_operand();
        case ASTAssignment:
            compile_assignment(compiler, ast);
            return no_operand();
        case ASTBuiltinCall:
            return compile_builtin_call(compiler, ast, discard);
        case ASTFunctionCall:
            return compile_function_call(compiler, ast, discard);
        case ASTTestBlock:
            compile_test_block(compiler, ast);
            return no_operand();
        case ASTFunctionDefinition:
            compile_function_definition(compiler, ast);
            return no_operand();
        case ASTFor:
            compile_for(compiler, ast);
            return no_operand();
        case ASTBreak:
        case ASTContinue:
            compile_loop_control(compiler, ast);
            return no_operand();
        case ASTWhile:
            compile_while(compiler, ast);
            return no_operand();
        case ASTReturn:
            compile_return_statement(compiler, ast);
            return no_operand();
        case ASTBinding:
            compile_binding(compiler, ast);
            return no_operand();
        default:
            return compile_expression(compiler, ast, discard);
    }
}

void compile_top_level_statements(Compiler* compiler, Vector* nodes)
{
    size_t count = count_vector(nodes);

    while (compiler->statement_index < count) {
        ASTNode* ast = nodes->data[compiler->statement_index++];

        compile_statement(compiler, ast, true);
        finish_top_level_statement(compiler, ast);
    }
}
