#include "compiler/generator/variable.h"
#include "common/vector.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/function_effects.h"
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
#include "compiler/lexer/token.h"
#include "compiler/cleanup.h"
#include "compiler/scope.h"
#include <stddef.h>
#include <stdint.h>

static Operand load_global_with_store_forwarding(Compiler* compiler, size_t position)
{
    PreviousInstruction previous;
    uint16_t stored_position;

    if (!get_previous_instruction(compiler, &previous)) {
        return make_operand(emit_ldg(compiler, position), true);
    }

    if (previous.opcode == OpStg) {
        stored_position = previous.b << 8 | previous.c;
    } else if (previous.opcode == OpStgi) {
        stored_position = previous.c;
    } else {
        return make_operand(emit_ldg(compiler, position), true);
    }

    if (stored_position != position || previous.a > compiler->register_count) {
        return make_operand(emit_ldg(compiler, position), true);
    }

    if (previous.a == compiler->register_count) {
        int reg = allocate_register(compiler);

        return make_operand(reg, true);
    }

    return make_operand(previous.a, false);
}

static Operand load_global_tuple(Compiler* compiler, size_t position, Type type)
{
    size_t slots = get_value_slot_count(type);
    int reg = compiler->register_count;

    for (size_t i = 0; i < slots; i++) {
        emit_ldg(compiler, position + i);
    }

    return make_typed_operand(reg, true, type);
}

static Operand load_global_variable(Compiler* compiler, ASTNode* ast)
{
    size_t position = get_global_position(&compiler->layout, ast);
    Type type = get_node_representation(ast);

    if (is_inline_aggregate(type.kind) && get_reference_type(ast) == RefNone) {
        return load_global_tuple(compiler, position, type);
    }

    if (is_slice_type(type.kind)) {
        int reg = emit_ldg(compiler, position);

        emit_ldg(compiler, position + 1);

        return make_slice_operand(reg, true);
    }

    bool wide = get_node_slot_count(ast) == 2;

    if (wide) {
        int reg = allocate_registers(compiler, 2);
        emit_global_instruction(compiler, OpLdg64, reg, position);

        return make_wide_operand(reg, true);
    }

    return load_global_with_store_forwarding(compiler, position);
}

static Operand load_local_variable(Compiler* compiler, ASTNode* ast)
{
    int position = get_local_position(compiler, ast);
    Type type = get_node_representation(ast);

    if (is_inline_aggregate(type.kind) && get_reference_type(ast) == RefNone) {
        return make_typed_operand(position, false, type);
    }

    if (is_slice_type(type.kind)) {
        return make_slice_operand(position, false);
    }

    return get_node_slot_count(ast) == 2
        ? make_wide_operand(position, false)
        : make_operand(position, false);
}

static Operand load_variable(Compiler* compiler, ASTNode* ast)
{
    if (is_top_level_scope(ast->binding.scope)) {
        return load_global_variable(compiler, ast);
    }

    return load_local_variable(compiler, ast);
}

static void store_global_cells(Compiler* compiler, size_t position, Operand value)
{
    for (size_t i = 0; i < value.slots; i++) {
        emit_global_instruction(compiler, OpStg, value.reg + i, position + i);
    }
}

static void store_global_variable(Compiler* compiler, ASTNode* ast, Operand value)
{
    size_t position = get_global_position(&compiler->layout, ast);

    if (value.pair) {
        store_global_cells(compiler, position, value);

        return;
    }

    if (value.slots == 2) {
        emit_global_instruction(compiler, OpStg64, value.reg, position);

        return;
    }

    emit_global_instruction(compiler, OpStg, value.reg, position);
}

static void store_local_variable(Compiler* compiler, ASTNode* ast, Operand value)
{
    int position = get_local_position(compiler, ast);

    emit_operand_to_register(compiler, position, value);
}

static void store_variable(Compiler* compiler, ASTNode* ast, Operand value)
{
    if (is_top_level_scope(ast->binding.scope)) {
        store_global_variable(compiler, ast, value);
    } else {
        store_local_variable(compiler, ast, value);
    }

    release_operand(compiler, value);
}

static void store_assignment_value(Compiler* compiler, ASTNode* symbol, Operand value)
{
    if (get_reference_type(symbol) == RefNone) {
        store_variable(compiler, symbol, value);

        return;
    }

    Operand reference = load_variable(compiler, symbol);
    Type type = get_node_representation(symbol);

    store_reference_value(compiler, reference, value, type);
    release_operand(compiler, value);
    release_operand(compiler, reference);
}

static void compile_compound_assignment(Compiler* compiler, ASTNode* ast, IntegerOperation operation)
{
    Type type = get_node_representation(ast->assignment.symbol);
    Operand left = load_variable_value(compiler, ast->assignment.symbol);

    if (!left.temporary && !is_direct_variable(compiler, ast->assignment.expr)) {
        left = materialize_operand(compiler, left);
    }

    Operand right = compile_converted_expression(compiler, ast->assignment.expr, type, false);
    Operand result;

    if (is_float_type(type.kind)) {
        Opcode opcode = get_float_opcode(type.kind, ast->assignment.operator.type);

        result = emit_float_operands(compiler, opcode, type, left, right);
    } else {
        result = emit_binary_operands(compiler, operation, type, left, right);
    }

    store_assignment_value(compiler, ast->assignment.symbol, result);
}

static Operand compile_assignment_value(Compiler* compiler, ASTNode* expression, Type type, bool transfers_value)
{
    if (transfers_value) {
        return compile_owned_expression(compiler, expression, type);
    }

    return compile_converted_expression(compiler, expression, type, false);
}

static void discard_replaced_allocation(Compiler* compiler, ASTNode* symbol, Type type, bool replaces_referent)
{
    bool has_allocation = replaces_referent || has_binding_allocation(&compiler->layout, symbol);

    if (!has_allocation) {
        return;
    }

    if (is_inline_aggregate(type.kind)) {
        emit_binding_cleanup(compiler, symbol);

        return;
    }

    if (!is_allocation_value(type)) {
        return;
    }

    bool existing_string = compiler->repl_mode && type.kind == TypeString && !replaces_referent;

    if (existing_string && contains_vector_item(&compiler->analyzer.escaping_allocations, symbol)) {
        return;
    }

    Operand previous = load_variable_value(compiler, symbol);
    previous.allocation = true;

    discard_value(compiler, previous);
}

static void compile_string_append(Compiler* compiler, ASTNode* ast, Type type)
{
    ASTNode* symbol = ast->assignment.symbol;
    ASTNode* expression = ast->assignment.expr;
    Type right_type = get_node_representation(expression);
    Operand left = load_variable_value(compiler, symbol);
    bool simple_operand = is_identifier(expression) || expression->type == ASTString;
    
    simple_operand = simple_operand || expression->type == ASTCharacter;

    if (!simple_operand) {
        left = own_value(compiler, left, type);
    }

    Operand right = compile_converted_expression(compiler, expression, right_type, false);
    Operand result = emit_binary_builtin(compiler, TokenPlus, type, right_type, left, right);

    discard_replaced_allocation(compiler, symbol, type, false);
    store_assignment_value(compiler, symbol, result);
}

static void compile_simple_assignment(Compiler* compiler, ASTNode* ast)
{
    ASTNode* symbol = ast->assignment.symbol;
    ASTNode* expression = ast->assignment.expr;
    bool reference = get_reference_type(symbol) != RefNone;
    bool rebinds_reference = reference && !is_variable_reference(symbol);

    if (rebinds_reference) {
        Operand value = compile_reference_expression(compiler, expression);

        store_variable(compiler, symbol, value);

        return;
    }

    Type type = get_node_representation(symbol);
    bool replaces_referent = reference && get_cleanup_type(type) == CleanupAllocation;
    bool transfers_value = !reference || replaces_referent;
    Operand value = compile_assignment_value(compiler, expression, type, transfers_value);

    discard_replaced_allocation(compiler, symbol, type, replaces_referent);
    store_assignment_value(compiler, symbol, value);
}

static void compile_power_assignment(Compiler* compiler, ASTNode* ast)
{
    Type type = get_node_representation(ast->assignment.symbol);
    Operand left = load_variable_value(compiler, ast->assignment.symbol);
    left = materialize_operand(compiler, left);
    Operand right = compile_expression(compiler, ast->assignment.expr, false);
    Operand result = emit_binary_builtin(compiler, TokenPower, type, type, left, right);

    store_assignment_value(compiler, ast->assignment.symbol, result);
}

static void compile_tuple_compound_assignment(Compiler* compiler, ASTNode* ast, Type left_type)
{
    ASTNode* symbol = ast->assignment.symbol;
    ASTNode* expression = ast->assignment.expr;
    Type right_type = get_node_representation(expression);
    TokenType operator = get_assignment_binary_token(ast->assignment.operator.type);

    Operand left = load_variable_value(compiler, symbol);
    left = materialize_operand(compiler, left);
    left.owned_members = get_binding_owned_members(&compiler->layout, symbol);
    bool starts_owning_members = left.owned_members == OwnedMembersNone && can_own_appended_members(compiler, ast);

    if (starts_owning_members) {
        left.owned_members = OwnedMembersArrays;
    }

    Operand right = compile_expression(compiler, expression, false);
    Operand result = emit_aggregate_binary_value(
        compiler, operator, left_type, right_type, left_type, ast->assignment.operand_type, left, right);

    store_assignment_value(compiler, symbol, result);
    release_operand(compiler, right);
    release_operand(compiler, left);

    if (starts_owning_members) {
        set_binding_owned_members(&compiler->layout, symbol, result.owned_members);
    }
}

static void compile_assignment_operator(Compiler* compiler, ASTNode* ast)
{
    switch (ast->assignment.operator.type) {
        case TokenPlusEqual:
            return compile_compound_assignment(compiler, ast, IntAdd);
        case TokenMinusEqual:
            return compile_compound_assignment(compiler, ast, IntSub);
        case TokenStarEqual:
            return compile_compound_assignment(compiler, ast, IntMul);
        case TokenSlashEqual:
            return compile_compound_assignment(compiler, ast, IntDiv);
        case TokenPercentEqual:
            return compile_compound_assignment(compiler, ast, IntRem);
        case TokenAndEqual:
            return compile_compound_assignment(compiler, ast, IntBand);
        case TokenOrEqual:
            return compile_compound_assignment(compiler, ast, IntBor);
        case TokenCircumflexEqual:
            return compile_compound_assignment(compiler, ast, IntBxor);
        case TokenLshiftEqual:
            return compile_compound_assignment(compiler, ast, IntLsl);
        case TokenRshiftEqual:
            return compile_compound_assignment(compiler, ast, IntLsr);
        case TokenPowerEqual:
            return compile_power_assignment(compiler, ast);
        case TokenEqual:
            return compile_simple_assignment(compiler, ast);
        default:
            return;
    }
}

static Operand compile_zero_value(Compiler* compiler, Type type, size_t slots)
{
    type = get_type_representation(type);

    if (is_inline_aggregate(type.kind)) {
        return compile_zero_aggregate(compiler, type);
    }

    if (slots == 2) {
        size_t position = make_i64_constant(compiler, 0);

        return make_wide_operand(emit_ldc_i64(compiler, position), true);
    }

    return make_operand(emit_ldi(compiler, 0), true);
}

static bool compile_unused_binding(Compiler* compiler, ASTNode* ast, size_t slots, bool unused, bool preserve)
{
    if (!unused || preserve) {
        return false;
    }

    compile_expression(compiler, ast->binding.expr, true);

    if (is_top_level_scope(ast->binding.scope)) {
        return true;
    }

    allocate_registers(compiler, slots);

    return true;
}

static void initialize_global_variable(Compiler* compiler, ASTNode* ast, Operand value)
{
    if (!is_top_level_scope(ast->binding.scope)) {
        return;
    }

    store_global_variable(compiler, ast, value);
    release_operand(compiler, value);
}

void clear_storage_slot(Compiler* compiler, ASTNode* binding, size_t offset)
{
    if (!is_top_level_scope(binding->binding.scope)) {
        int slot = get_local_position(compiler, binding) + (int)offset;

        emit_instruction(compiler, OpLdi, slot, 0, 0);

        return;
    }

    size_t slot = get_global_position(&compiler->layout, binding) + offset;
    int zero = emit_ldi(compiler, 0);

    emit_global_instruction(compiler, OpStg, zero, slot);
    release_register(compiler);
}

void compile_assignment(Compiler* compiler, ASTNode* ast)
{
    Type type = get_node_representation(ast->assignment.symbol);
    bool compound = ast->assignment.operator.type != TokenEqual;

    if (compound && is_array_type(type.kind)) {
        compile_array_compound_assignment(compiler, ast);

        return;
    }

    if (compound && type.kind == TypeTuple) {
        compile_tuple_compound_assignment(compiler, ast, type);

        return;
    }

    bool appends_string = type.kind == TypeString && ast->assignment.operator.type == TokenPlusEqual;
    if (appends_string) {
        compile_string_append(compiler, ast, type);

        return;
    }

    compile_assignment_operator(compiler, ast);
}

static bool shares_aggregate_parameter_strings(const ASTNode* source)
{
    if (!is_identifier(source)) {
        return false;
    }

    ASTNode* symbol = source->identifier.symbol;

    return is_parameter(symbol) && get_reference_type(symbol) == RefNone;
}

static bool shares_tuple_call_strings(Compiler* compiler, const ASTNode* source)
{
    if (source->type != ASTFunctionCall || get_reference_type(source) != RefNone) {
        return false;
    }

    ASTNode* definition = source->function_call.symbol;
    OwnedMembers members = get_function_result_owned_members(&compiler->layout, definition);

    return members != OwnedMembersConcatenated;
}

static bool shares_destructured_string(Compiler* compiler, const ASTNode* expression)
{
    if (expression->type != ASTIndex || !is_identifier(expression->index.target)) {
        return false;
    }

    const ASTNode* source = expression->index.target->identifier.symbol;

    if (!is_binding_node(source) || !source->binding.destructure_count) {
        return false;
    }

    Type type = get_node_representation(source);
    const ASTNode* initializer = source->binding.expr;

    if (!is_inline_aggregate(type.kind)) {
        return false;
    }

    return shares_aggregate_parameter_strings(initializer) || shares_tuple_call_strings(compiler, initializer);
}

static bool shares_string_initializer(Compiler* compiler, const ASTNode* binding, Type type)
{
    bool fixed = binding->binding.binding_type == BindingFixed && !binding->binding.address_taken;

    if (type.kind != TypeString || !fixed || get_reference_type(binding) != RefNone) {
        return false;
    }

    const ASTNode* expression = binding->binding.expr;

    if (!expression) {
        return false;
    }

    if (expression->type == ASTFunctionCall) {
        return function_returns_pooled_string(expression->function_call.symbol);
    }

    return expression->type == ASTString || shares_destructured_string(compiler, expression);
}

static Operand compile_variable_initializer(Compiler* compiler, ASTNode* ast, Type type, size_t slots, bool shared)
{
    if (is_none(ast->binding.expr)) {
        return compile_zero_value(compiler, type, slots);
    }

    bool reference = get_reference_type(ast) != RefNone;
    bool members = type.kind == TypeTuple || has_reference_members(type);
    bool projection = ast->binding.destructure_count && members;
    bool owns_value = !reference && ast->binding.binding_type != BindingConstant && !projection && !shared;

    if (owns_value) {
        return compile_owned_expression(compiler, ast->binding.expr, type);
    }

    return compile_converted_expression(compiler, ast->binding.expr, type, reference);
}

static void record_array_member_ownership(Compiler* compiler, ASTNode* binding, Type type, Operand value)
{
    bool owns_members = is_array_type(type.kind) && value.owned_members != OwnedMembersNone;
    bool owns_storage = has_binding_allocation(&compiler->layout, binding);

    if (!owns_members || !owns_storage || is_top_level_scope(binding->binding.scope)) {
        return;
    }

    bool keeps_members;

    if (value.owned_members == OwnedMembersArrays) {
        keeps_members = binding->binding.destructure_count || has_only_non_escaping_member_reads(binding);
    } else {
        keeps_members = can_own_string_array_members(compiler, binding);
    }

    if (keeps_members) {
        set_binding_owned_members(&compiler->layout, binding, value.owned_members);
    }
}

static void compile_binding_value(Compiler* compiler, ASTNode* ast)
{
    set_register_position(&compiler->layout, ast, compiler->register_count);

    size_t slots = get_node_slot_count(ast);
    bool unused = ast->binding.read_count == ast->binding.discarded_read_count;
    bool constant_binding = ast->binding.binding_type == BindingConstant;
    bool constant_value = constant_binding && !ast->binding.address_taken;
    bool preserve = compiler->repl_mode && is_compiling_top_level(compiler);

    if (compile_unused_binding(compiler, ast, slots, unused || constant_value, preserve)) {
        record_binding_allocation(compiler, ast, false);

        return;
    }

    Type type = get_node_representation(ast);
    bool shared = shares_string_initializer(compiler, ast, type);
    Operand value = compile_variable_initializer(compiler, ast, type, slots, shared);
    bool direct = ast->binding.reference_type == RefNone && !constant_binding;
    bool empty_tuple = is_none(ast->binding.expr) && is_owned_type(type);
    bool owns_tuple = is_inline_aggregate(type.kind) && (empty_tuple || value.owned_members != OwnedMembersNone);
    bool projection = ast->binding.destructure_count && !value.allocation;
    bool storage = !projection && is_allocation_value(type);
    bool owns_storage = direct && !shared;
    owns_storage = owns_storage && (storage || owns_tuple);

    record_binding_allocation(compiler, ast, owns_storage);
    record_array_member_ownership(compiler, ast, type, value);

    if (!value.temporary) {
        int reg = allocate_registers(compiler, slots);

        emit_operand_mov(compiler, reg, value);

        value.reg = reg;
        value.temporary = true;
    }

    initialize_global_variable(compiler, ast, value);
}

static void swap_initializer_code(Compiler* compiler)
{
    CodeObject code = compiler->function->code;
    compiler->function->code = compiler->initializers;
    compiler->initializers = code;
}

static void compile_static_binding(Compiler* compiler, ASTNode* ast)
{
    FunctionObject* function = compiler->function;
    size_t start = compiler->initializers.count;
    int registers = compiler->register_count;
    size_t barrier = compiler->peephole_barrier;
    compiler->function = compiler->module->functions.data[0];
    compiler->register_count = 0;
    compiler->peephole_barrier = start;

    swap_initializer_code(compiler);
    compile_binding_value(compiler, ast);
    swap_initializer_code(compiler);

    compiler->function = function;
    compiler->register_count = registers;
    compiler->peephole_barrier = barrier;

    if (is_zero_initializer(compiler, ast->binding.expr)) {
        compiler->initializers.count = start;
    }
}

void compile_binding(Compiler* compiler, ASTNode* ast)
{
    if (is_top_level_scope(ast->binding.scope)) {
        assign_global_position(&compiler->layout, ast, &compiler->module->global_count);
    }

    if (ast->binding.is_static) {
        compile_static_binding(compiler, ast);

        return;
    }

    compile_binding_value(compiler, ast);
}

Operand compile_identifier(Compiler* compiler, ASTNode* ast)
{
    ASTNode* symbol = ast->identifier.symbol;

    if (is_binding_node(symbol) && symbol->binding.binding_type == BindingConstant) {
        Type type = get_node_representation(symbol);

        return compile_converted_expression(compiler, symbol->binding.expr, type, false);
    }

    return load_variable_value(compiler, symbol);
}

int get_local_position(Compiler* compiler, ASTNode* ast)
{
    int position = get_register_position(&compiler->layout, ast);
    size_t slots = get_node_slot_count(ast);
    int extent = position + slots;

    check_register_count(compiler, extent);

    return position;
}

bool is_direct_variable(Compiler* compiler, ASTNode* ast)
{
    if (!is_identifier(ast)) {
        return false;
    }

    ASTNode* symbol = ast->identifier.symbol;

    return !is_top_level_scope(symbol->binding.scope) || is_compiling_top_level(compiler);
}

Operand load_tuple_storage(Compiler* compiler, ASTNode* binding, size_t offset, Type type)
{
    if (is_top_level_scope(binding->binding.scope)) {
        size_t slot = get_global_position(&compiler->layout, binding) + offset;

        return load_global_tuple(compiler, slot, type);
    }

    int slot = get_local_position(compiler, binding) + (int)offset;

    return make_typed_operand(slot, false, type);
}

Operand load_variable_value(Compiler* compiler, ASTNode* symbol)
{
    Operand value = load_variable(compiler, symbol);
    Type type = get_node_representation(symbol);

    if (get_reference_type(symbol) == RefNone || is_slice_type(type.kind)) {
        return value;
    }

    return dereference_operand(compiler, value, type);
}

Operand move_binding_allocation(Compiler* compiler, ASTNode* binding, Operand value)
{
    Operand result = materialize_operand(compiler, value);
    int reg = emit_ldi(compiler, 0);
    Operand empty = make_operand(reg, true);

    store_variable(compiler, binding, empty);
    result.allocation = true;
    result.owned_members = get_binding_owned_members(&compiler->layout, binding);

    return result;
}

Operand reference_variable(Compiler* compiler, ASTNode* ast)
{
    if (get_reference_type(ast) != RefNone) {
        return load_variable(compiler, ast);
    }

    int reg = allocate_register(compiler);

    if (is_top_level_scope(get_scope(ast))) {
        size_t position = get_global_position(&compiler->layout, ast);
        emit_global_instruction(compiler, OpRefg, reg, position);

        return make_operand(reg, true);
    }

    emit_instruction(compiler, OpRefl, reg, get_local_position(compiler, ast), 0);

    return make_operand(reg, true);
}

void store_tuple_storage(Compiler* compiler, ASTNode* binding, size_t offset, Operand value)
{
    if (is_top_level_scope(binding->binding.scope)) {
        size_t slot = get_global_position(&compiler->layout, binding) + offset;

        store_global_cells(compiler, slot, value);

        return;
    }

    int slot = get_local_position(compiler, binding) + (int)offset;

    emit_operand_mov(compiler, slot, value);
}
