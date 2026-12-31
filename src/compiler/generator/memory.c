#include "compiler/generator/memory.h"
#include "builtin/builtin.h"
#include "builtin/memory.h"
#include "common/array_type.h"
#include "common/type.h"
#include "compiler/generator/constant.h"
#include "compiler/generator/emitter.h"
#include "compiler/generator/expression.h"
#include "compiler/generator/function.h"
#include "compiler/generator/opcode.h"
#include "compiler/generator/type_layout.h"
#include "runtime/value.h"
#include "vm/opcode.h"
#include <stdint.h>

static void advance_offset_register(Compiler* compiler, Operand offset, size_t stride)
{
    Operand step = compile_usize_literal(compiler, stride);
    Opcode opcode = get_integer_opcode(TypeUsize, IntAdd);

    reserve_pointer_padding(compiler);
    emit_instruction(compiler, opcode, offset.reg, offset.reg, step.reg);
    release_pointer_padding(compiler);
    release_operand(compiler, step);
}

static Operand offset_memory_buffer(Compiler* compiler, Operand buffer, Operand offset)
{
    buffer.temporary = false;
    offset.temporary = false;
    buffer = materialize_operand(compiler, buffer);

    emit_buffer_offset(compiler, buffer, offset);

    return buffer;
}

static Operand load_indexed_slots(Compiler* compiler, Operand buffer, Operand offset, Type type)
{
    Operand address = offset_memory_buffer(compiler, buffer, offset);
    Operand value = load_memory_slots(compiler, address, 0, type);

    emit_operand_mov(compiler, address.reg, value);

    value.reg = address.reg;
    value.temporary = false;
    compiler->register_count = value.reg + value.slots;

    return value;
}

static void copy_memory_element(Compiler* compiler, Operand buffer, Operand source, size_t offset,
    size_t position, Type type)
{
    type = get_type_representation(type);

    if (uses_value_cells(type.kind)) {
        Operand value = load_memory_slots(compiler, source, position, type);

        store_memory_slots(compiler, buffer, value, offset + position);
        release_operand(compiler, value);

        return;
    }

    size_t slots = get_type_slot_count(type.kind);
    int destination = allocate_registers(compiler, slots);
    Opcode load = get_memory_load_opcode(type);
    Opcode store = get_memory_store_opcode(type);

    emit_memory_access(compiler, load, destination, source.reg, position);
    emit_memory_access(compiler, store, destination, buffer.reg, offset + position);

    Operand value = {destination, true, slots, false, false, OwnedMembersNone};

    release_operand(compiler, value);
}

void advance_offset(Compiler* compiler, Operand offset, size_t stride)
{
    if (stride > INT8_MAX) {
        advance_offset_register(compiler, offset, stride);

        return;
    }

    Opcode opcode = get_width_opcode(TypeUsize, OpAddiI64, OpAddiI32, OpAddiI16, OpAddiI8);

    emit_instruction(compiler, opcode, offset.reg, offset.reg, stride);
}

void emit_free(Compiler* compiler, int reg)
{
    static const Builtin builtin = {
        .name = "free",
        .entry = builtin_free,
        .param_count = 1,
        .params = {TypeUsize},
        .return_type_id = TypeVoid,
        .constant_evaluable = true
    };

    size_t position = find_builtin_function_position(compiler, &builtin);

    if (position == SIZE_MAX) {
        position = add_builtin_function(compiler, &builtin);
    }

    FunctionObject* function = get_vector_at(&compiler->module->functions, position);
    Operand pointer = make_operand(reg, false);

    compile_call_with_argument(compiler, function, position, pointer, true);
}

void emit_memory_access(Compiler* compiler, Opcode opcode, int value, int buffer, size_t offset)
{
    if (offset <= UINT8_MAX) {
        Opcode immediate = get_immediate_opcode(opcode);

        emit_instruction(compiler, immediate, value, buffer, offset);

        return;
    }

    Operand index = compile_usize_literal(compiler, offset);

    emit_instruction(compiler, opcode, value, buffer, index.reg);
    release_operand(compiler, index);
}

Operand load_memory_slots(Compiler* compiler, Operand buffer, size_t offset, Type type)
{
    size_t slots = get_value_slot_count(type);
    int reg = allocate_registers(compiler, slots);
    Opcode load = get_value_width_opcode(OpLdm64, OpLdm32);

    for (size_t i = 0; i < slots; i++) {
        emit_memory_access(compiler, load, reg + i, buffer.reg, offset + i * sizeof(Value));
    }

    return make_typed_operand(reg, true, type);
}

Operand load_memory_value(Compiler* compiler, Operand buffer, Operand offset, Type type)
{
    type = get_type_representation(type);

    if (uses_value_cells(type.kind)) {
        return load_indexed_slots(compiler, buffer, offset, type);
    }

    size_t slots = get_type_slot_count(type.kind);
    int reg = allocate_registers(compiler, slots);
    Opcode opcode = get_memory_load_opcode(type);

    emit_instruction(compiler, opcode, reg, buffer.reg, offset.reg);

    Operand value = {reg, true, slots, false, false, OwnedMembersNone};
    value = normalize_integer_operand(compiler, value, type);
    value.temporary = false;

    return value;
}

void store_memory_slots(Compiler* compiler, Operand buffer, Operand value, size_t offset)
{
    Opcode store = get_value_width_opcode(OpStm64, OpStm32);

    for (size_t i = 0; i < value.slots; i++) {
        emit_memory_access(compiler, store, value.reg + i, buffer.reg, offset + i * sizeof(Value));
    }
}

void store_memory_value(Compiler* compiler, Operand buffer, Operand value, size_t offset, Type type)
{
    type = get_type_representation(type);

    if (uses_value_cells(type.kind)) {
        store_memory_slots(compiler, buffer, value, offset);

        return;
    }

    if (!is_array_type(type.kind)) {
        Opcode opcode = get_memory_store_opcode(type);

        emit_memory_access(compiler, opcode, value.reg, buffer.reg, offset);

        return;
    }

    Type leaf = get_array_storage_leaf(type);
    size_t size = get_type_storage_size(leaf);
    size_t total_size = get_type_storage_size(type);

    for (size_t position = 0; position < total_size; position += size) {
        copy_memory_element(compiler, buffer, value, offset, position, leaf);
    }
}

void store_memory_value_at_offset(Compiler* compiler, Operand buffer, Operand value, Operand offset, Type type)
{
    type = get_type_representation(type);

    if (uses_value_cells(type.kind)) {
        Operand address = offset_memory_buffer(compiler, buffer, offset);

        store_memory_slots(compiler, address, value, 0);
        release_operand(compiler, address);

        return;
    }

    Opcode store = get_memory_store_opcode(type);

    emit_instruction(compiler, store, value.reg, buffer.reg, offset.reg);
}

void store_reference_value(Compiler* compiler, Operand reference, Operand value, Type type)
{
    Type representation = get_type_representation(type);

    if (is_array_type(representation.kind)) {
        emit_instruction(compiler, OpStr, value.reg, reference.reg, 0);

        return;
    }

    store_memory_value(compiler, reference, value, 0, type);
}
