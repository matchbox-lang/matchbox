#include "compiler/generator/value_ownership.h"
#include "builtin/builtin.h"
#include "common/array_type.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/generator/aggregate.h"
#include "compiler/generator/array.h"
#include "compiler/generator/conversion.h"
#include "compiler/generator/emitter.h"
#include "compiler/generator/expression.h"
#include "compiler/generator/function.h"
#include "compiler/generator/memory.h"
#include "compiler/generator/scope_cleanup.h"
#include "compiler/generator/storage_layout.h"
#include "compiler/generator/variable.h"
#include "compiler/scope.h"

static bool has_safe_append_initializer(const ASTNode* expression, Type type, bool* has_strings);

static size_t count_member_comparison_reads(const ASTNode* ast, const ASTNode* binding)
{
    if (ast->type == ASTPrefix && ast->prefix.operator.type == TokenKeywordNot) {
        return count_member_comparison_reads(ast->prefix.expr, binding);
    }

    if (ast->type != ASTBinary || !is_equality_token(ast->binary.operator.type)) {
        return 0;
    }

    size_t left = get_root_binding(ast->binary.left_expr) == binding;
    size_t right = get_root_binding(ast->binary.right_expr) == binding;

    return left + right;
}

static size_t count_append_reads(const ASTNode* ast, const ASTNode* binding)
{
    return ast->assignment.symbol == binding && ast->assignment.operator.type == TokenPlusEqual;
}

static size_t count_builtin_comparison_reads(const ASTNode* ast, const ASTNode* binding)
{
    size_t count = 0;

    for (size_t i = 0; i < ast->builtin_call.args.count; i++) {
        const ASTNode* argument = ast->builtin_call.args.data[i];

        count += count_member_comparison_reads(argument, binding);
    }

    return count;
}

static size_t count_pooled_string_replacement(const ASTNode* ast, const ASTNode* binding)
{
    ASTNode* target = ast->index.target;
    Type type = get_type_representation(ast->index.type_id);
    bool direct = is_identifier(target) && target->identifier.symbol == binding;
    bool pooled = ast->index.value->type == ASTString && ast->index.operator.type == TokenEqual;
    Type source = get_node_representation(target);

    return direct && pooled && is_array_type(source.kind) && type.kind == TypeString;
}

static size_t count_safe_binding_reads(const ASTNode* ast, const ASTNode* binding)
{
    switch (ast->type) {
        case ASTAssignment:
            return count_append_reads(ast, binding);
        case ASTIndexAssignment:
            return count_pooled_string_replacement(ast, binding);
        case ASTBuiltinCall:
            return count_builtin_comparison_reads(ast, binding);
        default:
            return count_member_comparison_reads(ast, binding);
    }
}

static bool is_pooled_string_array(const ASTNode* expression)
{
    if (!expression || expression->type != ASTArray) {
        return false;
    }

    for (size_t i = 0; i < expression->array.elements.count; i++) {
        ASTNode* element = expression->array.elements.data[i];

        if (element->type != ASTString && !is_pooled_string_array(element)) {
            return false;
        }
    }

    return true;
}

static bool has_safe_tuple_initializer(const ASTNode* expression, Type type, bool* has_strings)
{
    if (!expression || expression->type != ASTTuple) {
        return false;
    }

    for (size_t i = 0; i < expression->tuple.elements.count; i++) {
        MemberStorage element = get_member_storage(type, i);

        if (element.reference != RefNone) {
            continue;
        }

        const ASTNode* value = get_tuple_element_expression(expression, i);

        if (!has_safe_append_initializer(value, element.type, has_strings)) {
            return false;
        }
    }

    return true;
}

static bool has_safe_tuple_array_initializer(const ASTNode* expression, Type type, bool* has_strings)
{
    if (!expression || expression->type != ASTArray) {
        return false;
    }

    Type element = type.array->element_type;

    if (expression->array.flat) {
        element = get_array_leaf_type(type);
    }

    bool safe = true;

    for (size_t i = 0; i < expression->array.elements.count && safe; i++) {
        const ASTNode* value = expression->array.elements.data[i];

        safe = has_safe_append_initializer(value, element, has_strings);
    }

    return safe;
}

static bool has_safe_append_initializer(const ASTNode* expression, Type type, bool* has_strings)
{
    type = get_type_representation(type);

    if (type.kind == TypeTuple) {
        return has_safe_tuple_initializer(expression, type, has_strings);
    }

    if (type.kind == TypeString) {
        *has_strings = true;

        return expression && expression->type == ASTString;
    }

    if (!is_array_type(type.kind)) {
        return true;
    }

    Type leaf = get_array_leaf_type(type);
    leaf = get_type_representation(leaf);

    if (is_inline_aggregate(leaf.kind)) {
        return has_safe_tuple_array_initializer(expression, type, has_strings);
    }

    if (leaf.kind != TypeString) {
        return true;
    }

    *has_strings = true;

    return is_pooled_string_array(expression);
}

static bool is_local_append_target(const Compiler* compiler, const ASTNode* ast)
{
    const ASTNode* binding = ast->assignment.symbol;
    const BlockCleanup* block = compiler->block_cleanup;

    if (!block || block->count >= block->nodes->count || block->nodes->data[block->count] != ast) {
        return false;
    }

    if (!is_binding_node(binding) || !has_binding_allocation(&compiler->layout, binding)) {
        return false;
    }

    return contains_vector_item(block->nodes, binding);
}

static bool has_pooled_append_initializer(const ASTNode* binding)
{
    Type type = get_node_representation(binding);
    const ASTNode* initializer = binding->binding.expr;
    bool has_strings = false;
    bool safe_initializer = has_safe_append_initializer(initializer, type, &has_strings);

    return safe_initializer && has_strings;
}

static bool has_only_safe_binding_reads(const Vector* statements, const ASTNode* binding)
{
    size_t safe_reads = 0;

    for (size_t i = 0; i < statements->count; i++) {
        const ASTNode* statement = statements->data[i];
        safe_reads += count_safe_binding_reads(statement, binding);
    }

    return safe_reads == binding->binding.read_count;
}

bool can_own_appended_members(const Compiler* compiler, const ASTNode* ast)
{
    if (ast->assignment.operator.type != TokenPlusEqual || !is_local_append_target(compiler, ast)) {
        return false;
    }

    const ASTNode* binding = ast->assignment.symbol;

    if (!has_pooled_append_initializer(binding)) {
        return false;
    }

    return has_only_safe_binding_reads(compiler->block_cleanup->nodes, binding);
}

bool can_own_string_array_members(const Compiler* compiler, const ASTNode* binding)
{
    const BlockCleanup* block = compiler->block_cleanup;

    if (!block || binding->binding.address_taken) {
        return false;
    }

    return has_only_safe_binding_reads(block->nodes, binding);
}

static bool can_move_binding(Compiler* compiler, ASTNode* binding, Type type)
{
    if (has_exclusive_member(type)) {
        return true;
    }

    if (!is_binding_node(binding) || compiler->loop_jumps) {
        return false;
    }

    if (binding->binding.address_taken || binding->binding.read_count != 1) {
        return false;
    }

    return !is_top_level_scope(binding->binding.scope);
}

Operand compile_owned_expression(Compiler* compiler, ASTNode* ast, Type type)
{
    Operand value = compile_converted_expression(compiler, ast, type, false);

    if (!is_identifier(ast)) {
        return own_value(compiler, value, type);
    }

    ASTNode* binding = ast->identifier.symbol;

    if (!has_binding_allocation(&compiler->layout, binding) || !can_move_binding(compiler, binding, type)) {
        return own_value(compiler, value, type);
    }

    if (is_inline_aggregate(type.kind)) {
        value = materialize_operand(compiler, value);
        clear_aggregate_allocations(compiler, type, binding, 0);

        value.owned_members = get_binding_owned_members(&compiler->layout, binding);

        if (value.owned_members == OwnedMembersNone) {
            value.owned_members = OwnedMembersArrays;
        }

        return value;
    }

    if (is_array_type(type.kind)) {
        return move_binding_allocation(compiler, binding, value);
    }

    return own_value(compiler, value, type);
}

void discard_typed_value(Compiler* compiler, Operand value, Type type)
{
    if (is_inline_aggregate(type.kind) && value.owned_members != OwnedMembersNone) {
        emit_aggregate_cleanup(compiler, type, value.reg, value.owned_members);
    } else if (is_array_type(type.kind) && value.allocation && value.owned_members != OwnedMembersNone) {
        emit_array_members_cleanup(compiler, type, value.reg, value.owned_members);
    }

    discard_value(compiler, value);
}

void discard_value(Compiler* compiler, Operand value)
{
    if (value.allocation) {
        emit_free(compiler, value.reg);
    }

    release_operand(compiler, value);
}

static Operand load_binding_for_cleanup(Compiler* compiler, ASTNode* binding)
{
    if (is_binding_node(binding) && is_top_level_scope(binding->binding.scope)) {
        return load_variable_value(compiler, binding);
    }

    int reg = get_register_position(&compiler->layout, binding);

    return make_operand(reg, false);
}

static void emit_owned_storage_cleanup(Compiler* compiler, Type type, int reg, OwnedMembers members)
{
    if (is_inline_aggregate(type.kind)) {
        emit_aggregate_cleanup(compiler, type, reg, members);

        return;
    }

    if (is_array_type(type.kind) && members != OwnedMembersNone) {
        emit_array_members_cleanup(compiler, type, reg, members);
    }

    emit_free(compiler, reg);
}

void emit_binding_cleanup(Compiler* compiler, ASTNode* binding)
{
    Operand value = load_binding_for_cleanup(compiler, binding);
    const ASTNode* storage = binding->type == ASTFor ? binding->for_statement.array : binding;
    Type type = get_node_representation(storage);
    OwnedMembers members = get_binding_owned_members(&compiler->layout, binding);

    emit_owned_storage_cleanup(compiler, type, value.reg, members);
    release_operand(compiler, value);
}

bool is_allocation_value(Type type)
{
    type = get_type_representation(type);

    return type.kind == TypeString || type.kind == TypeArray;
}

Operand own_value(Compiler* compiler, Operand value, Type type)
{
    type = get_type_representation(type);

    if (type.kind != TypeString && !is_owned_type(type)) {
        return value;
    }

    if (value.allocation || value.owned_members != OwnedMembersNone) {
        return value;
    }

    const Builtin* copy = resolve_builtin("copy", &type, 1);

    if (type.kind == TypeString) {
        return emit_builtin_operands(compiler, copy, &type, &value, 1, false);
    }

    Operand result = emit_value_copy(compiler, copy, type, value);

    if (value.temporary && is_inline_aggregate(type.kind)) {
        emit_operand_mov(compiler, value.reg, result);
        release_operand(compiler, result);
        result.reg = value.reg;
    }

    return result;
}

void record_binding_allocation(Compiler* compiler, ASTNode* binding, bool allocation)
{
    bool escapes = contains_vector_item(&compiler->analyzer.escaping_allocations, binding);

    set_binding_allocation(&compiler->layout, binding, allocation && !escapes);
}
