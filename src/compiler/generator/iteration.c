#include "compiler/generator/iteration.h"
#include "builtin/builtin.h"
#include "common/array_type.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/query.h"
#include "compiler/generator/aggregate.h"
#include "compiler/generator/array.h"
#include "compiler/generator/constant.h"
#include "compiler/generator/control_flow.h"
#include "compiler/generator/conversion.h"
#include "compiler/generator/emitter.h"
#include "compiler/generator/expression.h"
#include "compiler/generator/function.h"
#include "compiler/generator/generator.h"
#include "compiler/generator/index.h"
#include "compiler/generator/memory.h"
#include "compiler/generator/opcode.h"
#include "compiler/generator/operand.h"
#include "compiler/generator/scope_cleanup.h"
#include "compiler/generator/storage_layout.h"
#include "compiler/generator/type_layout.h"
#include "compiler/generator/value_ownership.h"
#include "runtime/module_object.h"
#include <stddef.h>
#include <stdint.h>

typedef struct ForOperands
{
    Operand source;
    Operand offset;
    Operand end;
    Operand index;
    size_t stride;
    size_t step;
    bool indirect;
    bool range;
    bool stepped;
    Type counter_type;
    Operand increment;
    Operand direction;
} ForOperands;

static size_t get_for_limit(ForOperands* loop, Type type)
{
    Type element = get_type_representation(type.array->element_type);

    loop->indirect = type.array->reference != RefNone && !is_slice_type(element.kind);
    loop->stride = get_array_stride(type.array);
    loop->step = loop->stride;

    if (loop->stride) {
        return get_type_storage_size(type);
    }

    loop->step = 1;

    return type.array->count;
}

static void compile_for_index(Compiler* compiler, ASTNode* index, ForOperands* loop)
{
    loop->index = loop->offset;

    if (!index) {
        return;
    }

    if (loop->step != 1 || loop->range) {
        loop->index = compile_usize_literal(compiler, 0);
        loop->index.temporary = false;
    }

    int reg = loop->index.reg;

    if (index->binding.address_taken) {
        size_t slots = get_node_slot_count(index);
        reg = allocate_registers(compiler, slots);
    }

    set_register_position(&compiler->layout, index, reg);
}

static ForOperands compile_for_operands(Compiler* compiler, ASTNode* ast, Type type)
{
    ForOperands loop = {.counter_type = {.kind = TypeUsize}};
    loop.source = compile_expression(compiler, ast->for_statement.array, false);
    loop.source = materialize_operand(compiler, loop.source);
    size_t limit = get_for_limit(&loop, type);
    loop.offset = compile_usize_literal(compiler, 0);
    loop.offset.temporary = false;

    if (is_slice_type(type.kind)) {
        Operand length = make_operand(loop.source.reg + 1, false);
        loop.end = materialize_operand(compiler, length);

        scale_index(compiler, loop.end, loop.step);
    } else {
        loop.end = compile_usize_literal(compiler, limit);
    }

    loop.end.temporary = false;

    compile_for_index(compiler, ast->for_statement.index, &loop);

    return loop;
}

static Operand compile_for_element_address(Compiler* compiler, const ForOperands* loop)
{
    Operand address = loop->source;
    address.temporary = false;
    address.allocation = false;
    address = materialize_operand(compiler, address);

    if (!loop->stride) {
        return address;
    }

    Opcode opcode = get_integer_opcode(TypeUsize, IntAdd);

    reserve_pointer_padding(compiler);
    emit_instruction(compiler, opcode, address.reg, address.reg, loop->offset.reg);
    release_pointer_padding(compiler);

    return address;
}

static Operand compile_for_array_element(Compiler* compiler, const ForOperands* loop, Type type)
{
    Operand address = compile_for_element_address(compiler, loop);
    const Builtin* builtin = resolve_builtin("copy", &type, 1);

    return emit_array_copy(compiler, builtin, type, address, false);
}

static Operand compile_for_tuple_element(Compiler* compiler, const ForOperands* loop, Type type)
{
    size_t slots = get_value_slot_count(type);
    int reg = compiler->register_count;

    if (!slots) {
        return make_typed_operand(reg, true, type);
    }

    Operand address = compile_for_element_address(compiler, loop);
    Operand value = load_memory_slots(compiler, address, 0, type);
    const Builtin* builtin = resolve_builtin("copy", &type, 1);
    Operand result = emit_aggregate_copy(compiler, builtin, type, value);

    emit_operand_mov(compiler, reg, result);

    result.reg = reg;
    compiler->register_count = reg + slots;

    return result;
}

static Operand compile_for_element(Compiler* compiler, const ForOperands* loop, Type type)
{
    type = get_type_representation(type);

    if (loop->range) {
        return loop->offset;
    }

    if (loop->indirect) {
        Type pointer = {.kind = TypeUsize};
        Operand address = load_memory_value(compiler, loop->source, loop->offset, pointer);
        address.temporary = true;
        Operand value = dereference_operand(compiler, address, type);

        return own_value(compiler, value, type);
    }

    if (is_inline_aggregate(type.kind)) {
        return compile_for_tuple_element(compiler, loop, type);
    }

    if (is_array_type(type.kind)) {
        return compile_for_array_element(compiler, loop, type);
    }

    Operand value = load_memory_value(compiler, loop->source, loop->offset, type);
    value.temporary = true;

    return value;
}

static void compile_for_value(Compiler* compiler, ASTNode* binding, const ForOperands* loop, Type type)
{
    if (!binding->binding.read_count && !binding->binding.address_taken) {
        record_binding_allocation(compiler, binding, false);

        return;
    }

    Type destination = binding->binding.type_id;
    Operand value = compile_for_element(compiler, loop, type);
    value = convert_operand(compiler, value, type, destination);
    int reg = get_register_position(&compiler->layout, binding);

    bool owns_storage = value.allocation || value.owned_members != OwnedMembersNone;

    record_binding_allocation(compiler, binding, owns_storage);
    emit_operand_to_register(compiler, reg, value);
    release_operand(compiler, value);
}

static void compile_for_index_value(Compiler* compiler, ASTNode* index, const ForOperands* loop)
{
    if (!index || !index->binding.address_taken) {
        return;
    }

    int reg = get_register_position(&compiler->layout, index);

    emit_operand_to_register(compiler, reg, loop->index);
}

static Operand emit_range_order(Compiler* compiler, Type type, Operand left, Operand right)
{
    if (!is_float_type(type.kind)) {
        return emit_binary_operator(compiler, TokenSpaceship, type, left, right);
    }

    Operand greater = emit_numeric_comparison(compiler, TokenGreater, type, left, right);
    Operand less = emit_numeric_comparison(compiler, TokenLess, type, left, right);

    return emit_binary_operands(compiler, IntSub, (Type){.kind = TypeI32}, greater, less);
}

static Operand compare_range_direction(Compiler* compiler, const ForOperands* loop, Operand target)
{
    Type type = loop->counter_type;
    Operand order = emit_range_order(compiler, type, target, loop->offset);
    Type integer = {.kind = TypeI32};

    return emit_numeric_comparison(compiler, TokenEqualEqual, integer, order, loop->direction);
}

static void advance_numeric_range(Compiler* compiler, const ForOperands* loop)
{
    Type type = loop->counter_type;
    Operand next = emit_binary_operator(compiler, TokenPlus, type, loop->offset, loop->increment);
    next.temporary = false;

    Operand progress = compare_range_direction(compiler, loop, next);
    size_t exit = emit_condition_jump(compiler, progress);

    push_vector_item(&compiler->loop_jumps->breaks, (void*)(uintptr_t)exit);
    emit_operand_mov(compiler, loop->offset.reg, next);
    compiler->register_count = next.reg;
}

static void advance_for(Compiler* compiler, const ForOperands* loop)
{
    if (loop->stepped) {
        advance_numeric_range(compiler, loop);
    } else if (loop->range) {
        TypeKind kind = loop->counter_type.kind;
        Opcode add = get_width_opcode(kind, OpAddiI64, OpAddiI32, OpAddiI16, OpAddiI8);

        emit_instruction(compiler, add, loop->offset.reg, loop->offset.reg, 1);
    } else {
        advance_offset(compiler, loop->offset, loop->step);
    }

    if (loop->index.reg != loop->offset.reg) {
        advance_offset(compiler, loop->index, 1);
    }
}

static void compile_for_backedge(Compiler* compiler, const ForOperands* loop, size_t start)
{
    Operand condition;
    size_t jump;

    if (loop->stepped) {
        condition = compare_range_direction(compiler, loop, loop->end);
        jump = emit_jump(compiler, OpBnz, condition.reg);
    } else if (is_64_bit_integer_type(loop->counter_type.kind)) {
        condition = emit_comparison(compiler, OpCmpU64, loop->offset, loop->end);
        jump = emit_jump(compiler, OpBnz, condition.reg);
    } else {
        Type type = loop->counter_type;
        condition = emit_binary_operator(compiler, TokenEqualEqual, type, loop->offset, loop->end);
        jump = emit_condition_jump(compiler, condition);
    }

    patch_jump_to(compiler, jump, start);
    release_operand(compiler, condition);
}

static void allocate_for_binding(Compiler* compiler, ASTNode* binding)
{
    size_t slots = get_node_slot_count(binding);
    int reg = allocate_registers(compiler, slots);

    set_register_position(&compiler->layout, binding, reg);
}

static void compile_for_body(Compiler* compiler, ASTNode* ast, const ForOperands* operands, Type element_type)
{
    int body_register_count = compiler->register_count;
    LoopJumps loop;

    begin_loop(compiler, &loop);

    CodeObject* code = get_current_code_object(compiler);
    size_t start = count_code_object(code);
    compiler->peephole_barrier = start;

    compile_for_index_value(compiler, ast->for_statement.index, operands);
    compile_for_value(compiler, ast->for_statement.value, operands, element_type);
    compile_block_with_binding(compiler, ast->for_statement.value, &ast->for_statement.body->compound.statements);

    compiler->register_count = body_register_count;

    patch_loop_jumps(compiler, &loop.continues);
    advance_for(compiler, operands);
    compile_for_backedge(compiler, operands, start);
    end_loop(compiler, &loop);
}

static ForOperands compile_range_operands(Compiler* compiler, ASTNode* ast)
{
    Type type = {.kind = ast->for_statement.range_kind};
    ForOperands loop = {.range = true, .counter_type = type};

    loop.offset = compile_converted_expression(compiler, ast->for_statement.array, type, false);
    loop.offset = materialize_operand(compiler, loop.offset);
    loop.offset.temporary = false;
    loop.end = compile_converted_expression(compiler, ast->for_statement.end, type, false);
    loop.end = materialize_operand(compiler, loop.end);
    loop.end.temporary = false;

    compile_for_index(compiler, ast->for_statement.index, &loop);

    return loop;
}

static void validate_range_direction(Compiler* compiler, Operand direction)
{
    size_t valid = emit_jump(compiler, OpBnz, direction.reg);
    const char message[] = "Range step must be positive or negative";
    size_t position = add_string_constant(compiler->module, message, sizeof(message) - 1);
    int reg = emit_ldc(compiler, position);
    Operand arguments[] = {direction, make_operand(reg, true)};
    Type types[] = {{.kind = TypeBool}, {.kind = TypeString}};
    const Builtin* check = resolve_builtin("assert", types, 2);

    emit_builtin_operands(compiler, check, types, arguments, 2, true);
    patch_jump(compiler, valid);
}

static Operand compile_range_direction(Compiler* compiler, Type type, Operand step)
{
    Operand zero;

    if (is_float_type(type.kind)) {
        zero = compile_float_value(compiler, 0, type);
        zero.temporary = false;
    } else {
        zero = compile_integer_value(compiler, 0, type);
    }

    Operand direction = emit_range_order(compiler, type, step, zero);
    direction.temporary = false;

    validate_range_direction(compiler, direction);

    return direction;
}

static ForOperands compile_numeric_range(Compiler* compiler, ASTNode* ast, Type type)
{
    ForOperands loop = {.range = true, .stepped = true, .counter_type = type};
    Operand source = compile_expression(compiler, ast->for_statement.array, false);
    source = materialize_operand(compiler, source);

    loop.offset = make_typed_operand(source.reg, false, type);
    loop.end = make_typed_operand(source.reg + loop.offset.slots, false, type);
    loop.increment = make_typed_operand(loop.end.reg + loop.end.slots, false, type);
    loop.direction = compile_range_direction(compiler, type, loop.increment);

    compile_for_index(compiler, ast->for_statement.index, &loop);

    return loop;
}

static ForOperands compile_for_header(Compiler* compiler, ASTNode* ast, Type type, Type* element_type)
{
    if (ast->for_statement.end) {
        *element_type = (Type){.kind = ast->for_statement.range_kind};

        return compile_range_operands(compiler, ast);
    }

    Type source = get_node_data_type(ast->for_statement.array);
    *element_type = get_range_element_type(source);

    if (element_type->kind != TypeUnknown) {
        return compile_numeric_range(compiler, ast, *element_type);
    }

    *element_type = type.array->element_type;

    return compile_for_operands(compiler, ast, type);
}

static size_t compile_for_entry(Compiler* compiler, const ForOperands* operands)
{
    Type type = operands->counter_type;
    Operand condition;

    if (operands->stepped) {
        condition = compare_range_direction(compiler, operands, operands->end);
    } else {
        condition = emit_binary_operator(compiler, TokenLess, type, operands->offset, operands->end);
    }

    size_t skip = emit_condition_jump(compiler, condition);

    release_operand(compiler, condition);

    return skip;
}

static void record_for_source(Compiler* compiler, ASTNode* ast, Operand source, Type element_type)
{
    set_register_position(&compiler->layout, ast, source.reg);
    set_binding_allocation(&compiler->layout, ast, true);

    Type element = get_type_representation(element_type);

    if (is_inline_aggregate(element.kind) && source.owned_members == OwnedMembersArrays) {
        set_binding_owned_members(&compiler->layout, ast, source.owned_members);
    }
}

static void compile_for_loop(Compiler* compiler, ASTNode* ast, const ForOperands* operands, Type element_type)
{
    const BlockCleanup* outer = compiler->block_cleanup;
    void* owners[] = {ast};
    Vector nodes = {.data = owners, .count = 1, .capacity = 1};
    BlockCleanup scope = {.previous = outer, .nodes = &nodes, .count = operands->source.allocation};

    if (operands->source.allocation) {
        record_for_source(compiler, ast, operands->source, element_type);
    }

    compiler->block_cleanup = &scope;

    size_t skip = compile_for_entry(compiler, operands);

    allocate_for_binding(compiler, ast->for_statement.value);
    compile_for_body(compiler, ast, operands, element_type);
    patch_jump(compiler, skip);
    emit_scope_cleanup(compiler, outer);

    if (operands->source.allocation) {
        set_binding_allocation(&compiler->layout, ast, false);
    }

    compiler->block_cleanup = outer;
}

void compile_for(Compiler* compiler, ASTNode* ast)
{
    int previous_register_count = compiler->register_count;
    Type type = get_node_representation(ast->for_statement.array);

    if (!ast->for_statement.end && type.kind == TypeArray && !type.array->count) {
        compile_expression(compiler, ast->for_statement.array, true);

        return;
    }

    Type element_type;
    ForOperands operands = compile_for_header(compiler, ast, type, &element_type);
    compile_for_loop(compiler, ast, &operands, element_type);

    compiler->register_count = previous_register_count;
}
