#include "compiler/generator/function.h"
#include "builtin/builtin.h"
#include "common/array_type.h"
#include "common/errors.h"
#include "common/memory.h"
#include "common/vector.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/function_effects.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/generator/aggregate.h"
#include "compiler/generator/argument_format.h"
#include "compiler/generator/array.h"
#include "compiler/generator/constant.h"
#include "compiler/generator/conversion.h"
#include "compiler/generator/emitter.h"
#include "compiler/generator/generator.h"
#include "compiler/generator/memory.h"
#include "compiler/generator/opcode.h"
#include "compiler/generator/operand.h"
#include "compiler/generator/scope_cleanup.h"
#include "compiler/generator/slice.h"
#include "compiler/generator/storage_layout.h"
#include "compiler/generator/tuple.h"
#include "compiler/generator/type_layout.h"
#include "compiler/generator/value_ownership.h"
#include "compiler/optimizer/bytecode_optimizer.h"
#include "compiler/scope.h"
#include "runtime/function_object.h"
#include "runtime/string_object.h"
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

static _Noreturn void function_index_overflow_error(void)
{
    fatal_error("Cannot create more than %u functions", UINT16_MAX + 1u);
}

static _Noreturn void function_not_found_error(ASTNode* ast)
{
    fatal_error("Could not find function %s", ast->function_definition.id->chars);
}

static int get_call_area_count(const FunctionObject* function)
{
    return function->param_count;
}

static void relocate_call_area(Compiler* compiler, CallArea* call, size_t argument_slots)
{
    int first_argument = call->frame_register;
    CallArea relocated = open_call_area(compiler);

    for (size_t i = 0; i < argument_slots; i++) {
        int destination = allocate_register(compiler);

        emit_mov(compiler, destination, first_argument + i);
    }

    call->frame_register = relocated.frame_register;
}

static uint16_t make_function_position(size_t position)
{
    if (position > UINT16_MAX) {
        function_index_overflow_error();
    }

    return (uint16_t)position;
}

static FunctionObject* create_builtin_function_object(const Builtin* builtin)
{
    FunctionObject* function = create_function_object();
    function->type = FuncBuiltin;
    function->entry = builtin->entry;
    function->param_count = 0;
    function->return_count = get_type_slot_count(builtin->return_type_id);

    for (int i = 0; i < builtin->param_count; i++) {
        function->param_count += get_type_slot_count(builtin->params[i]);
    }

    if (builtin->return_type_id == TypeTuple) {
        function->param_count++;
        function->return_count = 0;
    }

    if (builtin->return_type_id == TypeVoid) {
        function->return_count = 0;
    }

    function->max_stack_count = 2 + get_call_area_count(function);

    return function;
}

static bool matches_builtin_function(const FunctionObject* function, const Builtin* builtin)
{
    return function->type == FuncBuiltin && function->entry == builtin->entry;
}

static bool matches_builtin_arguments(const FunctionObject* function, const Builtin* builtin,
    const Type* types, size_t count)
{
    if (function->type != FuncBuiltin || function->entry != builtin->entry
        || function->argument_count != count) {
        return false;
    }

    bool matches = true;

    for (size_t i = 0; i < count && matches; i++) {
        Type type = types[i];
        type = get_type_representation(type);
        matches = matches_argument_format(&function->argument_formats[i], type);
    }

    return matches;
}

static void set_builtin_argument_format(Compiler* compiler, FunctionObject* function, Type type, size_t index)
{
    if (!function->argument_formats) {
        return;
    }

    ArgumentFormat format = compile_argument_format(compiler->module, type);
    format.slot = function->param_count;
    function->argument_formats[index] = format;
}

static FunctionObject* create_variadic_builtin_function(Compiler* compiler, const Builtin* builtin,
    const Type* types, size_t count)
{
    FunctionObject* function = create_builtin_function_object(builtin);

    if (count > SIZE_MAX / sizeof(ArgumentFormat)) {
        out_of_memory_error();
    }

    if (count > 0) {
        function->argument_formats = allocate_memory(count * sizeof(ArgumentFormat));
    }

    function->argument_count = count;

    for (size_t i = 0; i < count; i++) {
        Type type = get_type_representation(types[i]);

        set_builtin_argument_format(compiler, function, type, i);

        function->param_count += get_value_slot_count(type);
    }

    function->max_stack_count = 2 + get_call_area_count(function);

    return function;
}

static size_t find_typed_builtin_call_position(const Compiler* compiler, const Builtin* builtin,
    const Type* types, size_t argument_count)
{
    if (builtin->param_count >= 0) {
        return find_builtin_function_position(compiler, builtin);
    }

    const Vector* functions = &compiler->module->functions;
    size_t position = 0;

    while (position < functions->count
        && !matches_builtin_arguments(functions->data[position], builtin, types, argument_count)) {
        position++;
    }

    if (position == functions->count) {
        return SIZE_MAX;
    }

    return position;
}

static uint16_t add_typed_builtin_call(Compiler* compiler, const Builtin* builtin,
    const Type* types, size_t argument_count)
{
    if (builtin->param_count >= 0) {
        return add_builtin_function(compiler, builtin);
    }

    size_t count = compiler->module->functions.count;
    uint16_t position = make_function_position(count);
    FunctionObject* function = create_variadic_builtin_function(compiler, builtin, types, argument_count);

    push_vector_item(&compiler->module->functions, function);
    push_vector_item(&compiler->function_references, NULL);

    return position;
}

static bool requires_reserved_argument(Vector* args, Vector* params, size_t position)
{
    if (!params) {
        return false;
    }

    ASTNode* argument = get_vector_at(args, position);
    ASTNode* parameter = get_vector_at(params, position);

    if (get_reference_type(parameter) == RefNone || get_reference_type(argument) != RefNone) {
        return false;
    }

    return argument->type != ASTIdentifier;
}

static bool requires_reserved_arguments(Vector* args, Vector* params)
{
    size_t count = count_vector(args);

    for (size_t i = 0; i < count; i++) {
        if (requires_reserved_argument(args, params, i)) {
            return true;
        }
    }

    return false;
}

static void reserve_argument_registers(Compiler* compiler, size_t count, bool reserved)
{
    for (size_t i = 0; reserved && i < count; i++) {
        allocate_register(compiler);
    }
}

static ASTNode* get_argument_expression(Vector* args, ASTNode* parameter, size_t position)
{
    if (position < args->count) {
        return args->data[position];
    }

    return parameter->parameter.default_value;
}

static bool owns_tuple_arrays(Type type, ReferenceType reference)
{
    return reference == RefNone && is_inline_aggregate(type.kind) && is_owned_type(type);
}

static Operand compile_transferred_value(Compiler* compiler, ASTNode* expression, Type type)
{
    int start = compiler->register_count;
    Operand value = compile_owned_expression(compiler, expression, type);
    bool needs_copy = value.owned_members == OwnedMembersNone && owns_tuple_arrays(type, RefNone);

    if (!needs_copy) {
        return value;
    }

    const Builtin* builtin = resolve_builtin("copy", &type, 1);
    Operand copy = emit_aggregate_copy(compiler, builtin, type, value);

    emit_operand_mov(compiler, start, copy);

    copy.reg = start;
    compiler->register_count = start + copy.slots;

    return copy;
}

static Operand compile_argument_expression(Compiler* compiler, Vector* args, Vector* params, size_t position)
{
    ASTNode* parameter = NULL;

    if (params) {
        parameter = get_vector_at(params, position);
    }

    bool reference = parameter && get_reference_type(parameter) != RefNone;

    ASTNode* argument = get_argument_expression(args, parameter, position);
    Type destination = parameter ? get_node_representation(parameter) : get_node_representation(argument);

    if (parameter && !reference) {
        return compile_transferred_value(compiler, argument, destination);
    }

    return compile_converted_expression(compiler, argument, destination, reference);
}

static void store_argument(Compiler* compiler, Operand argument,int destination, bool reserved)
{
    if (!reserved && argument.temporary) {
        return;
    }

    if (!reserved) {
        allocate_registers(compiler, argument.slots);
    }

    emit_operand_mov(compiler, destination, argument);
}

static void compile_argument(Compiler* compiler, Vector* args, Vector* params, size_t position,
    int first_register, size_t destination_offset, bool reserved)
{
    int destination = compiler->register_count;

    if (reserved) {
        destination = first_register + destination_offset;
    }

    Operand argument = compile_argument_expression(compiler, args, params, position);

    store_argument(compiler, argument, destination, reserved);
}

static void compile_variadic_element(Compiler* compiler, ASTNode* argument, Type type, Operand buffer, size_t offset)
{
    Operand value = compile_converted_expression(compiler, argument, type, false);

    store_memory_value(compiler, buffer, value, offset, type);
    release_operand(compiler, value);
}

static void compile_argument_list(Compiler* compiler, Vector* args, Vector* params, size_t count,
    int first_register, bool reserved)
{
    Vector* layout = params ? params : args;

    for (size_t i = 0, offset = 0; i < count; i++) {
        compile_argument(compiler, args, params, i, first_register, offset, reserved);
        offset += get_node_slot_count(layout->data[i]);
    }
}

static size_t get_variadic_argument_count(Vector* args, size_t fixed_count)
{
    if (args->count <= fixed_count) {
        return 0;
    }

    return args->count - fixed_count;
}

static Operand reserve_variadic_buffer(Compiler* compiler, Type type, size_t count, int slice_register)
{
    size_t stride = get_type_storage_size(type);

    if (count && stride > ((size_t)UINT16_MAX + 1) * sizeof(Value) / count) {
        check_register_count(compiler, (int)UINT16_MAX + 2);
    }

    size_t slots = (count * stride + sizeof(Value) - 1) / sizeof(Value);
    int storage = allocate_registers(compiler, slots);
    Operand buffer = make_operand(slice_register, false);

    emit_instruction(compiler, OpRefl, slice_register, storage, 0);

    Operand length = compile_usize_literal(compiler, count);

    emit_mov(compiler, slice_register + 1, length.reg);
    release_operand(compiler, length);

    return buffer;
}

static void compile_variadic_elements(Compiler* compiler, Vector* args, size_t fixed_count, Type type, Operand buffer)
{
    size_t count = get_variadic_argument_count(args, fixed_count);
    size_t stride = get_type_storage_size(type);

    for (size_t i = 0; i < count; i++) {
        compile_variadic_element(compiler, args->data[fixed_count + i], type, buffer, i * stride);
    }
}

static void compile_variadic_arguments(Compiler* compiler, Vector* args, Vector* params)
{
    size_t fixed_count = params->count - 1;
    ASTNode* parameter = params->data[fixed_count];
    Type type = parameter->parameter.type_id.array->element_type;
    type = get_type_representation(type);
    size_t count = get_variadic_argument_count(args, fixed_count);
    size_t offset = count_node_slots(params);
    offset -= get_node_slot_count(parameter);
    int first_register = compiler->register_count;
    int slice_register = first_register + offset;

    allocate_registers(compiler, offset + 2);

    Operand buffer = reserve_variadic_buffer(compiler, type, count, slice_register);

    compile_argument_list(compiler, args, params, fixed_count, first_register, true);
    compile_variadic_elements(compiler, args, fixed_count, type, buffer);
}

static bool compile_fixed_arguments(Compiler* compiler, Vector* args, Vector* params)
{
    Vector* layout = params ? params : args;
    size_t slot_count = count_node_slots(layout);
    bool reserved = requires_reserved_arguments(args, params);
    int first_register = compiler->register_count;

    reserve_argument_registers(compiler, slot_count, reserved);
    compile_argument_list(compiler, args, params, layout->count, first_register, reserved);

    return reserved;
}

static bool compile_arguments(Compiler* compiler, Vector* args, Vector* params)
{
    if (has_variadic_parameter(params)) {
        compile_variadic_arguments(compiler, args, params);

        return true;
    }

    return compile_fixed_arguments(compiler, args, params);
}

static void initialize_function_return_layout(FunctionObject* function, ASTNode* ast)
{
    Type return_type = get_node_representation(ast);
    function->return_count = get_value_slot_count(return_type);

    if (return_type.kind == TypeVoid) {
        function->return_count = 0;
    }

    TypeKind return_kind = return_type.kind;
    bool by_value = ast->function_definition.return_reference_type == RefNone;
    bool aggregate_result = by_value && is_inline_aggregate(return_kind);

    if (is_slice_type(return_kind) || aggregate_result) {
        function->param_count++;
        function->return_count = 0;
    }

    bool reference_result = ast->function_definition.return_reference_type != RefNone && !is_slice_type(return_kind);

    if (reference_result) {
        function->return_count = 1;
    }
}

static void record_parameter_allocations(Compiler* compiler, const Vector* parameters)
{
    for (size_t i = 0; i < parameters->count; i++) {
        ASTNode* parameter = parameters->data[i];
        Type type = get_node_representation(parameter);
        ReferenceType reference = get_reference_type(parameter);
        bool owns_storage = reference == RefNone && is_allocation_value(type);
        owns_storage = owns_storage || owns_tuple_arrays(type, reference);

        record_binding_allocation(compiler, parameter, owns_storage);
    }
}

static FunctionObject* create_defined_function_object(Compiler* compiler, ASTNode* ast)
{
    FunctionObject* function = create_function_object();
    Vector* parameters = &ast->function_definition.params;
    function->param_count = assign_parameter_positions(&compiler->layout, parameters);

    record_parameter_allocations(compiler, parameters);
    initialize_function_return_layout(function, ast);

    int base = get_call_area_count(function);

    if (base > (int)UINT16_MAX + 1) {
        function_register_index_overflow_error(ast->function_definition.id->chars);
    }

    function->max_stack_count = base + 2;

    return function;
}

static Type* create_builtin_argument_types(const Vector* args)
{
    Type* types = allocate_memory(args->count * sizeof(Type));

    for (size_t i = 0; i < args->count; i++) {
        types[i] = get_node_representation(args->data[i]);
    }

    return types;
}

static bool returns_slice(Compiler* compiler, uint16_t position)
{
    ASTNode* definition = compiler->function_references.data[position];
    if (!definition) {
        return false;
    }

    Type type = definition->function_definition.return_type_id;
    type = get_type_representation(type);
    bool by_value = definition->function_definition.return_reference_type == RefNone;
    bool aggregate_result = by_value && is_inline_aggregate(type.kind);

    return is_slice_type(type.kind) || aggregate_result;
}

static Operand reserve_call_result(Compiler* compiler, Type type)
{
    int reg = compiler->register_count;
    Operand result = make_typed_operand(reg, true, type);
    allocate_registers(compiler, result.slots);

    return result;
}

static Operand finish_indirect_call(Compiler* compiler, FunctionObject* function, uint16_t position,
    CallArea call, Operand result, bool discard)
{
    int output = allocate_register(compiler);

    emit_instruction(compiler, OpRefl, output, result.reg, 0);
    close_call_area(compiler, function, position, call, true);

    if (discard) {
        compiler->register_count = result.reg;

        return no_operand();
    }

    return result;
}

static Operand compile_slice_call(Compiler* compiler, FunctionObject* function, uint16_t position,
    Vector* args, Vector* params, bool discard)
{
    ASTNode* definition = compiler->function_references.data[position];
    Type type = definition->function_definition.return_type_id;
    type = get_type_representation(type);
    Operand result = reserve_call_result(compiler, type);
    CallArea call = open_call_area(compiler);
    bool reserved = compile_arguments(compiler, args, params);

    if (reserved) {
        relocate_call_area(compiler, &call, function->param_count - 1);
    }

    return finish_indirect_call(compiler, function, position, call, result, discard);
}

static bool builtin_returns_allocation(const Builtin* builtin)
{
    Type type = {.kind = builtin->return_type_id};

    return is_allocation_value(type);
}

static Operand finish_builtin_result(Compiler* compiler, const Builtin* builtin, Operand result, bool discard)
{
    result.allocation = builtin_returns_allocation(builtin);

    if (!discard || !result.allocation) {
        return result;
    }

    emit_free(compiler, result.reg);
    release_operand(compiler, result);

    return no_operand();
}

static Type get_native_parameter(const Builtin* builtin, ASTNode* argument, size_t index)
{
    if (builtin->param_count == BUILTIN_VARIADIC) {
        return get_node_representation(argument);
    }

    return (Type){.kind = builtin->params[index]};
}

static void compile_native_arguments(Compiler* compiler, ASTNode* ast, Vector* releases)
{
    const Builtin* builtin = ast->builtin_call.builtin;
    const Vector* args = &ast->builtin_call.args;

    for (size_t i = 0; i < args->count; i++) {
        ASTNode* expression = args->data[i];
        Type type = get_native_parameter(builtin, expression, i);
        int destination = compiler->register_count;
        Operand argument = compile_converted_expression(compiler, expression, type, false);

        store_argument(compiler, argument, destination, false);

        if (!argument.allocation) {
            continue;
        }

        void* reg = (void*)(uintptr_t)destination;

        push_vector_item(releases, reg);
    }
}

static void emit_native_argument_releases(Compiler* compiler, const Vector* releases)
{
    for (size_t i = releases->count; i > 0; i--) {
        int reg = (int)(uintptr_t)releases->data[i - 1];

        emit_free(compiler, reg);
    }
}

static Operand compile_native_tuple_call(Compiler* compiler, ASTNode* ast, FunctionObject* function,
    uint16_t position, bool discard)
{
    Type type = get_node_representation(ast);
    Operand output = reserve_call_result(compiler, type);
    CallArea call = open_call_area(compiler);
    Vector releases = {0};

    compile_native_arguments(compiler, ast, &releases);
    Operand result = finish_indirect_call(compiler, function, position, call, output, discard);

    emit_native_argument_releases(compiler, &releases);
    free_vector(&releases);

    return result;
}

static Operand compile_native_call(Compiler* compiler, ASTNode* ast, FunctionObject* function,
    uint16_t position, bool discard)
{
    const Builtin* builtin = ast->builtin_call.builtin;
    Vector* args = &ast->builtin_call.args;

    if (builtin->return_type_id == TypeTuple) {
        return compile_native_tuple_call(compiler, ast, function, position, discard);
    }

    if (!function->return_count && args->count == 1) {
        ASTNode* expression = args->data[0];
        Type type = get_native_parameter(builtin, expression, 0);
        Operand argument = compile_converted_expression(compiler, expression, type, false);

        emit_call_instruction(compiler, argument.reg, position);
        discard_value(compiler, argument);

        return no_operand();
    }

    CallArea call = open_call_area(compiler);
    Vector releases = {0};

    compile_native_arguments(compiler, ast, &releases);

    bool drop_result = discard && !builtin_returns_allocation(builtin);
    Operand result = close_call_area(compiler, function, position, call, drop_result);

    emit_native_argument_releases(compiler, &releases);
    free_vector(&releases);

    return finish_builtin_result(compiler, builtin, result, discard);
}

static void compile_exit_status(Compiler* compiler, ASTNode* argument)
{
    Type type = {.kind = TypeI32};
    Operand status = compile_converted_expression(compiler, argument, type, false);

    emit_scope_cleanup(compiler, NULL);
    emit_instruction(compiler, OpExit, status.reg, 0, 0);
    release_operand(compiler, status);
}

static void compile_exit(Compiler* compiler, const Vector* args)
{
    if (args->count) {
        compile_exit_status(compiler, args->data[0]);

        return;
    }

    int status_register = emit_ldi(compiler, EXIT_SUCCESS);

    emit_scope_cleanup(compiler, NULL);
    emit_instruction(compiler, OpExit, status_register, 0, 0);
    release_register(compiler);
}

static Operand compile_length(Compiler* compiler, ASTNode* ast, bool discard)
{
    ASTNode* argument = ast->builtin_call.args.data[0];
    Type type = get_node_representation(argument);

    if (is_slice_type(type.kind) || type.kind == TypeString) {
        return compile_slice_length(compiler, ast, discard);
    }

    if (type.kind == TypeTuple) {
        return compile_tuple_length(compiler, ast, discard);
    }

    return compile_array_length(compiler, ast, discard);
}

static Operand compile_copy(Compiler* compiler, ASTNode* ast, bool discard)
{
    ASTNode* argument = ast->builtin_call.args.data[0];
    Type type = get_node_representation(argument);

    if (is_inline_aggregate(type.kind)) {
        return compile_aggregate_copy(compiler, ast, discard);
    }

    return compile_array_copy(compiler, ast, discard);
}

uint16_t add_builtin_call(Compiler* compiler, const Builtin* builtin, const Vector* args)
{
    if (builtin->param_count >= 0) {
        return add_builtin_function(compiler, builtin);
    }

    Type* types = create_builtin_argument_types(args);
    uint16_t position = add_typed_builtin_call(compiler, builtin, types, args->count);

    free_memory(types);

    return position;
}

uint16_t add_builtin_function(Compiler* compiler, const Builtin* builtin)
{
    size_t function_count = count_vector(&compiler->module->functions);
    uint16_t position = make_function_position(function_count);
    FunctionObject* function = create_builtin_function_object(builtin);

    push_vector_item(&compiler->module->functions, function);
    push_vector_item(&compiler->function_references, NULL);

    return position;
}

Operand close_call_area(
    Compiler* compiler, FunctionObject* function, uint16_t function_position, CallArea call, bool discard)
{
    int end = call.frame_register + get_call_area_count(function);

    while (compiler->register_count < end) {
        emit_ldi(compiler, 0);
    }

    emit_call_instruction(compiler, call.frame_register, function_position);

    if (!discard && function->return_count) {
        Operand result = {call.frame_register - 2, true, function->return_count, false, false, OwnedMembersNone};

        emit_operand_mov(compiler, call.result_register, result);
        result.reg = call.result_register;
        compiler->register_count = call.result_register + function->return_count;

        return result;
    }

    compiler->register_count = call.result_register;

    return no_operand();
}

Operand compile_builtin_call(Compiler* compiler, ASTNode* ast, bool discard)
{
    const Builtin* builtin = ast->builtin_call.builtin;

    if (is_builtin_name(builtin, "bitcast")) {
        return compile_bitcast(compiler, ast, discard);
    }

    if (is_builtin_name(builtin, "exit")) {
        compile_exit(compiler, &ast->builtin_call.args);

        return no_operand();
    }

    if (is_builtin_name(builtin, "len")) {
        return compile_length(compiler, ast, discard);
    }

    if (is_builtin_aggregate_copy(builtin)) {
        return compile_copy(compiler, ast, discard);
    }

    size_t position = find_builtin_call_position(compiler, builtin, &ast->builtin_call.args);

    if (position == SIZE_MAX) {
        position = add_builtin_call(compiler, builtin, &ast->builtin_call.args);
    }

    FunctionObject* function = get_vector_at(&compiler->module->functions, position);

    return compile_native_call(compiler, ast, function, position, discard);
}

Operand compile_call(Compiler* compiler, FunctionObject* function, uint16_t function_position,
    Vector* args, Vector* params, bool discard)
{
    if (returns_slice(compiler, function_position)) {
        return compile_slice_call(compiler, function, function_position, args, params, discard);
    }

    size_t argument_count = count_vector(args);

    if (function->type == FuncBuiltin && !function->return_count && argument_count == 1) {
        int previous_register_count = compiler->register_count;
        Operand argument = compile_argument_expression(compiler, args, params, 0);

        emit_call_instruction(compiler, argument.reg, function_position);
        release_operand(compiler, argument);
        compiler->register_count = previous_register_count;

        return no_operand();
    }

    CallArea call = open_call_area(compiler);
    bool reserved = compile_arguments(compiler, args, params);

    if (reserved) {
        relocate_call_area(compiler, &call, function->param_count);
    }

    return close_call_area(compiler, function, function_position, call, discard);
}

void compile_call_with_argument(Compiler* compiler, FunctionObject* function,
    uint16_t function_position, Operand argument, bool discard)
{
    if (function->type == FuncBuiltin && !function->return_count) {
        emit_call_instruction(compiler, argument.reg, function_position);
        release_operand(compiler, argument);

        return;
    }

    CallArea call = open_call_area(compiler);
    int call_argument_register = compiler->register_count;

    allocate_registers(compiler, argument.slots);
    emit_operand_mov(compiler, call_argument_register, argument);
    close_call_area(compiler, function, function_position, call, discard);
    release_operand(compiler, argument);
}

Operand compile_function_call(Compiler* compiler, ASTNode* ast, bool discard)
{
    ASTNode* definition = ast->function_call.symbol;
    uint16_t position = get_function_position(compiler, definition);
    FunctionObject* function = get_vector_at(&compiler->module->functions, position);
    Vector* params = &definition->function_definition.params;
    OwnedMembers members = get_function_result_owned_members(&compiler->layout, definition);
    Type type = get_node_representation(ast);
    ReferenceType reference = get_reference_type(ast);
    bool pooled = type.kind == TypeString && function_returns_pooled_string(definition);
    bool allocation = reference == RefNone && is_allocation_value(type) && !pooled;

    if (members == OwnedMembersNone && owns_tuple_arrays(type, reference)) {
        members = OwnedMembersArrays;
    }

    bool drop_result = discard && !allocation && members == OwnedMembersNone;
    Operand result = compile_call(compiler, function, position, &ast->function_call.args, params, drop_result);
    result.allocation = allocation;
    result.owned_members = members;

    if (discard && !drop_result) {
        discard_typed_value(compiler, result, type);

        return no_operand();
    }

    if (discard || get_reference_type(ast) == RefNone || is_slice_type(type.kind)) {
        return result;
    }

    return dereference_operand(compiler, result, type);
}

static void compile_function_body(Compiler* compiler, ASTNode* ast)
{
    ASTNode* body = ast->function_definition.body;
    Vector* statements = &body->compound.statements;
    Vector* parameters = &ast->function_definition.params;

    compile_block_with_bindings(compiler, parameters, statements);

    ASTNode* last = statements->count ? statements->data[statements->count - 1] : NULL;

    if (last && last->type == ASTReturn) {
        return;
    }

    compiler->register_count = compiler->frame_base_count;

    emit_ret(compiler);
}

static OwnedMembers initial_function_result_owned_members(const ASTNode* function)
{
    Type type = get_type_representation(function->function_definition.return_type_id);

    if (!is_array_type(type.kind) || function->function_definition.return_reference_type != RefNone) {
        return OwnedMembersNone;
    }

    Type leaf = get_array_leaf_type(type);
    Type representation = get_type_representation(leaf);

    return representation.kind == TypeString ? OwnedMembersConcatenated : OwnedMembersNone;
}

void compile_function_definition(Compiler* compiler, ASTNode* ast)
{
    if (is_generic_function(ast)) {
        return;
    }

    if (!compiler->repl_mode && !ast->function_definition.call_count) {
        return;
    }

    int previous_frame_base_count = compiler->frame_base_count;
    int previous_register_count = compiler->register_count;
    size_t previous_peephole_barrier = compiler->peephole_barrier;
    FunctionObject* previous_function = compiler->function;
    LoopJumps* previous_loop_jumps = compiler->loop_jumps;
    const BlockCleanup* previous_block_cleanup = compiler->block_cleanup;
    OwnedMembers previous_result_owned_members = compiler->result_owned_members;
    FunctionObject* function = create_defined_function_object(compiler, ast);

    set_function_result_owned_members(&compiler->layout, ast, OwnedMembersNone);

    compiler->result_owned_members = initial_function_result_owned_members(ast);

    compiler->frame_base_count = get_call_area_count(function);
    compiler->register_count = compiler->frame_base_count;
    compiler->function = function;
    compiler->loop_jumps = NULL;
    compiler->block_cleanup = NULL;
    compiler->peephole_barrier = 0;

    push_vector_item(&compiler->module->functions, function);
    push_vector_item(&compiler->function_references, ast);
    compile_function_body(compiler, ast);

    set_function_result_owned_members(&compiler->layout, ast, compiler->result_owned_members);

    compiler->result_owned_members = previous_result_owned_members;

    optimize_bytecode(compiler->module, &function->code, 0);

    compiler->function = previous_function;
    compiler->loop_jumps = previous_loop_jumps;
    compiler->block_cleanup = previous_block_cleanup;
    compiler->frame_base_count = previous_frame_base_count;
    compiler->register_count = previous_register_count;
    compiler->peephole_barrier = previous_peephole_barrier;
}

static void emit_return_value(Compiler* compiler, Type return_type, Operand value, bool reference)
{
    if (is_inline_aggregate(return_type.kind) && !reference) {
        int output = compiler->function->param_count - 1;
        Operand buffer = make_operand(output, false);

        store_memory_slots(compiler, buffer, value, 0);
        emit_ret(compiler);

        return;
    }

    if (is_slice_type(return_type.kind)) {
        int output = compiler->function->param_count - 1;
        Opcode store = get_value_width_opcode(OpStmi64, OpStmi32);

        emit_instruction(compiler, OpStr, value.reg, output, 0);
        emit_instruction(compiler, store, value.reg + 1, output, sizeof(Value));
        emit_ret(compiler);

        return;
    }

    emit_retv(compiler, value);
}

void compile_return_statement(Compiler* compiler, ASTNode* ast)
{
    if (is_none(ast->return_statement.expr)) {
        emit_scope_cleanup(compiler, NULL);

        compiler->register_count = compiler->frame_base_count;

        emit_ret(compiler);

        return;
    }

    bool reference = get_reference_type(ast->return_statement.expr) != RefNone;
    ASTNode* function = get_current_function_definition(compiler);
    Type return_type = function->function_definition.return_type_id;
    return_type = get_type_representation(return_type);
    ASTNode* expression = ast->return_statement.expr;
    Operand value;

    bool pooled = return_type.kind == TypeString && function_returns_pooled_string(function);

    if (reference || pooled) {
        value = compile_converted_expression(compiler, expression, return_type, reference);
    } else {
        value = compile_transferred_value(compiler, expression, return_type);
    }

    if (value.owned_members != compiler->result_owned_members) {
        compiler->result_owned_members = OwnedMembersNone;
    }

    emit_scope_cleanup(compiler, NULL);
    emit_return_value(compiler, return_type, value, reference);
    release_operand(compiler, value);
    compiler->register_count = compiler->frame_base_count;
}

Operand emit_binary_builtin(Compiler* compiler, TokenType operator_type,
    Type left_type, Type right_type, Operand left, Operand right)
{
    const char* name = operator_type == TokenPower ? "pow" : "string";
    Type types[] = {left_type, right_type};
    Operand arguments[] = {left, right};
    const Builtin* builtin = resolve_builtin(name, types, 2);

    return emit_builtin_operands(compiler, builtin, types, arguments, 2, false);
}

Operand emit_builtin_operands(Compiler* compiler, const Builtin* builtin,
    const Type* types, const Operand* arguments, size_t count, bool discard)
{
    size_t position = find_typed_builtin_call_position(compiler, builtin, types, count);

    if (position == SIZE_MAX) {
        position = add_typed_builtin_call(compiler, builtin, types, count);
    }

    FunctionObject* function = get_vector_at(&compiler->module->functions, position);
    CallArea call = open_call_area(compiler);

    for (size_t i = 0; i < count; i++) {
        Operand argument = arguments[i];
        int reg = allocate_registers(compiler, argument.slots);

        emit_operand_mov(compiler, reg, argument);
    }

    bool drop_result = discard && !builtin_returns_allocation(builtin);
    Operand result = close_call_area(compiler, function, position, call, drop_result);
    result = finish_builtin_result(compiler, builtin, result, discard);

    release_operand(compiler, result);

    for (size_t i = count; i > 0; i--) {
        Operand argument = arguments[i - 1];

        if (argument.temporary) {
            discard_value(compiler, argument);
        }
    }

    if (!result.temporary) {
        return result;
    }

    int destination = allocate_registers(compiler, result.slots);

    emit_operand_mov(compiler, destination, result);

    result.reg = destination;

    return result;
}

size_t find_builtin_call_position(const Compiler* compiler, const Builtin* builtin, const Vector* args)
{
    if (builtin->param_count >= 0) {
        return find_builtin_function_position(compiler, builtin);
    }

    Type* types = create_builtin_argument_types(args);
    size_t position = find_typed_builtin_call_position(compiler, builtin, types, args->count);

    free_memory(types);

    return position;
}

size_t find_builtin_function_position(const Compiler* compiler, const Builtin* builtin)
{
    const Vector* functions = &compiler->module->functions;
    size_t position = 0;

    while (position < functions->count && !matches_builtin_function(functions->data[position], builtin)) {
        position++;
    }

    if (position == functions->count) {
        return SIZE_MAX;
    }

    return position;
}

uint16_t get_function_position(Compiler* compiler, ASTNode* ast)
{
    size_t function_count = count_vector(&compiler->function_references);

    for (size_t i = 0; i < function_count; i++) {
        if (ast == compiler->function_references.data[i]) {
            return make_function_position(i);
        }
    }

    if (is_function_specialization(ast)) {
        compile_function_definition(compiler, ast);

        return get_function_position(compiler, ast);
    }

    function_not_found_error(ast);

    return 0;
}

CallArea open_call_area(Compiler* compiler)
{
    CallArea call = { .result_register = compiler->register_count };

    allocate_register(compiler);
    allocate_register(compiler);
    call.frame_register = compiler->register_count;

    return call;
}
