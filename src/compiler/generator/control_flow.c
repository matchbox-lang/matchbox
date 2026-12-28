#include "compiler/generator/control_flow.h"
#include "common/vector.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/query.h"
#include "compiler/generator/conversion.h"
#include "compiler/generator/emitter.h"
#include "compiler/generator/generator.h"
#include "compiler/generator/operand.h"
#include "compiler/generator/scope_cleanup.h"
#include "compiler/generator/type_layout.h"
#include "compiler/generator/value_ownership.h"
#include <stddef.h>
#include <stdint.h>

static void store_conditional_value(Compiler* compiler, Type type, int destination, Operand value)
{
    if (type.kind == TypeVoid) {
        return;
    }

    emit_operand_to_register(compiler, destination, value);
}

static Operand compile_branch_value(Compiler* compiler, ASTNode* ast, Type type, int destination, bool reference)
{
    Operand value;

    if (reference) {
        value = compile_converted_expression(compiler, ast, type, true);
    } else {
        value = compile_owned_expression(compiler, ast, type);
    }

    store_conditional_value(compiler, type, destination, value);

    return value;
}

static void compile_scoped_conditional_branch(
    Compiler* compiler, ASTNode* branch, Type type, int destination, bool reference)
{
    if (!branch) {
        return;
    }

    int register_count = compiler->register_count;

    compile_conditional_branch(compiler, branch, type, destination, reference);

    compiler->register_count = register_count;
}

static void compile_conditional_branches(
    Compiler* compiler, ASTNode* ast, int destination, bool reference, size_t else_jump)
{
    ASTNode* condition = ast->conditional.condition;
    Type type = get_node_representation(ast);

    if (condition->type == ASTBoolean) {
        ASTNode* branch = condition->boolean_literal.value ? ast->conditional.then_branch : ast->conditional.else_branch;

        compile_scoped_conditional_branch(compiler, branch, type, destination, reference);

        return;
    }

    compile_scoped_conditional_branch(compiler, ast->conditional.then_branch, type, destination, reference);

    if (!ast->conditional.else_branch) {
        patch_jump(compiler, else_jump);

        return;
    }

    size_t end_jump = emit_jump(compiler, OpJmp, 0);

    patch_jump(compiler, else_jump);
    compile_scoped_conditional_branch(compiler, ast->conditional.else_branch, type, destination, reference);
    patch_jump(compiler, end_jump);
}

Operand allocate_branch_result(Compiler* compiler, Type type)
{
    if (type.kind == TypeVoid) {
        return no_operand();
    }

    size_t slots = get_value_slot_count(type);
    int reg = allocate_registers(compiler, slots);
    bool cells = uses_value_cells(type.kind);
    Operand result = {reg, true, slots, cells, false, OwnedMembersNone};

    return result;
}

void begin_loop(Compiler* compiler, LoopJumps* loop)
{
    init_vector(&loop->breaks);
    init_vector(&loop->continues);

    loop->previous = compiler->loop_jumps;
    loop->block_cleanup = compiler->block_cleanup;
    compiler->loop_jumps = loop;
}

Operand compile_conditional(Compiler* compiler, ASTNode* ast, bool reference)
{
    ASTNode* condition_node = ast->conditional.condition;
    size_t else_jump = 0;

    if (condition_node->type != ASTBoolean) {
        Operand condition = compile_expression(compiler, condition_node, false);
        else_jump = emit_condition_jump(compiler, condition);
        
        release_operand(compiler, condition);
    }

    Type type = get_node_representation(ast);
    Operand result = allocate_branch_result(compiler, type);
    result.allocation = !reference && is_allocation_value(type);

    compile_conditional_branches(compiler, ast, result.reg, reference, else_jump);

    return result;
}

Operand compile_conditional_branch(Compiler* compiler, ASTNode* branch, Type type, int destination, bool reference)
{
    if (branch->type == ASTConditional) {
        return compile_branch_value(compiler, branch, type, destination, reference);
    }

    Vector* statements = &branch->compound.statements;

    if (type.kind == TypeVoid) {
        compile_block_level_statements(compiler, statements);

        return no_operand();
    }

    size_t count = count_vector(statements);

    for (size_t i = 0; i < count; i++) {
        bool discard = i + 1 < count;
        ASTNode* statement = get_vector_at(&branch->compound.statements, i);

        if (discard) {
            compile_statement(compiler, statement, true);

            continue;
        }

        return compile_branch_value(compiler, statement, type, destination, reference);
    }

    return no_operand();
}

Operand compile_logical_binary(Compiler* compiler, ASTNode* ast)
{
    Operand result = compile_expression(compiler, ast->binary.left_expr, false);
    Opcode opcode = OpBz;

    result = materialize_operand(compiler, result);

    if (ast->binary.operator.type == TokenKeywordOr) {
        opcode = OpBnz;
    }

    size_t end_jump = emit_jump(compiler, opcode, result.reg);
    Operand right = compile_expression(compiler, ast->binary.right_expr, false);

    emit_operand_mov(compiler, result.reg, right);
    release_operand(compiler, right);
    patch_jump(compiler, end_jump);

    return result;
}

void compile_loop_control(Compiler* compiler, ASTNode* ast)
{
    Vector* jumps = &compiler->loop_jumps->breaks;

    if (ast->type == ASTContinue) {
        jumps = &compiler->loop_jumps->continues;
    }

    emit_scope_cleanup(compiler, compiler->loop_jumps->block_cleanup);

    size_t position = emit_jump(compiler, OpJmp, 0);

    push_vector_item(jumps, (void*)(uintptr_t)position);
}

void compile_while(Compiler* compiler, ASTNode* ast)
{
    CodeObject* code = get_current_code_object(compiler);
    size_t start = count_code_object(code);
    int register_count = compiler->register_count;
    compiler->peephole_barrier = start;

    LoopJumps loop;

    begin_loop(compiler, &loop);

    Operand condition = compile_expression(compiler, ast->while_statement.condition, false);
    size_t exit_jump = emit_condition_jump(compiler, condition);

    release_operand(compiler, condition);
    compile_scoped_conditional_branch(compiler, ast->while_statement.body, (Type){.kind = TypeVoid}, 0, false);
    patch_loop_jumps(compiler, &loop.continues);
    emit_loop_jump(compiler, start);
    patch_jump(compiler, exit_jump);
    end_loop(compiler, &loop);

    compiler->register_count = register_count;
}

void end_loop(Compiler* compiler, LoopJumps* loop)
{
    patch_loop_jumps(compiler, &loop->breaks);
    free_vector(&loop->breaks);
    free_vector(&loop->continues);

    compiler->loop_jumps = loop->previous;
}

void patch_loop_jumps(Compiler* compiler, Vector* jumps)
{
    for (size_t i = 0; i < jumps->count; i++) {
        size_t position = (size_t)(uintptr_t)jumps->data[i];

        patch_jump(compiler, position);
    }
}
