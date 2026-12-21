#include "compiler/generator/operand.h"
#include "common/errors.h"
#include "common/math.h"
#include "common/vector.h"
#include "compiler/ast/ast.h"
#include "compiler/generator/emitter.h"
#include "compiler/generator/expression.h"
#include "compiler/generator/memory.h"
#include "compiler/generator/opcode.h"
#include "compiler/generator/type_layout.h"
#include "runtime/string_object.h"
#include "runtime/value.h"
#include <stddef.h>
#include <stdint.h>

static _Noreturn void top_level_register_index_overflow_error(void)
{
    fatal_error("Top-level code requires more than %u virtual registers", UINT16_MAX + 1u);
}

static Operand dereference_cells(Compiler* compiler, Operand operand, size_t slots)
{
    int reg = allocate_registers(compiler, slots);
    Opcode load = sizeof(Value) == 8 ? OpLdm64 : OpLdm32;

    for (size_t i = 0; i < slots; i++) {
        emit_memory_access(compiler, load, reg + i, operand.reg, i * sizeof(Value));
    }

    Operand result = {reg, true, slots, true, false, OwnedMembersNone};

    if (!operand.temporary) {
        return result;
    }

    emit_operand_mov(compiler, operand.reg, result);

    result.reg = operand.reg;
    compiler->register_count = result.reg + slots;

    return result;
}

int allocate_register(Compiler* compiler)
{
    check_register_count(compiler, compiler->register_count + 1);

    int reg = compiler->register_count++;
    int extent = compiler->register_count + 2;

    compiler->function->max_stack_count = MAX(compiler->function->max_stack_count, extent);

    return reg;
}

int allocate_registers(Compiler* compiler, size_t count)
{
    int first = compiler->register_count;

    for (size_t i = 0; i < count; i++) {
        allocate_register(compiler);
    }

    return first;
}

void check_register_count(Compiler* compiler, int count)
{
    if (count <= (int)UINT16_MAX + 1) {
        return;
    }

    ASTNode* function = get_current_function_definition(compiler);
    if (!function) {
        top_level_register_index_overflow_error();
    }

    function_register_index_overflow_error(function->function_definition.id->chars);
}

Operand dereference_operand(Compiler* compiler, Operand operand, Type type)
{
    type = get_type_representation(type);
    size_t slots = get_value_slot_count(type);

    if (type.kind == TypeTuple) {
        return dereference_cells(compiler, operand, slots);
    }

    size_t additional_slots = operand.temporary ? slots - 1 : slots;
    int reg = allocate_registers(compiler, additional_slots);

    if (operand.temporary) {
        reg = operand.reg;
    }

    if (is_array_type(type.kind)) {
        emit_instruction(compiler, OpLdr, reg, operand.reg, 0);

        return make_operand(reg, true);
    }

    Opcode load = get_memory_load_opcode(type);

    emit_memory_access(compiler, load, reg, operand.reg, 0);

    Operand result = {reg, true, slots, false, false, OwnedMembersNone};

    return normalize_integer_operand(compiler, result, type);
}

_Noreturn void function_register_index_overflow_error(const char* name)
{
    fatal_error("Function %s requires more than %u virtual registers", name, UINT16_MAX + 1u);
}

ASTNode* get_current_function_definition(Compiler* compiler)
{
    size_t count = count_vector(&compiler->module->functions);

    for (size_t i = 0; i < count; i++) {
        FunctionObject* function = get_vector_at(&compiler->module->functions, i);

        if (function == compiler->function) {
            ASTNode* reference = get_vector_at(&compiler->function_references, i);

            return reference;
        }
    }

    return NULL;
}

bool is_compiling_top_level(Compiler* compiler)
{
    return compiler->function == get_vector_at(&compiler->module->functions, 0);
}

Operand make_operand(int reg, bool temporary)
{
    Operand operand = {reg, temporary, 1, false, false, OwnedMembersNone};

    return operand;
}

Operand make_slice_operand(int reg, bool temporary)
{
    Operand operand = {reg, temporary, 2, true, false, OwnedMembersNone};

    return operand;
}

Operand make_typed_operand(int reg, bool temporary, Type type)
{
    type = get_type_representation(type);

    size_t slots = get_value_slot_count(type);
    bool cells = type.kind == TypeTuple || is_slice_type(type.kind);
    Operand result = {reg, temporary, slots, cells, false, OwnedMembersNone};

    return result;
}

Operand make_wide_operand(int reg, bool temporary)
{
    Operand operand = {reg, temporary, 2, false, false, OwnedMembersNone};

    return operand;
}

Operand materialize_operand(Compiler* compiler, Operand operand)
{
    if (operand.temporary) {
        return operand;
    }

    int reg = allocate_registers(compiler, operand.slots);

    emit_operand_mov(compiler, reg, operand);

    operand.reg = reg;
    operand.temporary = true;

    return operand;
}

Operand no_operand(void)
{
    return make_operand(-1, false);
}

void release_operand(Compiler* compiler, Operand operand)
{
    for (size_t i = 0; operand.temporary && i < operand.slots; i++) {
        release_register(compiler);
    }
}

void release_pointer_padding(Compiler* compiler)
{
    if (sizeof(void*) == sizeof(uint64_t)) {
        release_register(compiler);
    }
}

int release_register(Compiler* compiler)
{
    return --compiler->register_count;
}

void reserve_pointer_padding(Compiler* compiler)
{
    if (sizeof(void*) == sizeof(uint64_t)) {
        allocate_register(compiler);
    }
}

int select_binary_destination(Compiler* compiler, Operand left, Operand right, size_t slots)
{
    if (left.temporary) {
        release_operand(compiler, right);

        return left.reg;
    }

    if (right.temporary) {
        return right.reg;
    }

    return allocate_registers(compiler, slots);
}
