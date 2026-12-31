#include "compiler/generator/array.h"
#include "builtin/array.h"
#include "builtin/builtin.h"
#include "common/array_type.h"
#include "common/vector.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/generator/aggregate.h"
#include "compiler/generator/constant.h"
#include "compiler/generator/conversion.h"
#include "compiler/generator/emitter.h"
#include "compiler/generator/expression.h"
#include "compiler/generator/function.h"
#include "compiler/generator/generator.h"
#include "compiler/generator/index.h"
#include "compiler/generator/memory.h"
#include "compiler/generator/opcode.h"
#include "compiler/generator/operand.h"
#include "compiler/generator/storage_layout.h"
#include "compiler/generator/type_layout.h"
#include "compiler/generator/value_ownership.h"
#include "compiler/generator/variable.h"
#include "runtime/function_object.h"
#include <stddef.h>
#include <stdint.h>

typedef struct ArrayBinaryOffsets
{
    Operand left;
    Operand right;
    Operand result;
    size_t left_stride;
    size_t right_stride;
    size_t result_stride;
} ArrayBinaryOffsets;

static bool compile_array_into(Compiler* compiler, ASTNode* ast, Operand array, size_t offset, Vector* pooled);

static Operand compile_array_new(Compiler* compiler, Type type)
{
    static const Builtin builtin = {
        .name = "create_array",
        .entry = builtin_create_array,
        .param_count = 1,
        .params = {TypeUsize},
        .return_type_id = TypeArray,
        .constant_evaluable = true
    };

    size_t size = get_type_storage_size(type);
    size_t position = find_builtin_function_position(compiler, &builtin);

    if (position == SIZE_MAX) {
        position = add_builtin_function(compiler, &builtin);
    }

    FunctionObject* function = get_vector_at(&compiler->module->functions, position);
    CallArea call = open_call_area(compiler);

    compile_usize_literal(compiler, size);

    Operand result = close_call_area(compiler, function, position, call, false);
    result.allocation = true;

    return result;
}

static OwnedMembers get_array_owned_members(Type leaf, bool concatenation)
{
    leaf = get_type_representation(leaf);
    bool owns_arrays = is_inline_aggregate(leaf.kind) && is_owned_type(leaf);
    bool owns_strings = concatenation && has_string_values(leaf);

    if (!owns_arrays && !owns_strings) {
        return OwnedMembersNone;
    }

    return concatenation ? OwnedMembersConcatenated : OwnedMembersArrays;
}

static void emit_array_element_cleanup(Compiler* compiler, Type leaf, int reg, OwnedMembers members)
{
    if (is_inline_aggregate(leaf.kind)) {
        emit_aggregate_cleanup(compiler, leaf, reg, members);

        return;
    }

    emit_free(compiler, reg);
}

static void emit_array_member_loop(Compiler* compiler, Operand array, Type type, Type leaf, OwnedMembers members,
    const Builtin* copy)
{
    size_t stride = get_type_storage_size(leaf);
    size_t size = get_type_storage_size(type);
    int register_count = compiler->register_count;
    Operand offset = compile_usize_literal(compiler, 0);
    Operand end = compile_usize_literal(compiler, size);
    int condition = allocate_register(compiler);
    Opcode compare = get_three_way_opcode(TypeUsize, TokenEqualEqual);
    CodeObject* code = get_current_code_object(compiler);
    size_t start = count_code_object(code);
    compiler->peephole_barrier = start;

    emit_instruction(compiler, compare, condition, offset.reg, end.reg);

    size_t exit_jump = emit_jump(compiler, OpBz, condition);
    Operand element = load_memory_value(compiler, array, offset, leaf);

    if (copy) {
        Operand value = emit_aggregate_copy(compiler, copy, leaf, element);

        store_memory_value_at_offset(compiler, array, value, offset, leaf);
    } else {
        emit_array_element_cleanup(compiler, leaf, element.reg, members);
    }

    advance_offset(compiler, offset, stride);
    emit_loop_jump(compiler, start);
    patch_jump(compiler, exit_jump);

    compiler->register_count = register_count;
}

static void discard_array_operand(Compiler* compiler, Operand value, Type type)
{
    if (value.allocation && value.owned_members != OwnedMembersNone) {
        emit_array_members_cleanup(compiler, type, value.reg, value.owned_members);
    }

    discard_value(compiler, value);
}

static Operand create_array_binary_offset(Compiler* compiler, size_t stride,
    size_t shared_stride, Operand shared_offset)
{
    if (stride == shared_stride) {
        return shared_offset;
    }

    Operand offset = compile_usize_literal(compiler, 0);
    offset.temporary = false;

    return offset;
}

static ArrayBinaryOffsets create_array_binary_offsets(Compiler* compiler, const BinaryOperation* operation)
{
    Type left_leaf = get_array_leaf_type(operation->left_type);
    Type right_leaf = get_array_leaf_type(operation->right_type);
    Type result_leaf = get_array_leaf_type(operation->result_type);

    ArrayBinaryOffsets offsets;
    offsets.left_stride = 0;
    offsets.right_stride = 0;

    if (is_array_type(operation->left_type.kind)) {
        offsets.left_stride = get_type_storage_size(left_leaf);
    }

    if (is_array_type(operation->right_type.kind)) {
        offsets.right_stride = get_type_storage_size(right_leaf);
    }

    offsets.result_stride = get_type_storage_size(result_leaf);
    offsets.left = create_array_binary_offset(compiler, offsets.left_stride, SIZE_MAX, (Operand){0});
    offsets.right = create_array_binary_offset(compiler, offsets.right_stride, offsets.left_stride, offsets.left);
    offsets.result = offsets.left;

    if (is_equality_token(operation->operator_type)) {
        offsets.result_stride = offsets.left_stride;

        return offsets;
    }

    if (offsets.result_stride == offsets.right_stride) {
        offsets.result = offsets.right;

        return offsets;
    }

    offsets.result = create_array_binary_offset(compiler, offsets.result_stride, offsets.left_stride, offsets.left);

    return offsets;
}

static void advance_array_binary_offsets(Compiler* compiler, const ArrayBinaryOffsets* offsets)
{
    advance_offset(compiler, offsets->left, offsets->left_stride);

    if (offsets->right.reg != offsets->left.reg) {
        advance_offset(compiler, offsets->right, offsets->right_stride);
    }

    if (offsets->result.reg != offsets->left.reg && offsets->result.reg != offsets->right.reg) {
        advance_offset(compiler, offsets->result, offsets->result_stride);
    }
}

static void compile_array_prefix_loop(Compiler* compiler, TokenType operator_type, Operand source,
    Operand result, Type type)
{
    Type leaf = get_array_leaf_type(type);
    size_t stride = get_type_storage_size(leaf);
    size_t size = get_type_storage_size(type);
    Operand offset = compile_usize_literal(compiler, 0);
    
    offset.temporary = false;

    Operand end = compile_usize_literal(compiler, size);
    int condition = allocate_register(compiler);
    Opcode compare = get_three_way_opcode(TypeUsize, TokenEqualEqual);
    CodeObject* code = get_current_code_object(compiler);
    size_t start = count_code_object(code);

    compiler->peephole_barrier = start;
    emit_instruction(compiler, compare, condition, offset.reg, end.reg);

    size_t exit_jump = emit_jump(compiler, OpBz, condition);
    Operand element = load_memory_value(compiler, source, offset, leaf);
    Operand value = emit_prefix_operand(compiler, operator_type, leaf, element);

    store_memory_value_at_offset(compiler, result, value, offset, leaf);
    advance_offset(compiler, offset, stride);
    emit_loop_jump(compiler, start);
    patch_jump(compiler, exit_jump);
}

static Operand compile_array_leaf_binary(Compiler* compiler, const BinaryOperation* operation,
    Operand left, Operand right, Type left_type, Type right_type)
{
    BinaryOperation leaf = *operation;
    leaf.result_type = get_array_leaf_type(operation->result_type);
    leaf.left_type = left_type;
    leaf.right_type = right_type;

    if (is_equality_token(leaf.operator_type)) {
        leaf.operator_type = TokenEqualEqual;
    }

    return emit_element_binary(compiler, &leaf, left, right);
}

static Operand load_array_binary_operand(Compiler* compiler, Operand source, Operand offset, Type type)
{
    if (!is_array_type(type.kind)) {
        source.temporary = false;

        return source;
    }

    Type leaf = get_array_leaf_type(type);

    return load_memory_value(compiler, source, offset, leaf);
}

static void compile_array_binary_body(Compiler* compiler, const BinaryOperation* operation,
    Operand left, Operand right, Operand result, const ArrayBinaryOffsets* offsets)
{
    Type left_type = operation->left_type;
    Type right_type = operation->right_type;
    Type left_leaf = get_array_leaf_type(left_type);
    Type right_leaf = get_array_leaf_type(right_type);
    Operand left_value = load_array_binary_operand(compiler, left, offsets->left, left_type);
    Operand right_value = load_array_binary_operand(compiler, right, offsets->right, right_type);
    Operand value = compile_array_leaf_binary(compiler, operation, left_value, right_value, left_leaf, right_leaf);
    bool equality = is_equality_token(operation->operator_type);

    if (equality) {
        emit_operand_mov(compiler, result.reg, value);

        return;
    }

    bool replaces_owned_members = left.reg == result.reg && left.owned_members == OwnedMembersConcatenated;

    if (replaces_owned_members) {
        emit_array_element_cleanup(compiler, left_leaf, left_value.reg, left.owned_members);
    }

    Type result_leaf = get_array_leaf_type(operation->result_type);

    store_memory_value_at_offset(compiler, result, value, offsets->result, result_leaf);
}

static void compile_array_binary_loop(Compiler* compiler, const BinaryOperation* operation,
    Operand left, Operand right, Operand result)
{
    bool left_array = is_array_type(operation->left_type.kind);
    Type shape = left_array ? operation->left_type : operation->right_type;
    size_t size = get_type_storage_size(shape);
    int previous_register_count = compiler->register_count;
    ArrayBinaryOffsets offsets = create_array_binary_offsets(compiler, operation);
    Operand position = left_array ? offsets.left : offsets.right;
    Operand end = compile_usize_literal(compiler, size);
    int condition = allocate_register(compiler);
    int body_register_count = compiler->register_count;
    Opcode compare = get_three_way_opcode(TypeUsize, TokenEqualEqual);
    CodeObject* code = get_current_code_object(compiler);
    size_t start = count_code_object(code);
    compiler->peephole_barrier = start;

    emit_instruction(compiler, compare, condition, position.reg, end.reg);
    size_t exit_jump = emit_jump(compiler, OpBz, condition);

    compile_array_binary_body(compiler, operation, left, right, result, &offsets);

    compiler->register_count = body_register_count;
    bool equality = is_equality_token(operation->operator_type);
    size_t unequal_jump = 0;

    if (equality) {
        unequal_jump = emit_jump(compiler, OpBz, result.reg);
    }

    advance_array_binary_offsets(compiler, &offsets);
    emit_loop_jump(compiler, start);
    patch_jump(compiler, exit_jump);

    if (equality) {
        patch_jump(compiler, unequal_jump);
    }

    compiler->register_count = previous_register_count;
}

static bool record_array_element_ownership(const ASTNode* element, Type type, Operand value, size_t offset,
    Vector* pooled)
{
    if (type.kind != TypeString) {
        return value.owned_members != OwnedMembersNone;
    }

    if (element->type != ASTString) {
        return value.allocation;
    }

    void* position = (void*)(uintptr_t)offset;

    push_vector_item(pooled, position);

    return true;
}

static bool compile_array_leaf(Compiler* compiler, ASTNode* element, Operand array, Type type, size_t offset,
    Vector* pooled)
{
    Operand value = compile_converted_expression(compiler, element, type, false);

    store_memory_value(compiler, array, value, offset, type);
    release_operand(compiler, value);

    return record_array_element_ownership(element, type, value, offset, pooled);
}

static bool compile_array_element(Compiler* compiler, ASTNode* element, Operand array, Type type, size_t offset,
    Vector* pooled)
{
    if (get_reference_type(element) != RefNone) {
        Operand value = compile_reference_expression(compiler, element);

        store_memory_slots(compiler, array, value, offset);
        release_operand(compiler, value);

        return false;
    }

    if (element->type == ASTArray) {
        return compile_array_into(compiler, element, array, offset, pooled);
    }

    if (is_owned_type(type)) {
        return compile_inline_array_store(compiler, array, offset, element, type);
    }

    return compile_array_leaf(compiler, element, array, type, offset, pooled);
}

static void compile_array_fill_loop(Compiler* compiler, Operand array, Operand value, Type type, size_t offset,
    size_t size)
{
    size_t stride = get_type_storage_size(type);
    Operand index = compile_usize_literal(compiler, offset);
    Operand end = compile_usize_literal(compiler, offset + size);
    Operand step = compile_usize_literal(compiler, stride);
    int condition = allocate_register(compiler);
    Opcode compare = OpCmpU32;
    Opcode add = get_integer_opcode(TypeUsize, IntAdd);
    Opcode store = get_memory_store_opcode(type);

    if (sizeof(void*) == sizeof(uint64_t)) {
        compare = OpCmpU64;
    }

    CodeObject* code = get_current_code_object(compiler);
    size_t start = count_code_object(code);
    compiler->peephole_barrier = start;
    emit_instruction(compiler, compare, condition, index.reg, end.reg);

    size_t exit_jump = emit_jump(compiler, OpBz, condition);

    emit_instruction(compiler, store, value.reg, array.reg, index.reg);
    emit_instruction(compiler, add, index.reg, index.reg, step.reg);
    emit_loop_jump(compiler, start);
    patch_jump(compiler, exit_jump);
    release_register(compiler);
    release_operand(compiler, step);
    release_operand(compiler, end);
    release_operand(compiler, index);
}

static void compile_array_fill_into(Compiler* compiler, ASTNode* ast, Operand array, size_t offset)
{
    Type type = ast->array.type_id;
    type = get_type_representation(type);
    Type leaf = get_array_leaf_type(type);
    ASTNode* expression = ast->array.elements.data[0];
    Operand value = compile_converted_expression(compiler, expression, leaf, false);
    size_t size = get_type_storage_size(type);

    compile_array_fill_loop(compiler, array, value, leaf, offset, size);
    release_operand(compiler, value);
}

static Type get_array_initializer_element_type(const ASTNode* ast)
{
    if (ast->array.flat) {
        return get_array_leaf_type(ast->array.type_id);
    }

    Type type = get_node_representation(ast);

    return get_type_representation(type.array->element_type);
}

static bool compile_array_into(Compiler* compiler, ASTNode* ast, Operand array, size_t offset, Vector* pooled)
{
    if (ast->array.fill) {
        compile_array_fill_into(compiler, ast, array, offset);

        return false;
    }

    Type type = get_array_initializer_element_type(ast);
    Type source = get_node_representation(ast);
    const ArrayType* dimension = ast->array.flat ? get_array_leaf_dimension(source) : source.array;
    size_t stride = get_array_stride(dimension);
    bool owns_fields = true;

    for (size_t i = 0; i < ast->array.elements.count; i++) {
        ASTNode* element = ast->array.elements.data[i];
        size_t position = offset + i * stride;
        bool owns_element = compile_array_element(compiler, element, array, type, position, pooled);
        owns_fields = owns_fields && owns_element;
    }

    return owns_fields;
}

static Operand create_array_binary_result(Compiler* compiler, TokenType operator_type, Type type, bool same_shape)
{
    bool equality = is_equality_token(operator_type);

    if (equality) {
        int reg = emit_ldi(compiler, same_shape);

        return make_operand(reg, true);
    }

    Operand result = compile_array_new(compiler, type);
    Type leaf = get_array_leaf_type(type);

    result.owned_members = get_array_owned_members(leaf, operator_type == TokenPlus);

    return result;
}

static void emit_array_binary_result(Compiler* compiler, const BinaryOperation* operation,
    Operand left, Operand right, Operand result, bool same_shape)
{
    if (same_shape) {
        compile_array_binary_loop(compiler, operation, left, right, result);
    }

    if (operation->operator_type == TokenNotEqual || operation->operator_type == TokenNotEqualEqual) {
        emit_instruction(compiler, OpNot, result.reg, result.reg, 0);
    }
}

static void copy_pooled_array_elements(Compiler* compiler, Operand array, Type leaf, const Vector* pooled)
{
    Opcode load = get_memory_load_opcode(leaf);
    Opcode store = get_memory_store_opcode(leaf);

    for (size_t i = 0; i < pooled->count; i++) {
        size_t offset = (uintptr_t)pooled->data[i];
        int reg = allocate_register(compiler);
        Operand pooled_value = make_operand(reg, true);

        emit_memory_access(compiler, load, reg, array.reg, offset);

        Operand copy = own_value(compiler, pooled_value, leaf);

        emit_memory_access(compiler, store, copy.reg, array.reg, offset);
        release_operand(compiler, copy);
    }
}

static OwnedMembers finish_array_member_ownership(Compiler* compiler, Operand array, Type type, const Vector* pooled)
{
    Type leaf = get_array_leaf_type(type);
    leaf = get_type_representation(leaf);

    if (leaf.kind != TypeString) {
        return get_array_owned_members(leaf, false);
    }

    if (pooled->count == count_array_leaves(type)) {
        return OwnedMembersNone;
    }

    copy_pooled_array_elements(compiler, array, leaf, pooled);

    return OwnedMembersConcatenated;
}

Operand compile_array(Compiler* compiler, ASTNode* ast)
{
    Type type = ast->array.type_id;
    Operand array = compile_array_new(compiler, type);
    Vector pooled = {0};
    bool owns_fields = compile_array_into(compiler, ast, array, 0, &pooled);

    if (owns_fields) {
        array.owned_members = finish_array_member_ownership(compiler, array, type, &pooled);
    }

    free_vector(&pooled);

    return array;
}

Operand compile_array_binary(Compiler* compiler, ASTNode* ast, Type left_type, Type right_type)
{
    TokenType operator_type = ast->binary.operator.type;
    bool broadcast = is_array_type(left_type.kind) != is_array_type(right_type.kind);
    bool same_shape = broadcast || array_shapes_equal(left_type, right_type);
    Operand result = create_array_binary_result(compiler, operator_type, ast->binary.type_id, same_shape);
    int previous_register_count = compiler->register_count;
    Operand left = compile_expression(compiler, ast->binary.left_expr, false);
    left = materialize_operand(compiler, left);
    Operand right = compile_expression(compiler, ast->binary.right_expr, false);
    right = materialize_operand(compiler, right);

    BinaryOperation operation = {
        .operator_type = operator_type,
        .left_type = left_type,
        .right_type = right_type,
        .operand_type = ast->binary.operand_type,
        .result_type = ast->binary.type_id
    };

    operation.result_type = get_type_representation(operation.result_type);
    operation.operand_type = get_type_representation(operation.operand_type);

    emit_array_binary_result(compiler, &operation, left, right, result, same_shape);
    discard_array_operand(compiler, right, right_type);
    discard_array_operand(compiler, left, left_type);

    compiler->register_count = previous_register_count;

    return result;
}

void compile_array_compound_assignment(Compiler* compiler, ASTNode* ast)
{
    ASTNode* symbol = ast->assignment.symbol;
    Type left_type = get_node_representation(symbol);
    Type right_type = get_node_representation(ast->assignment.expr);
    Type operand_type = get_type_representation(ast->assignment.operand_type);
    TokenType operator_type = get_assignment_binary_token(ast->assignment.operator.type);

    BinaryOperation operation = {
        .operator_type = operator_type,
        .left_type = left_type,
        .right_type = right_type,
        .operand_type = operand_type,
        .result_type = left_type
    };

    int previous_register_count = compiler->register_count;
    Operand left = load_variable_value(compiler, symbol);
    left = materialize_operand(compiler, left);

    left.owned_members = get_binding_owned_members(&compiler->layout, symbol);
    bool owns_previous = left.owned_members == OwnedMembersConcatenated;

    Operand right = compile_expression(compiler, ast->assignment.expr, false);
    right = materialize_operand(compiler, right);
    compile_array_binary_loop(compiler, &operation, left, right, left);
    discard_array_operand(compiler, right, right_type);

    bool appends_strings = operator_type == TokenPlus && !owns_previous && has_string_values(left_type);

    if (appends_strings && can_own_appended_members(compiler, ast)) {
        set_binding_owned_members(&compiler->layout, symbol, OwnedMembersConcatenated);
    }

    compiler->register_count = previous_register_count;
}

static Operand finish_indexed_array_copy(Compiler* compiler, Operand result, Operand owner)
{
    if (!owner.allocation) {
        return result;
    }

    emit_free(compiler, owner.reg);

    if (!result.temporary) {
        release_operand(compiler, owner);

        return result;
    }

    emit_operand_mov(compiler, owner.reg, result);
    release_operand(compiler, result);

    result.reg = owner.reg;

    return result;
}

static Operand compile_indexed_array(Compiler* compiler, ASTNode* ast, const Builtin* builtin, bool discard)
{
    Operand owner = no_operand();
    Operand source = compile_index_address(compiler, ast, &owner);

    if (!builtin && !ast->index.moves_value && !owner.allocation) {
        return source;
    }

    Type type = get_node_representation(ast);

    if (!builtin) {
        builtin = resolve_builtin("copy", &type, 1);
    }

    Operand result = emit_array_copy(compiler, builtin, type, source, discard);

    return finish_indexed_array_copy(compiler, result, owner);
}

Operand compile_array_copy(Compiler* compiler, ASTNode* ast, bool discard)
{
    ASTNode* argument = ast->builtin_call.args.data[0];
    const Builtin* builtin = ast->builtin_call.builtin;

    if (is_inline_array_index(argument)) {
        return compile_indexed_array(compiler, argument, builtin, discard);
    }

    Type type = get_node_representation(argument);
    Operand source = compile_expression(compiler, argument, false);

    return emit_array_copy(compiler, builtin, type, source, discard);
}

Operand compile_array_index(Compiler* compiler, ASTNode* ast)
{
    return compile_indexed_array(compiler, ast, NULL, false);
}

Operand compile_array_length(Compiler* compiler, ASTNode* ast, bool discard)
{
    ASTNode* argument = ast->builtin_call.args.data[0];
    Type type = get_node_representation(argument);

    compile_expression(compiler, argument, true);

    if (discard) {
        return no_operand();
    }

    return compile_usize_literal(compiler, type.array->count);
}

Operand compile_array_prefix(Compiler* compiler, ASTNode* ast, Type type)
{
    Operand result = compile_array_new(compiler, type);
    int previous_register_count = compiler->register_count;
    Operand source = compile_expression(compiler, ast->prefix.expr, false);
    source = materialize_operand(compiler, source);

    compile_array_prefix_loop(compiler, ast->prefix.operator.type, source, result, type);
    discard_array_operand(compiler, source, type);

    Type leaf = get_array_leaf_type(type);

    result.owned_members = get_array_owned_members(leaf, false);
    compiler->register_count = previous_register_count;

    return result;
}

bool compile_inline_array_store(Compiler* compiler, Operand buffer, size_t offset, ASTNode* expression, Type type)
{
    Operand value = compile_owned_expression(compiler, expression, type);

    store_memory_value(compiler, buffer, value, offset, type);
    discard_value(compiler, value);

    return value.owned_members != OwnedMembersNone;
}

Operand emit_array_binary(Compiler* compiler, TokenType operator_type, Type left_type, Type right_type,
    Type result_type, Type operand_type, Operand left, Operand right)
{
    bool broadcast = is_array_type(left_type.kind) != is_array_type(right_type.kind);
    bool same_shape = broadcast || array_shapes_equal(left_type, right_type);
    Operand result = create_array_binary_result(compiler, operator_type, result_type, same_shape);
    int previous_register_count = compiler->register_count;

    BinaryOperation operation = {
        .operator_type = operator_type,
        .left_type = left_type,
        .right_type = right_type,
        .operand_type = operand_type,
        .result_type = result_type
    };

    operation.result_type = get_type_representation(operation.result_type);
    operation.operand_type = get_type_representation(operation.operand_type);
    
    left.temporary = false;
    right.temporary = false;
    left = materialize_operand(compiler, left);
    right = materialize_operand(compiler, right);

    emit_array_binary_result(compiler, &operation, left, right, result, same_shape);
    discard_array_operand(compiler, right, right_type);
    discard_array_operand(compiler, left, left_type);

    compiler->register_count = previous_register_count;

    return result;
}

Operand emit_array_copy(Compiler* compiler, const Builtin* definition, Type type, Operand source, bool discard)
{
    Type types[] = {type, {.kind = TypeUsize}};
    size_t size = get_type_storage_size(type);

    Builtin builtin = *definition;
    builtin.param_count = 2;
    builtin.params[1] = TypeUsize;

    Operand arguments[2];
    arguments[0] = source;
    arguments[1] = compile_usize_literal(compiler, size);

    Operand result = emit_builtin_operands(compiler, &builtin, types, arguments, 2, discard);
    Type leaf = get_array_storage_leaf(type);
    result.owned_members = get_array_owned_members(leaf, false);

    if (!discard && result.owned_members != OwnedMembersNone) {
        emit_array_member_loop(compiler, result, type, leaf, result.owned_members, definition);
    }

    return result;
}

void emit_array_members_cleanup(Compiler* compiler, Type type, int reg, OwnedMembers members)
{
    Type leaf = get_array_storage_leaf(type);
    bool concatenation = members == OwnedMembersConcatenated;
    OwnedMembers owned_members = get_array_owned_members(leaf, concatenation);

    if (owned_members == OwnedMembersNone) {
        return;
    }

    Type pointer_type = {.kind = TypeUsize};
    Operand array = make_operand(reg, false);
    Operand zero = compile_usize_literal(compiler, 0);
    Operand present = emit_numeric_comparison(compiler, TokenNotEqual, pointer_type, array, zero);
    size_t skip = emit_condition_jump(compiler, present);

    release_operand(compiler, present);
    emit_array_member_loop(compiler, array, type, leaf, owned_members, NULL);
    patch_jump(compiler, skip);
}

Operand emit_array_prefix(Compiler* compiler, TokenType operator_type, Type type, Operand source)
{
    Operand result = compile_array_new(compiler, type);
    int previous_register_count = compiler->register_count;
    source.temporary = false;
    source = materialize_operand(compiler, source);

    compile_array_prefix_loop(compiler, operator_type, source, result, type);

    Type leaf = get_array_leaf_type(type);
    
    result.owned_members = get_array_owned_members(leaf, false);
    compiler->register_count = previous_register_count;

    return result;
}
