#include "compiler/generator/tuple.h"
#include "common/tuple_type.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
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

static void emit_tuple_element_cleanup(Compiler* compiler, TupleStorageElement element, int reg, OwnedMembers members);
static void emit_tuple_operand_cleanup(Compiler* compiler, Operand operand, Type type);
static ASTNode* find_owned_tuple_storage(Compiler* compiler, ASTNode* ast, size_t* offset);

static void clear_tuple_element_allocation(Compiler* compiler, TupleStorageElement element, ASTNode* binding,
    size_t offset)
{
    if (element.reference != RefNone) {
        return;
    }

    Type type = get_type_representation(element.type);
    size_t slot = offset + element.offset;

    if (type.kind == TypeTuple) {
        clear_tuple_allocations(compiler, type, binding, slot);

        return;
    }

    if (is_array_type(type.kind)) {
        clear_tuple_storage_slot(compiler, binding, slot);
    }
}

static bool compile_tuple_element(Compiler* compiler, ASTNode* ast, Operand result, size_t position)
{
    Type type = get_node_representation(ast);
    TupleStorageElement element = get_tuple_storage_element(type, position);
    ASTNode* expression = ast->tuple.elements.data[position];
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

    bool needs_tuple_owner = !reference && representation.kind == TypeTuple && is_owned_type(representation);

    return !needs_tuple_owner || value.owned_members != OwnedMembersNone;
}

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
    TupleStorageElement left_element = get_tuple_storage_element(operation->left_type, index);
    TupleStorageElement right_element = get_tuple_storage_element(operation->right_type, index);
    BinaryOperation element = *operation;
    element.operand_type = operation->operand_type.tuple->elements[index].type;
    element.left_type = left_element.type;
    element.right_type = right_element.type;
    Operand destination = result;
    Operand left_value = make_typed_operand(left.reg + left_element.offset, false, left_element.type);
    Operand right_value = make_typed_operand(right.reg + right_element.offset, false, right_element.type);
    bool equality = is_equality_token(operation->operator_type);

    if (!equality) {
        TupleStorageElement result_element = get_tuple_storage_element(operation->result_type, index);
        element.result_type = result_element.type;
        destination = make_typed_operand(result.reg + result_element.offset, false, result_element.type);
    }

    emit_tuple_binary_element_result(compiler, &element, destination, left_value, right_value);
}

static void emit_tuple_binary(Compiler* compiler, const BinaryOperation* operation,
    Operand result, Operand left, Operand right)
{
    for (size_t i = 0; i < operation->operand_type.tuple->count; i++) {
        emit_tuple_binary_element(compiler, operation, result, left, right, i);
    }
}

static void emit_tuple_prefix_element(Compiler* compiler, TokenType operator_type, TupleStorageElement element,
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

    if (ast->index.operator.type == TokenEqual) {
        bool reference = get_reference_type(ast) != RefNone;

        return compile_converted_expression(compiler, ast->index.value, type, reference);
    }

    Operand left = compile_tuple_index(compiler, ast, false);
    Operand right = compile_converted_expression(compiler, ast->index.value, type, false);
    TokenType operator = get_assignment_binary_token(ast->index.operator.type);

    return emit_binary_operator(compiler, operator, type, left, right);
}

static Operand copy_tuple_element(Compiler* compiler, const Builtin* builtin, TupleStorageElement element,
    Operand source)
{
    if (element.reference != RefNone) {
        source.slots = get_reference_slot_count(element.type, element.reference);

        return source;
    }

    return emit_value_copy(compiler, builtin, element.type, source);
}

void clear_tuple_allocations(Compiler* compiler, Type type, ASTNode* binding, size_t offset)
{
    for (size_t i = 0; i < type.tuple->count; i++) {
        TupleStorageElement element = get_tuple_storage_element(type, i);

        clear_tuple_element_allocation(compiler, element, binding, offset);
    }
}

Operand compile_tuple(Compiler* compiler, ASTNode* ast)
{
    Type type = ast->tuple.type_id;
    type = get_type_representation(type);
    size_t slots = get_value_slot_count(type);
    int reg = allocate_registers(compiler, slots);
    Operand result = make_typed_operand(reg, true, type);
    bool owns_arrays = is_owned_type(type);

    for (size_t i = 0; i < ast->tuple.elements.count; i++) {
        bool owns_element = compile_tuple_element(compiler, ast, result, i);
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

Operand compile_tuple_binary(Compiler* compiler, ASTNode* ast, Type left_type, Type right_type)
{
    Type type = ast->binary.type_id;
    type = get_type_representation(type);
    int start = compiler->register_count;
    Operand left = compile_expression(compiler, ast->binary.left_expr, false);
    left = materialize_operand(compiler, left);
    Operand right = compile_expression(compiler, ast->binary.right_expr, false);
    Operand result = emit_tuple_binary_value(
        compiler, ast->binary.operator.type, left_type, right_type, type, ast->binary.operand_type, left, right);

    emit_operand_mov(compiler, start, result);

    result.reg = start;
    compiler->register_count = start + result.slots;

    return result;
}

Operand compile_tuple_copy(Compiler* compiler, ASTNode* ast, bool discard)
{
    ASTNode* argument = ast->builtin_call.args.data[0];
    Type type = get_node_representation(argument);
    int start = compiler->register_count;
    Operand source = compile_expression(compiler, argument, false);
    Operand result = emit_tuple_copy(compiler, ast->builtin_call.builtin, type, source);

    if (source.owned_members != OwnedMembersNone) {
        emit_tuple_cleanup(compiler, type, source.reg, OwnedMembersArrays);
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

    TupleStorageElement element = get_tuple_storage_element(type, ast->index.position);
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

    if (type.kind == TypeTuple) {
        clear_tuple_allocations(compiler, type, binding, offset);

        value.owned_members = OwnedMembersArrays;
    } else if (is_array_type(type.kind)) {
        clear_tuple_storage_slot(compiler, binding, offset);

        value.allocation = true;
    }

    return value;
}

static void emit_tuple_cleanup_range(Compiler* compiler, Type type, int reg, OwnedMembers members,
    size_t start, size_t end)
{
    for (size_t i = end; i > start; i--) {
        TupleStorageElement element = get_tuple_storage_element(type, i - 1);

        emit_tuple_element_cleanup(compiler, element, reg, members);
    }
}

static Operand take_temporary_tuple_field(Compiler* compiler, ASTNode* ast, Operand tuple, Operand field,
    TupleStorageElement element)
{
    Type source = get_node_representation(ast->index.target);

    if (element.reference != RefNone) {
        emit_tuple_cleanup(compiler, source, tuple.reg, tuple.owned_members);

        return field;
    }

    Type type = get_type_representation(element.type);

    size_t position = ast->index.position;

    emit_tuple_cleanup_range(compiler, source, tuple.reg, tuple.owned_members, position + 1, source.tuple->count);
    emit_tuple_cleanup_range(compiler, source, tuple.reg, tuple.owned_members, 0, position);

    bool owns_string = type.kind == TypeString && tuple.owned_members == OwnedMembersConcatenated;

    if (type.kind == TypeTuple) {
        field.owned_members = tuple.owned_members;
    } else if (is_array_type(type.kind) || owns_string) {
        field.allocation = true;
    }

    return field;
}

Operand compile_tuple_index(Compiler* compiler, ASTNode* ast, bool reference)
{
    Type source_type = get_node_representation(ast->index.target);
    TupleStorageElement element = get_tuple_storage_element(source_type, ast->index.position);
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

    if (type.kind == TypeTuple) {
        emit_tuple_cleanup(compiler, type, previous.reg, OwnedMembersArrays);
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
        store_tuple_slots(compiler, buffer, value, offset);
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

Operand compile_zero_tuple(Compiler* compiler, Type type)
{
    size_t slots = get_value_slot_count(type);
    int reg = compiler->register_count;

    for (size_t i = 0; i < slots; i++) {
        emit_ldi(compiler, 0);
    }

    return make_typed_operand(reg, true, type);
}

static void emit_tuple_operand_cleanup(Compiler* compiler, Operand operand, Type type)
{
    if (type.kind == TypeTuple && operand.owned_members != OwnedMembersNone) {
        emit_tuple_cleanup(compiler, type, operand.reg, operand.owned_members);

        return;
    }

    if (operand.allocation) {
        emit_free(compiler, operand.reg);
    }
}

Operand emit_tuple_binary_value(Compiler* compiler, TokenType operator_type, Type left_type, Type right_type,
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

    if (same_shape) {
        emit_tuple_binary(compiler, &operation, result, left, right);
    }

    if (operator_type == TokenNotEqual || operator_type == TokenNotEqualEqual) {
        emit_instruction(compiler, OpNot, result.reg, result.reg, 0);
    }

    emit_tuple_operand_cleanup(compiler, right, right_type);
    emit_tuple_operand_cleanup(compiler, left, left_type);

    bool tuple_result = same_shape && result_type.kind == TypeTuple;
    bool owns_arrays = tuple_result && is_owned_type(result_type);
    bool owns_strings = tuple_result && operator_type == TokenPlus && has_string_values(result_type);

    if (owns_arrays || owns_strings) {
        result.owned_members = operator_type == TokenPlus ? OwnedMembersConcatenated : OwnedMembersArrays;
    }

    compiler->register_count = previous_register_count;

    return result;
}

static void emit_tuple_element_cleanup(Compiler* compiler, TupleStorageElement element, int reg, OwnedMembers members)
{
    if (element.reference != RefNone) {
        return;
    }

    Type type = get_type_representation(element.type);
    int slot = reg + element.offset;

    if (type.kind == TypeTuple) {
        emit_tuple_cleanup(compiler, type, slot, members);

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

void emit_tuple_cleanup(Compiler* compiler, Type type, int reg, OwnedMembers members)
{
    type = get_type_representation(type);

    emit_tuple_cleanup_range(compiler, type, reg, members, 0, type.tuple->count);
}

Operand emit_tuple_copy(Compiler* compiler, const Builtin* builtin, Type type, Operand source)
{
    type = get_type_representation(type);

    size_t slots = get_value_slot_count(type);
    int reg = allocate_registers(compiler, slots);
    Operand result = make_typed_operand(reg, true, type);

    for (size_t i = 0; i < type.tuple->count; i++) {
        TupleStorageElement element = get_tuple_storage_element(type, i);
        Operand value = make_typed_operand(source.reg + element.offset, false, element.type);
        value = copy_tuple_element(compiler, builtin, element, value);

        emit_operand_mov(compiler, reg + element.offset, value);
        release_operand(compiler, value);
    }

    result.owned_members = is_owned_type(type) ? OwnedMembersArrays : OwnedMembersNone;

    return result;
}

Operand emit_tuple_prefix(Compiler* compiler, TokenType operator_type, Type type, Operand source)
{
    type = get_type_representation(type);

    size_t slots = get_value_slot_count(type);
    int reg = allocate_registers(compiler, slots);
    Operand result = make_typed_operand(reg, true, type);

    for (size_t i = 0; i < type.tuple->count; i++) {
        TupleStorageElement element = get_tuple_storage_element(type, i);

        emit_tuple_prefix_element(compiler, operator_type, element, result, source);
    }

    emit_tuple_operand_cleanup(compiler, source, type);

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

TupleStorageElement get_tuple_storage_element(Type type, size_t index)
{
    Type representation = get_type_representation(type);
    TupleElement element = get_tuple_operand_element(type, index);
    size_t offset = 0;

    if (representation.kind == TypeTuple) {
        offset = get_tuple_element_offset(representation.tuple, index);
    }

    return (TupleStorageElement){element.type, element.reference, offset};
}

Operand load_tuple_slots(Compiler* compiler, Operand buffer, size_t offset, Type type)
{
    size_t slots = get_value_slot_count(type);
    int reg = allocate_registers(compiler, slots);
    Opcode load = sizeof(Value) == 8 ? OpLdm64 : OpLdm32;

    for (size_t i = 0; i < slots; i++) {
        emit_memory_access(compiler, load, reg + i, buffer.reg, offset + i * sizeof(Value));
    }

    return make_typed_operand(reg, true, type);
}

void store_tuple_slots(Compiler* compiler, Operand buffer, Operand value, size_t offset)
{
    Opcode store = sizeof(Value) == 8 ? OpStm64 : OpStm32;

    for (size_t i = 0; i < value.slots; i++) {
        emit_memory_access(compiler, store, value.reg + i, buffer.reg, offset + i * sizeof(Value));
    }
}
