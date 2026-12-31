#include "compiler/generator/index.h"
#include "builtin/builtin.h"
#include "common/array_type.h"
#include "common/vector.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/generator/aggregate.h"
#include "compiler/generator/array.h"
#include "compiler/generator/constant.h"
#include "compiler/generator/conversion.h"
#include "compiler/generator/emitter.h"
#include "compiler/generator/expression.h"
#include "compiler/generator/function.h"
#include "compiler/generator/generator.h"
#include "compiler/generator/memory.h"
#include "compiler/generator/opcode.h"
#include "compiler/generator/operand.h"
#include "compiler/generator/storage_layout.h"
#include "compiler/generator/tuple.h"
#include "compiler/generator/type_layout.h"
#include "compiler/generator/value_ownership.h"
#include "compiler/diagnostics.h"
#include "runtime/function_object.h"
#include "runtime/value.h"
#include <stddef.h>
#include <stdint.h>

static uint64_t read_compiled_integer_constant(Compiler* compiler, ASTNode* ast)
{
    Type type = get_node_representation(ast);
    size_t position = ast->prefix.constant_position;
    const Value* constants = compiler->module->constants.data;
    size_t size = get_integer_type_size(type.kind);

    if (size == sizeof(uint64_t)) {
        return read_u64(constants, position);
    }

    if (is_signed_integer_type(type.kind)) {
        return (uint64_t)read_signed_value(constants[position], type);
    }

    return read_unsigned_value(constants[position], type);
}

static void resolve_index_constant(Compiler* compiler, ASTNode* ast)
{
    Type source = get_node_representation(ast->index.target);

    if (ast->index.constant || is_slice_type(source.kind)) {
        return;
    }

    ASTNode* expression = get_index_constant_expression(ast->index.index);

    if (!expression) {
        return;
    }

    if (!expression->prefix.evaluated) {
        evaluate_constant_expression(compiler, expression);
    }

    uint64_t value = read_compiled_integer_constant(compiler, expression);
    Type type = get_node_representation(ast->index.target);

    if (value > SIZE_MAX || value >= type.array->count) {
        Token token = ast->index.token;

        fatal_source_error(token.line, token.column, "Array index is out of bounds");
    }

    ast->index.constant = true;
    ast->index.position = (size_t)value;
}

static void compile_index_bounds_check(Compiler* compiler, Operand index, Operand length)
{
    Type type = {.kind = TypeUsize};
    index.temporary = false;
    Operand condition = emit_numeric_comparison(compiler, TokenGreaterEqual, type, index, length);
    size_t valid_jump = emit_condition_jump(compiler, condition);

    release_operand(compiler, condition);
    compile_index_panic(compiler);
    patch_jump(compiler, valid_jump);
}

static Operand compile_runtime_index_offset(Compiler* compiler, ASTNode* ast, Operand buffer)
{
    Type type = get_node_representation(ast->index.target);
    const ArrayType* info = type.array;
    size_t stride = get_array_stride(info);
    Type index_type = {.kind = TypeUsize};
    Operand index = compile_converted_expression(compiler, ast->index.index, index_type, false);

    index = materialize_operand(compiler, index);

    reserve_pointer_padding(compiler);

    Operand length;

    if (is_slice_type(type.kind)) {
        length = make_operand(buffer.reg + 1, false);
    } else {
        length = compile_usize_literal(compiler, info->count);
    }

    compile_index_bounds_check(compiler, index, length);
    scale_index(compiler, index, stride);
    release_pointer_padding(compiler);

    return index;
}

static void offset_buffer_by_runtime_index(Compiler* compiler, Operand buffer, ASTNode* ast)
{
    reserve_pointer_padding(compiler);

    Operand offset = compile_runtime_index_offset(compiler, ast, buffer);

    emit_buffer_offset(compiler, buffer, offset);
    release_pointer_padding(compiler);
}

static Operand compile_index_target(Compiler* compiler, ASTNode* ast, Operand* owner)
{
    if (owner && is_inline_array_index(ast) && !ast->index.moves_value) {
        return compile_index_address(compiler, ast, owner);
    }

    return compile_expression(compiler, ast, false);
}

static Operand preserve_index_owner(Operand buffer, Operand* owner)
{
    if (owner && buffer.allocation) {
        *owner = buffer;
        buffer.temporary = false;
        buffer.allocation = false;
    }

    return buffer;
}

static Operand compile_runtime_index_address(Compiler* compiler, ASTNode* ast, Operand* owner)
{
    Operand buffer = compile_index_target(compiler, ast->index.target, owner);
    buffer = preserve_index_owner(buffer, owner);
    buffer = materialize_operand(compiler, buffer);

    offset_buffer_by_runtime_index(compiler, buffer, ast);
    buffer.allocation = false;

    if (buffer.pair) {
        release_register(compiler);

        buffer = make_operand(buffer.reg, true);
    }

    return buffer;
}

static size_t get_index_byte_offset(ASTNode* ast)
{
    Type type = get_node_representation(ast->index.target);

    if (type.kind == TypeTuple) {
        size_t offset = get_tuple_element_offset(type.tuple, ast->index.position);

        return offset * sizeof(Value);
    }

    size_t stride = get_array_stride(type.array);

    return ast->index.position * stride;
}

static bool is_inline_index(ASTNode* ast)
{
    if (!is_constant_index(ast)) {
        return false;
    }

    Type source = get_node_representation(ast->index.target);
    Type type = ast->index.type_id;
    type = get_type_representation(type);
    bool pointer_element = is_array_type(type.kind) || get_reference_type(ast) != RefNone;

    if (source.kind == TypeTuple) {
        return !pointer_element;
    }

    return get_reference_type(ast) == RefNone;
}

static ASTNode* get_index_base(ASTNode* ast, size_t* offset)
{
    ASTNode* base = ast;
    *offset = 0;

    while (is_inline_index(base)) {
        *offset += get_index_byte_offset(base);
        base = base->index.target;
    }

    return base;
}

static Operand compile_index_buffer(Compiler* compiler, ASTNode* ast, size_t* offset, Operand* owner)
{
    resolve_index_constant(compiler, ast);

    if (ast->index.constant && get_reference_type(ast) != RefNone) {
        *offset = get_index_byte_offset(ast);

        return compile_index_target(compiler, ast->index.target, owner);
    }

    ASTNode* base = get_index_base(ast, offset);
    if (base == ast) {
        return compile_runtime_index_address(compiler, ast, owner);
    }

    Type type = get_node_representation(base);

    if (type.kind == TypeTuple) {
        return compile_tuple_address(compiler, base);
    }

    return compile_index_target(compiler, base, owner);
}

static void compile_runtime_index_load(Compiler* compiler, ASTNode* ast, int destination)
{
    Operand owner = no_operand();
    Operand buffer = compile_index_target(compiler, ast->index.target, &owner);
    buffer = materialize_operand(compiler, buffer);

    Operand offset = compile_runtime_index_offset(compiler, ast, buffer);
    Opcode opcode = get_memory_load_opcode(ast->index.type_id);

    emit_instruction(compiler, opcode, destination, buffer.reg, offset.reg);
    release_operand(compiler, offset);
    discard_value(compiler, buffer);
    discard_value(compiler, owner);
}

static void compile_index_load(Compiler* compiler, ASTNode* ast, int destination)
{
    resolve_index_constant(compiler, ast);

    if (!ast->index.constant) {
        compile_runtime_index_load(compiler, ast, destination);

        return;
    }

    size_t offset;
    Operand owner = no_operand();
    Operand buffer = compile_index_buffer(compiler, ast, &offset, &owner);
    Opcode opcode = get_memory_load_opcode(ast->index.type_id);

    emit_memory_access(compiler, opcode, destination, buffer.reg, offset);
    discard_value(compiler, buffer);
    discard_value(compiler, owner);
}

static Operand compile_index_value(Compiler* compiler, ASTNode* ast, Operand buffer, size_t offset)
{
    Type type = get_type_representation(ast->index.type_id);

    if (ast->index.operator.type == TokenEqual) {
        return compile_converted_expression(compiler, ast->index.value, type, false);
    }

    size_t slots = get_type_slot_count(type.kind);
    int reg = allocate_registers(compiler, slots);
    Opcode opcode = get_memory_load_opcode(type);
    Operand left = {reg, true, slots, false, false, OwnedMembersNone};

    emit_memory_access(compiler, opcode, reg, buffer.reg, offset);

    left = normalize_integer_operand(compiler, left, type);
    Operand right = compile_converted_expression(compiler, ast->index.value, type, false);
    TokenType operator = get_assignment_binary_token(ast->index.operator.type);

    if (operator == TokenPower) {
        return emit_binary_builtin(compiler, operator, type, type, left, right);
    }

    return emit_binary_operator(compiler, operator, type, left, right);
}

static bool moves_owned_tuple_from_array(Compiler* compiler, ASTNode* ast)
{
    ASTNode* target = ast->index.target;

    if (!ast->index.moves_value || !is_identifier(target)) {
        return false;
    }

    ASTNode* binding = target->identifier.symbol;
    bool destructuring = is_binding_node(binding) && binding->binding.destructure_count;
    OwnedMembers members = get_binding_owned_members(&compiler->layout, binding);

    return destructuring && members == OwnedMembersArrays;
}

static Operand compile_cell_index(Compiler* compiler, ASTNode* ast, Type type)
{
    size_t slots = get_value_slot_count(type);
    int reg = allocate_registers(compiler, slots);
    Operand buffer = compile_index_address(compiler, ast, NULL);
    Operand value = load_memory_slots(compiler, buffer, 0, type);

    emit_operand_mov(compiler, reg, value);

    Operand result = make_typed_operand(reg, true, type);

    if (is_inline_aggregate(type.kind) && moves_owned_tuple_from_array(compiler, ast)) {
        Operand empty = compile_zero_aggregate(compiler, type);

        store_memory_slots(compiler, buffer, empty, 0);
        result.owned_members = OwnedMembersArrays;
    }

    compiler->register_count = reg + slots;

    return result;
}

Operand compile_index(Compiler* compiler, ASTNode* ast)
{
    Type source = get_node_representation(ast->index.target);

    if (source.kind == TypeTuple) {
        return compile_tuple_index(compiler, ast, false);
    }

    Type type = get_node_representation(ast);
    bool reference_item = get_reference_type(ast) != RefNone;

    if (reference_item && is_slice_type(type.kind)) {
        return compile_index_reference(compiler, ast);
    }

    if (reference_item) {
        Operand reference = compile_index_reference(compiler, ast);

        return dereference_operand(compiler, reference, type);
    }

    if (uses_value_cells(type.kind)) {
        return compile_cell_index(compiler, ast, type);
    }

    if (is_array_type(type.kind)) {
        return compile_array_index(compiler, ast);
    }

    size_t slots = get_type_slot_count(type.kind);
    int destination = allocate_registers(compiler, slots);

    compile_index_load(compiler, ast, destination);

    Operand result = {destination, true, slots, false, false, OwnedMembersNone};

    return normalize_integer_operand(compiler, result, ast->index.type_id);
}

Operand compile_index_address(Compiler* compiler, ASTNode* ast, Operand* owner)
{
    size_t offset;
    Operand buffer = compile_index_buffer(compiler, ast, &offset, owner);
    buffer = preserve_index_owner(buffer, owner);
    Operand address = offset_buffer(compiler, buffer, offset);

    address.allocation = false;

    return address;
}

static bool replaces_owned_string(const Compiler* compiler, ASTNode* ast, Type type)
{
    ASTNode* target = ast->index.target;

    if (type.kind != TypeString || !is_identifier(target)) {
        return false;
    }

    ASTNode* binding = target->identifier.symbol;
    OwnedMembers members = get_binding_owned_members(&compiler->layout, binding);

    return members == OwnedMembersConcatenated && ast->index.operator.type == TokenEqual;
}

static Operand compile_owned_string_replacement(Compiler* compiler, ASTNode* ast, Operand buffer, size_t offset,
    Type type)
{
    Operand value = compile_owned_expression(compiler, ast->index.value, type);
    int previous = allocate_register(compiler);
    Opcode load = get_memory_load_opcode(type);

    emit_memory_access(compiler, load, previous, buffer.reg, offset);
    emit_free(compiler, previous);
    release_register(compiler);

    return value;
}

static Operand compile_index_replacement(Compiler* compiler, ASTNode* ast, Operand buffer, size_t offset, Type type)
{
    if (replaces_owned_string(compiler, ast, type)) {
        return compile_owned_string_replacement(compiler, ast, buffer, offset, type);
    }

    return compile_index_value(compiler, ast, buffer, offset);
}

static void assign_reference_item(Compiler* compiler, ASTNode* ast, Type type)
{
    if (ast->index.operator.type == TokenEqual) {
        Operand address = compile_index_address(compiler, ast, NULL);
        Operand value = compile_reference_expression(compiler, ast->index.value);

        store_memory_slots(compiler, address, value, 0);
        release_operand(compiler, value);
        release_operand(compiler, address);

        return;
    }

    Operand reference = compile_index_reference(compiler, ast);
    Operand value = compile_index_value(compiler, ast, reference, 0);

    store_reference_value(compiler, reference, value, type);
    release_operand(compiler, value);
    release_operand(compiler, reference);
}

void compile_index_assignment(Compiler* compiler, ASTNode* ast)
{
    Type source = get_node_representation(ast->index.target);

    if (source.kind == TypeTuple) {
        compile_tuple_index_assignment(compiler, ast);

        return;
    }

    Type type = get_type_representation(ast->index.type_id);

    if (source.array->reference != RefNone) {
        assign_reference_item(compiler, ast, type);

        return;
    }

    bool copies_value = ast->index.operator.type == TokenEqual && is_owned_type(type);
    size_t offset;
    Operand buffer = compile_index_buffer(compiler, ast, &offset, NULL);

    buffer = materialize_operand(compiler, buffer);

    if (copies_value) {
        compile_inline_array_store(compiler, buffer, offset, ast->index.value, type);
    } else {
        Operand value = compile_index_replacement(compiler, ast, buffer, offset, type);

        store_memory_value(compiler, buffer, value, offset, type);
        release_operand(compiler, value);
    }

    release_operand(compiler, buffer);
}

void compile_index_panic(Compiler* compiler)
{
    static const char message[] = "Array index is out of bounds";
    size_t constant = find_string_constant(compiler->module, message, sizeof(message) - 1);

    if (constant == SIZE_MAX) {
        constant = add_string_constant(compiler->module, message, sizeof(message) - 1);
    }

    Type argument_types[] = {{.kind = TypeString}};
    const Builtin* builtin = resolve_builtin("panic", argument_types, 1);
    size_t position = find_builtin_function_position(compiler, builtin);

    if (position == SIZE_MAX) {
        position = add_builtin_function(compiler, builtin);
    }

    FunctionObject* function = get_vector_at(&compiler->module->functions, position);

    int reg = emit_ldc(compiler, constant);
    Operand argument = make_operand(reg, true);

    compile_call_with_argument(compiler, function, position, argument, true);
}

Operand compile_index_reference(Compiler* compiler, ASTNode* ast)
{
    Type source = get_node_representation(ast->index.target);

    if (source.kind == TypeTuple) {
        return compile_tuple_index(compiler, ast, true);
    }

    Type type = get_node_representation(ast);
    Type storage = is_slice_type(type.kind) ? type : (Type){.kind = TypeUsize};

    return compile_cell_index(compiler, ast, storage);
}

Operand offset_buffer(Compiler* compiler, Operand buffer, size_t offset)
{
    if (!offset) {
        return buffer;
    }

    buffer = materialize_operand(compiler, buffer);

    reserve_pointer_padding(compiler);

    Operand index = compile_usize_literal(compiler, offset);

    emit_buffer_offset(compiler, buffer, index);
    release_pointer_padding(compiler);

    return buffer;
}

void scale_index(Compiler* compiler, Operand index, size_t stride)
{
    if (stride == 1) {
        return;
    }

    if (stride <= INT8_MAX) {
        Opcode opcode = get_width_opcode(TypeUsize, OpMuliI64, OpMuliI32, OpMuliI16, OpMuliI8);

        emit_instruction(compiler, opcode, index.reg, index.reg, stride);

        return;
    }

    Operand step = compile_usize_literal(compiler, stride);
    Opcode opcode = get_integer_opcode(TypeUsize, IntMul);

    reserve_pointer_padding(compiler);
    emit_instruction(compiler, opcode, index.reg, index.reg, step.reg);
    release_pointer_padding(compiler);
    release_operand(compiler, step);
}
