#include "compiler/generator/aggregate.h"
#include "common/tuple_type.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/generator/array.h"
#include "compiler/generator/conversion.h"
#include "compiler/generator/emitter.h"
#include "compiler/generator/enum.h"
#include "compiler/generator/expression.h"
#include "compiler/generator/generator.h"
#include "compiler/generator/memory.h"
#include "compiler/generator/tuple.h"
#include "compiler/generator/type_layout.h"
#include "compiler/generator/value_ownership.h"
#include "compiler/generator/variable.h"

static void clear_member_allocation(Compiler* compiler, MemberStorage element, ASTNode* binding, size_t offset)
{
    if (element.reference != RefNone) {
        return;
    }

    Type type = get_type_representation(element.type);
    size_t slot = offset + element.offset;

    if (is_inline_aggregate(type.kind)) {
        clear_aggregate_allocations(compiler, type, binding, slot);

        return;
    }

    if (is_array_type(type.kind)) {
        clear_storage_slot(compiler, binding, slot);
    }
}

void clear_aggregate_allocations(Compiler* compiler, Type type, ASTNode* binding, size_t offset)
{
    if (type.kind == TypeEnum) {
        clear_enum_storage(compiler, type.enumeration, binding, offset);

        return;
    }

    for (size_t i = 0; i < type.tuple->count; i++) {
        MemberStorage element = get_member_storage(type, i);

        clear_member_allocation(compiler, element, binding, offset);
    }
}

Operand compile_aggregate_binary(Compiler* compiler, ASTNode* ast, Type left_type, Type right_type)
{
    Type type = ast->binary.type_id;
    type = get_type_representation(type);
    int start = compiler->register_count;
    Operand left = compile_expression(compiler, ast->binary.left_expr, false);
    left = materialize_operand(compiler, left);
    Operand right = compile_expression(compiler, ast->binary.right_expr, false);
    Operand result = emit_aggregate_binary_value(
        compiler, ast->binary.operator.type, left_type, right_type, type, ast->binary.operand_type, left, right);

    emit_operand_mov(compiler, start, result);

    result.reg = start;
    compiler->register_count = start + result.slots;

    return result;
}

Operand compile_aggregate_copy(Compiler* compiler, ASTNode* ast, bool discard)
{
    ASTNode* argument = ast->builtin_call.args.data[0];
    Type type = get_node_representation(argument);
    int start = compiler->register_count;
    Operand source = compile_expression(compiler, argument, false);
    Operand result = emit_aggregate_copy(compiler, ast->builtin_call.builtin, type, source);

    if (source.owned_members != OwnedMembersNone) {
        emit_aggregate_cleanup(compiler, type, source.reg, OwnedMembersArrays);
    }

    emit_operand_mov(compiler, start, result);

    result.reg = start;
    compiler->register_count = start + result.slots;

    if (discard) {
        discard_typed_value(compiler, result, type);

        return no_operand();
    }

    return result;
}

bool compile_member(Compiler* compiler, Type type, Operand result, size_t index, ASTNode* expression)
{
    MemberStorage element = get_member_storage(type, index);
    bool reference = element.reference != RefNone;
    Type representation = get_type_representation(element.type);
    Operand value;

    if (!reference && is_array_type(representation.kind)) {
        value = compile_owned_expression(compiler, expression, element.type);
    } else {
        value = compile_converted_expression(compiler, expression, element.type, reference);
    }

    emit_operand_mov(compiler, result.reg + element.offset, value);
    release_operand(compiler, value);

    bool needs_owner = !reference && is_inline_aggregate(representation.kind) && is_owned_type(representation);

    return !needs_owner || value.owned_members != OwnedMembersNone;
}

Operand compile_zero_aggregate(Compiler* compiler, Type type)
{
    size_t slots = get_value_slot_count(type);
    int reg = compiler->register_count;

    for (size_t i = 0; i < slots; i++) {
        emit_ldi(compiler, 0);
    }

    return make_typed_operand(reg, true, type);
}

static Operand copy_member(Compiler* compiler, const Builtin* builtin, MemberStorage element, Operand source)
{
    if (element.reference != RefNone) {
        source.slots = get_reference_slot_count(element.type, element.reference);

        return source;
    }

    return emit_value_copy(compiler, builtin, element.type, source);
}

static void emit_member_cleanup(Compiler* compiler, MemberStorage element, int reg, OwnedMembers members)
{
    if (element.reference != RefNone) {
        return;
    }

    Type type = get_type_representation(element.type);
    int slot = reg + element.offset;

    if (is_inline_aggregate(type.kind)) {
        emit_aggregate_cleanup(compiler, type, slot, members);

        return;
    }

    if (type.kind == TypeString && members == OwnedMembersConcatenated) {
        emit_free(compiler, slot);

        return;
    }

    if (!is_array_type(type.kind)) {
        return;
    }

    if (members == OwnedMembersConcatenated) {
        emit_array_members_cleanup(compiler, type, slot, members);
    }

    emit_free(compiler, slot);
}

Operand emit_aggregate_binary_value(Compiler* compiler, TokenType operator_type, Type left_type, Type right_type,
    Type result_type, Type operand_type, Operand left, Operand right)
{
    size_t slots = get_value_slot_count(result_type);
    int reg = allocate_registers(compiler, slots);
    Operand result = make_typed_operand(reg, true, result_type);
    int previous_register_count = compiler->register_count;
    bool equality = is_equality_token(operator_type);
    bool broadcast = left_type.kind != TypeTuple || right_type.kind != TypeTuple;
    bool same_shape = broadcast || tuple_shapes_equal(left_type, right_type);

    BinaryOperation operation = {
        .operator_type = operator_type,
        .left_type = left_type,
        .right_type = right_type,
        .operand_type = operand_type,
        .result_type = result_type
    };

    operation.operand_type = get_type_representation(operation.operand_type);

    if (equality) {
        emit_instruction(compiler, OpLdi, result.reg, 0, same_shape);
    }

    if (left_type.kind == TypeEnum) {
        emit_enum_equality(compiler, left_type, result, left, right);
    } else if (same_shape) {
        emit_tuple_binary(compiler, &operation, result, left, right);
    }

    if (operator_type == TokenNotEqual || operator_type == TokenNotEqualEqual) {
        emit_instruction(compiler, OpNot, result.reg, result.reg, 0);
    }

    emit_aggregate_operand_cleanup(compiler, right, right_type);
    emit_aggregate_operand_cleanup(compiler, left, left_type);

    bool tuple_result = same_shape && result_type.kind == TypeTuple;
    bool owns_arrays = tuple_result && is_owned_type(result_type);
    bool owns_strings = tuple_result && operator_type == TokenPlus && has_string_values(result_type);

    if (owns_arrays || owns_strings) {
        result.owned_members = operator_type == TokenPlus ? OwnedMembersConcatenated : OwnedMembersArrays;
    }

    compiler->register_count = previous_register_count;

    return result;
}

void emit_aggregate_cleanup(Compiler* compiler, Type type, int reg, OwnedMembers members)
{
    type = get_type_representation(type);

    size_t count = count_value_members(type);
    emit_aggregate_cleanup_range(compiler, type, reg, members, 0, count);
}

static void emit_field_cleanup(Compiler* compiler, Type type, int reg, OwnedMembers members, size_t index)
{
    MemberStorage element = get_member_storage(type, index);

    if (type.kind == TypeEnum && !is_owned_type(element.type)) {
        return;
    }

    Operand source = make_operand(reg, false);
    size_t skip = skip_inactive_variant(compiler, type, source, index, -1);
    emit_member_cleanup(compiler, element, reg, members);

    if (skip != SIZE_MAX) {
        patch_jump(compiler, skip);
    }
}

void emit_aggregate_cleanup_range(Compiler* compiler, Type type, int reg, OwnedMembers members,
    size_t start, size_t end)
{
    for (size_t i = end; i > start; i--) {
        emit_field_cleanup(compiler, type, reg, members, i - 1);
    }
}

static void emit_member_copy(Compiler* compiler, const Builtin* builtin, Type type, Operand source,
    Operand result, size_t index)
{
    MemberStorage element = get_member_storage(type, index);

    if (element.type.kind == TypeVoid) {
        return;
    }

    Operand value = make_typed_operand(source.reg + element.offset, false, element.type);
    size_t skip = skip_inactive_variant(compiler, type, source, index, -1);
    value = copy_member(compiler, builtin, element, value);

    emit_operand_mov(compiler, result.reg + element.offset, value);
    release_operand(compiler, value);

    if (skip != SIZE_MAX) {
        patch_jump(compiler, skip);
    }
}

Operand emit_aggregate_copy(Compiler* compiler, const Builtin* builtin, Type type, Operand source)
{
    type = get_type_representation(type);

    bool owned = is_owned_type(type);

    if (!owned && type.kind == TypeEnum) {
        return materialize_operand(compiler, source);
    }

    size_t slots = get_value_slot_count(type);
    int reg = allocate_registers(compiler, slots);
    Operand result = make_typed_operand(reg, true, type);
    size_t count = count_value_members(type);

    if (type.kind == TypeEnum) {
        emit_operand_mov(compiler, reg, source);
    }

    for (size_t i = 0; i < count; i++) {
        emit_member_copy(compiler, builtin, type, source, result, i);
    }

    result.owned_members = owned ? OwnedMembersArrays : OwnedMembersNone;

    return result;
}

void emit_aggregate_operand_cleanup(Compiler* compiler, Operand operand, Type type)
{
    if (is_inline_aggregate(type.kind) && operand.owned_members != OwnedMembersNone) {
        emit_aggregate_cleanup(compiler, type, operand.reg, operand.owned_members);

        return;
    }

    if (operand.allocation) {
        emit_free(compiler, operand.reg);
    }
}

MemberStorage get_member_storage(Type type, size_t index)
{
    Type owner = get_type_representation(type);

    if (!is_inline_aggregate(owner.kind)) {
        return (MemberStorage){.type = type};
    }

    ValueMember member = get_value_member(owner, index);
    size_t offset;

    if (owner.kind == TypeEnum) {
        offset = enum_payload_offset(owner.enumeration);
    } else {
        offset = get_tuple_element_offset(owner.tuple, index);
    }

    return (MemberStorage){member.type, member.reference, offset};
}
