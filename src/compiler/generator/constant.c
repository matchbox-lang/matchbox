#include "compiler/generator/constant.h"
#include "common/errors.h"
#include "common/memory.h"
#include "common/vector.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/query.h"
#include "compiler/generator/emitter.h"
#include "compiler/generator/generator.h"
#include "compiler/generator/operand.h"
#include "compiler/generator/storage_layout.h"
#include "compiler/generator/type_layout.h"
#include "runtime/function_object.h"
#include "runtime/string_object.h"
#include "runtime/value.h"
#include "vm/vm.h"
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static _Noreturn void constant_index_overflow_error(void)
{
    fatal_error("Cannot create more than %u constants", UINT16_MAX + 1u);
}

static size_t make_constant(Compiler* compiler, Value value)
{
    size_t position = count_value_array(&compiler->module->constants);

    if (position > UINT16_MAX) {
        constant_index_overflow_error();
    }

    return push_value(&compiler->module->constants, value) - 1;
}

static size_t make_f32_constant(Compiler* compiler, float value)
{
    Value constant = F32_VALUE(value);

    return make_constant(compiler, constant);
}

static size_t make_f64_constant(Compiler* compiler, double value)
{
    uint64_t bits;
    memcpy(&bits, &value, sizeof(bits));

    return make_i64_constant(compiler, bits);
}

static Operand compile_wide_number(Compiler* compiler, uint64_t value)
{
    size_t position = make_i64_constant(compiler, value);
    int reg = emit_ldc_i64(compiler, position);

    return make_wide_operand(reg, true);
}

static bool is_narrow_integer_immediate(uint64_t value, Type type)
{
    bool signed_type = is_signed_integer_type(type.kind);

    if (!signed_type) {
        return value <= INT16_MAX;
    }

    int64_t signed_value = (int64_t)value;

    return signed_value >= INT16_MIN && signed_value <= INT16_MAX;
}

static void restore_constant_compiler(Compiler* compiler, const Compiler* previous, FunctionObject* entry)
{
    Vector references = compiler->function_references;
    StorageLayout layout = compiler->layout;

    *compiler = *previous;
    compiler->function_references = references;
    compiler->layout = layout;
    compiler->module->functions.data[0] = entry;
}

static void free_constant_evaluation(VM* vm, FunctionObject* function)
{
    free_vm(vm);
    free_memory(vm);
    free_function_object(function);
}

static Operand compile_constant_expression(Compiler* compiler, ASTNode* ast, FunctionObject* function)
{
    compiler->function = function;
    compiler->module->functions.data[0] = function;
    compiler->register_count = 0;
    compiler->frame_base_count = 0;
    compiler->block_cleanup = NULL;
    compiler->peephole_barrier = 0;

    Operand result = compile_expression(compiler, ast->prefix.expr, false);

    emit_hlt(compiler);

    return result;
}

static void store_constant_result(Compiler* compiler, ASTNode* ast, const VM* vm, Operand result)
{
    if (vm->exit_requested) {
        fatal_error("Constant evaluation exited without a value");
    }

    if (result.allocation) {
        Type type = get_node_representation(ast);
        void* allocation = AS_POINTER(vm->stack[result.reg]);
        Vector* pool = type.kind == TypeString ? &compiler->module->objects : &compiler->module->arrays;

        push_vector_item(pool, allocation);
    }

    size_t position = count_value_array(&compiler->module->constants);

    for (size_t i = 0; i < result.slots; i++) {
        make_constant(compiler, vm->stack[result.reg + i]);
    }

    ast->prefix.constant_position = position;
    ast->prefix.evaluated = true;
}

static int emit_scalar_constant(Compiler* compiler, Type type, size_t position)
{
    Value value = compiler->module->constants.data[position];
    uint64_t integer = AS_UNSIGNED(value);
    bool scalar = is_integer_type(type.kind) || type.kind == TypeBool || type.kind == TypeChar;

    if (type.kind == TypeBool) {
        integer = AS_BOOL(value);
    }

    if (scalar && is_narrow_integer_immediate(integer, type)) {
        return emit_ldi(compiler, (int16_t)integer);
    }

    return emit_ldc(compiler, position);
}

static Operand compile_tuple_constant(Compiler* compiler, size_t position, Type type)
{
    size_t slots = get_value_slot_count(type);
    int reg = compiler->register_count;

    for (size_t i = 0; i < slots; i++) {
        emit_ldc(compiler, position + i);
    }

    return make_typed_operand(reg, true, type);
}

Operand compile_boolean(Compiler* compiler, ASTNode* ast)
{
    return make_operand(emit_ldi(compiler, ast->boolean_literal.value), true);
}

Operand compile_character(Compiler* compiler, ASTNode* ast)
{
    uint32_t value = ast->character_literal.value;
    int reg;

    if (value <= INT16_MAX) {
        reg = emit_ldi(compiler, (int16_t)value);
    } else {
        Value constant = U32_VALUE(value);
        size_t position = make_constant(compiler, constant);

        reg = emit_ldc(compiler, position);
    }

    return make_operand(reg, true);
}

Operand compile_constant(Compiler* compiler, ASTNode* ast)
{
    if (!ast->prefix.evaluated) {
        evaluate_constant_expression(compiler, ast);
    }

    size_t position = ast->prefix.constant_position;
    size_t slots = get_node_slot_count(ast);
    Type type = get_node_representation(ast);

    if (is_inline_aggregate(type.kind)) {
        return compile_tuple_constant(compiler, position, type);
    }

    if (slots == 2) {
        int reg = emit_ldc_i64(compiler, position);

        return make_wide_operand(reg, true);
    }

    int reg = emit_scalar_constant(compiler, type, position);

    return make_operand(reg, true);
}

Operand compile_float(Compiler* compiler, ASTNode* ast)
{
    double value = ast->float_literal.value;
    Type type = get_node_data_type(ast);

    return compile_float_value(compiler, value, type);
}

Operand compile_float_value(Compiler* compiler, double value, Type type)
{
    type = get_type_representation(type);

    if (type.kind == TypeF64) {
        size_t position = make_f64_constant(compiler, value);
        int reg = emit_ldc_i64(compiler, position);

        return make_wide_operand(reg, true);
    }

    size_t position = make_f32_constant(compiler, (float)value);
    int reg = emit_ldc(compiler, position);

    return make_operand(reg, true);
}

Operand compile_integer_value(Compiler* compiler, uint64_t value, Type type)
{
    type = get_type_representation(type);

    if (type.kind == TypeF64) {
        size_t position = make_f64_constant(compiler, (double)value);

        return make_wide_operand(emit_ldc_i64(compiler, position), true);
    }

    if (type.kind == TypeF32) {
        size_t position = make_f32_constant(compiler, (float)value);

        return make_operand(emit_ldc(compiler, position), true);
    }

    if (get_type_slot_count(type.kind) == 2) {
        return compile_wide_number(compiler, value);
    }

    bool immediate = is_narrow_integer_immediate(value, type);

    if (!immediate) {
        Value constant = is_signed_integer_type(type.kind)
            ? SIGNED_VALUE((int64_t)value)
            : UNSIGNED_VALUE(value);
        size_t position = make_constant(compiler, constant);

        return make_operand(emit_ldc(compiler, position), true);
    }

    return make_operand(emit_ldi(compiler, (int16_t)value), true);
}

Operand compile_string(Compiler* compiler, ASTNode* ast)
{
    StringObject* literal = ast->string_literal.value;
    size_t position = add_string_constant(compiler->module, literal->chars, literal->length);
    int reg = emit_ldc(compiler, position);

    return make_operand(reg, true);
}

Operand compile_usize_literal(Compiler* compiler, size_t value)
{
    Type type = {.kind = TypeUsize};

    return compile_integer_value(compiler, value, type);
}

void evaluate_constant_expression(Compiler* compiler, ASTNode* ast)
{
    Compiler previous = *compiler;
    FunctionObject* entry = compiler->module->functions.data[0];
    FunctionObject* function = create_function_object();
    VM* vm = allocate_zeroed_memory(1, sizeof(VM));
    ErrorContext context;

    begin_error_context(&context, NULL);

    if (setjmp(context.jump) != 0) {
        end_error_context(&context);
        restore_constant_compiler(compiler, &previous, entry);
        free_constant_evaluation(vm, function);
        raise_error();
    }

    Operand result = compile_constant_expression(compiler, ast, function);

    init_vm(vm, compiler->module);
    interpret(vm);
    store_constant_result(compiler, ast, vm, result);
    end_error_context(&context);
    restore_constant_compiler(compiler, &previous, entry);
    free_constant_evaluation(vm, function);
}

bool is_zero_initializer(const Compiler* compiler, const ASTNode* ast)
{
    switch (ast->type) {
        case ASTNone:
            return true;
        case ASTInteger:
            return !ast->integer_literal.value;
        case ASTBoolean:
            return !ast->boolean_literal.value;
        case ASTCharacter:
            return !ast->character_literal.value;
        case ASTFloat:
            return ast->float_literal.value == 0 && !signbit(ast->float_literal.value);
        case ASTPrefix:
            break;
        default:
            return false;
    }

    if (!ast->prefix.evaluated) {
        return false;
    }

    const Value* values = compiler->module->constants.data + ast->prefix.constant_position;
    size_t slots = get_node_slot_count(ast);
    size_t i = 0;

    while (i < slots && !AS_UNSIGNED(values[i])) {
        i++;
    }

    return i == slots;
}

size_t make_i64_constant(Compiler* compiler, uint64_t value)
{
    size_t position = count_value_array(&compiler->module->constants);

    if (position > (size_t)UINT16_MAX - 1) {
        constant_index_overflow_error();
    }

#if UINTPTR_MAX == UINT32_MAX
    push_value(&compiler->module->constants, U32_VALUE(value));
    push_value(&compiler->module->constants, U32_VALUE(value >> 32));
#else
    push_value(&compiler->module->constants, UNSIGNED_VALUE(value));
    push_value(&compiler->module->constants, UNSIGNED_VALUE(0));
#endif

    return position;
}
