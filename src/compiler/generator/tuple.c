#include "compiler/generator/tuple.h"
#include "common/tuple_type.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/generator/aggregate.h"
#include "compiler/generator/array.h"
#include "compiler/generator/constant.h"
#include "compiler/generator/conversion.h"
#include "compiler/generator/emitter.h"
#include "compiler/generator/expression.h"
#include "compiler/generator/generator.h"
#include "compiler/generator/index.h"
#include "compiler/generator/memory.h"
#include "compiler/generator/type_layout.h"
#include "compiler/generator/value_ownership.h"
#include "compiler/generator/variable.h"
#include "runtime/value.h"

static ASTNode* find_owned_tuple_storage(Compiler* compiler, ASTNode* ast, size_t* offset);

static void emit_tuple_binary_element_result(Compiler* compiler, const BinaryOperation* operation,
    Operand result, Operand left, Operand right)
{
    Operand value = emit_element_binary(compiler, operation, left, right);
    bool equality = is_equality_token(operation->operator_type);

    if (equality) {
        emit_instruction(compiler, OpBandI32, result.reg, result.reg, value.reg);
    } else {
        emit_operand_mov(compiler, result.reg, value);
    }

    release_operand(compiler, value);
}

static void emit_tuple_binary_element(Compiler* compiler, const BinaryOperation* operation,
    Operand result, Operand left, Operand right, size_t index)
{
    MemberStorage left_element = get_member_storage(operation->left_type, index);
    MemberStorage right_element = get_member_storage(operation->right_type, index);

    BinaryOperation element = *operation;
    element.operand_type = operation->operand_type.tuple->elements[index].type;
    element.left_type = left_element.type;
    element.right_type = right_element.type;

    Operand destination = result;
    Operand left_value = make_typed_operand(left.reg + left_element.offset, false, left_element.type);
    Operand right_value = make_typed_operand(right.reg + right_element.offset, false, right_element.type);
    bool equality = is_equality_token(operation->operator_type);

    if (!equality) {
        MemberStorage result_element = get_member_storage(operation->result_type, index);
        element.result_type = result_element.type;
        destination = make_typed_operand(result.reg + result_element.offset, false, result_element.type);
    }

    emit_tuple_binary_element_result(compiler, &element, destination, left_value, right_value);
}

static void emit_tuple_prefix_element(Compiler* compiler, TokenType operator_type, MemberStorage element,
    Operand result, Operand source)
{
    Operand value = make_typed_operand(source.reg + element.offset, false, element.type);
    value = emit_prefix_operand(compiler, operator_type, element.type, value);

    emit_operand_mov(compiler, result.reg + element.offset, value);
    release_operand(compiler, value);
}

static Operand compile_tuple_assignment_value(Compiler* compiler, ASTNode* ast)
{
    Type type = ast->index.type_id;
    type = get_type_representation(type);
    bool reference = get_reference_type(ast) != RefNone;
    bool assigns = ast->index.operator.type == TokenEqual;
    bool owns_field = !reference && is_owned_type(type);

    if (assigns && owns_field) {
        return compile_owned_expression(compiler, ast->index.value, type);
    }

    if (assigns) {
        return compile_converted_expression(compiler, ast->index.value, type, reference);
    }

    Operand left = compile_tuple_index(compiler, ast, false);
    Operand right = compile_converted_expression(compiler, ast->index.value, type, false);
    TokenType operator = get_assignment_binary_token(ast->index.operator.type);

    return emit_binary_operator(compiler, operator, type, left, right);
}

Operand compile_tuple(Compiler* compiler, ASTNode* ast)
{
    Type type = get_node_representation(ast);
    size_t slots = get_value_slot_count(type);
    int reg = allocate_registers(compiler, slots);
    Operand result = make_typed_operand(reg, true, type);
    bool owns_arrays = is_owned_type(type);

    for (size_t i = 0; i < ast->tuple.elements.count; i++) {
        ASTNode* expression = get_tuple_element_expression(ast, i);
        bool owns_element = compile_member(compiler, type, result, i, expression);

        owns_arrays = owns_arrays && owns_element;
    }

    result.owned_members = owns_arrays ? OwnedMembersArrays : OwnedMembersNone;

    return result;
}

Operand compile_tuple_address(Compiler* compiler, ASTNode* ast)
{
    if (get_reference_type(ast) != RefNone) {
        return compile_reference_expression(compiler, ast);
    }

    if (ast->type == ASTIdentifier) {
        return reference_variable(compiler, ast->identifier.symbol);
    }

    return compile_index_address(compiler, ast, NULL);
}

static ASTNode* find_tuple_binding_storage(Compiler* compiler, ASTNode* binding, size_t* offset)
{
    Type type = get_node_representation(binding);

    if (type.kind == TypeTuple && has_binding_allocation(&compiler->layout, binding)) {
        return binding;
    }

    if (is_binding_node(binding) && binding->binding.destructure_count) {
        return find_owned_tuple_storage(compiler, binding->binding.expr, offset);
    }

    return NULL;
}

static ASTNode* find_owned_tuple_storage(Compiler* compiler, ASTNode* ast, size_t* offset)
{
    if (get_reference_type(ast) != RefNone) {
        return NULL;
    }

    if (ast->type == ASTIdentifier) {
        return find_tuple_binding_storage(compiler, ast->identifier.symbol, offset);
    }

    if (!is_index(ast)) {
        return NULL;
    }

    ASTNode* target = ast->index.target;
    Type type = get_node_representation(target);

    if (type.kind != TypeTuple) {
        return NULL;
    }

    MemberStorage element = get_member_storage(type, ast->index.position);
    *offset += element.offset;

    return find_owned_tuple_storage(compiler, target, offset);
}

static Operand move_tuple_field(Compiler* compiler, ASTNode* ast, Type type, Operand value)
{
    if (!ast->index.moves_value) {
        return value;
    }

    size_t offset = 0;
    ASTNode* binding = find_owned_tuple_storage(compiler, ast, &offset);

    if (!binding) {
        return value;
    }

    if (is_inline_aggregate(type.kind)) {
        clear_aggregate_allocations(compiler, type, binding, offset);

        value.owned_members = OwnedMembersArrays;
    } else if (is_array_type(type.kind)) {
        clear_storage_slot(compiler, binding, offset);

        value.allocation = true;
    }

    return value;
}

static Operand take_temporary_tuple_field(Compiler* compiler, ASTNode* ast, Operand tuple, Operand field,
    MemberStorage element)
{
    Type source = get_node_representation(ast->index.target);

    if (element.reference != RefNone) {
        emit_aggregate_cleanup(compiler, source, tuple.reg, tuple.owned_members);

        return field;
    }

    Type type = get_type_representation(element.type);
    size_t position = ast->index.position;

    emit_aggregate_cleanup_range(compiler, source, tuple.reg, tuple.owned_members, position + 1, source.tuple->count);
    emit_aggregate_cleanup_range(compiler, source, tuple.reg, tuple.owned_members, 0, position);

    bool owns_string = type.kind == TypeString && tuple.owned_members == OwnedMembersConcatenated;

    if (is_inline_aggregate(type.kind)) {
        field.owned_members = tuple.owned_members;
    } else if (is_array_type(type.kind) || owns_string) {
        field.allocation = true;
    }

    return field;
}

Operand compile_tuple_index(Compiler* compiler, ASTNode* ast, bool reference)
{
    Type source_type = get_node_representation(ast->index.target);
    MemberStorage element = get_member_storage(source_type, ast->index.position);
    Type type = element.type;
    type = get_type_representation(type);
    size_t slots = get_reference_slot_count(element.type, element.reference);
    int reg = allocate_registers(compiler, slots);

    Operand tuple = compile_expression(compiler, ast->index.target, false);
    Operand value = make_typed_operand(tuple.reg + element.offset, false, type);
    value.slots = slots;

    emit_operand_mov(compiler, reg, value);

    value.reg = reg;
    value.temporary = true;

    if (tuple.owned_members != OwnedMembersNone) {
        value = take_temporary_tuple_field(compiler, ast, tuple, value, element);
    } else {
        value = move_tuple_field(compiler, ast, type, value);
    }

    release_operand(compiler, tuple);

    if (!reference && element.reference != RefNone && !is_slice_type(type.kind)) {
        return dereference_operand(compiler, value, type);
    }

    return value;
}

static void replace_owned_tuple_field(Compiler* compiler, ASTNode* binding, size_t offset, Operand value, Type type)
{
    Operand previous = load_tuple_storage(compiler, binding, offset, type);

    if (is_inline_aggregate(type.kind)) {
        emit_aggregate_cleanup(compiler, type, previous.reg, OwnedMembersArrays);
    } else {
        emit_free(compiler, previous.reg);
    }

    release_operand(compiler, previous);
    store_tuple_storage(compiler, binding, offset, value);
}

static bool compile_owned_tuple_field_assignment(Compiler* compiler, ASTNode* ast, Type type)
{
    if (ast->index.operator.type != TokenEqual || !is_owned_type(type)) {
        return false;
    }

    size_t offset = 0;
    ASTNode* binding = find_owned_tuple_storage(compiler, ast, &offset);

    if (!binding) {
        return false;
    }

    Operand value = compile_owned_expression(compiler, ast->index.value, type);

    replace_owned_tuple_field(compiler, binding, offset, value, type);
    release_operand(compiler, value);

    return true;
}

void compile_tuple_index_assignment(Compiler* compiler, ASTNode* ast)
{
    Type field = get_type_representation(ast->index.type_id);

    if (compile_owned_tuple_field_assignment(compiler, ast, field)) {
        return;
    }

    Type type = get_node_representation(ast->index.target);
    size_t offset = get_tuple_element_offset(type.tuple, ast->index.position) * sizeof(Value);
    Operand buffer;
    bool mutation = get_reference_type(ast) == RefExclusive && ast->index.operator.type != TokenEqual;

    if (mutation) {
        buffer = compile_tuple_index(compiler, ast, true);
        offset = 0;
    } else {
        buffer = compile_tuple_address(compiler, ast->index.target);
    }
    
    Operand value = compile_tuple_assignment_value(compiler, ast);

    if (mutation) {
        store_reference_value(compiler, buffer, value, ast->index.type_id);
    } else {
        store_memory_slots(compiler, buffer, value, offset);
    }

    release_operand(compiler, value);
    release_operand(compiler, buffer);
}

Operand compile_tuple_length(Compiler* compiler, ASTNode* ast, bool discard)
{
    ASTNode* argument = ast->builtin_call.args.data[0];
    Type type = get_node_representation(argument);

    compile_expression(compiler, argument, true);

    if (discard) {
        return no_operand();
    }

    return compile_usize_literal(compiler, type.tuple->count);
}

void emit_tuple_binary(Compiler* compiler, const BinaryOperation* operation,
    Operand result, Operand left, Operand right)
{
    for (size_t i = 0; i < operation->operand_type.tuple->count; i++) {
        emit_tuple_binary_element(compiler, operation, result, left, right, i);
    }
}

Operand emit_tuple_prefix(Compiler* compiler, TokenType operator_type, Type type, Operand source)
{
    type = get_type_representation(type);
    size_t slots = get_value_slot_count(type);
    int reg = allocate_registers(compiler, slots);
    Operand result = make_typed_operand(reg, true, type);

    for (size_t i = 0; i < type.tuple->count; i++) {
        MemberStorage element = get_member_storage(type, i);

        emit_tuple_prefix_element(compiler, operator_type, element, result, source);
    }

    emit_aggregate_operand_cleanup(compiler, source, type);
    result.owned_members = is_owned_type(type) ? OwnedMembersArrays : OwnedMembersNone;

    return result;
}

size_t get_tuple_element_offset(const TupleType* tuple, size_t index)
{
    size_t offset = 0;

    for (size_t i = 0; i < index; i++) {
        TupleElement element = tuple->elements[i];
        offset += get_reference_slot_count(element.type, element.reference);
    }

    return offset;
}
