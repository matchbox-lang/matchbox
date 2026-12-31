#include "compiler/analyzer/control_flow.h"
#include "common/array_type.h"
#include "common/vector.h"
#include "compiler/analyzer/aggregate.h"
#include "compiler/analyzer/aggregate_reference.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/ownership.h"
#include "compiler/analyzer/reference.h"
#include "compiler/analyzer/type.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/control_flow.h"
#include "compiler/ast/literal.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"
#include "runtime/string_object.h"

static Type analyze_scoped_branch(Analyzer* analyzer, ASTNode* branch, ASTNode* binding, Type type, bool moves_result)
{
    Scope* previous_scope = enter_branch_scope(analyzer, branch, binding);
    Type result_type = analyze_branch_contents(analyzer, branch, type, moves_result);
    analyzer->current_scope = previous_scope;

    return result_type;
}

static void validate_conditional_expression(ASTNode* ast)
{
    if (!ast->conditional.expression) {
        return;
    }

    validate_expression_branch(ast->conditional.then_branch, ast->conditional.token);

    if (ast->conditional.else_branch) {
        validate_expression_branch(ast->conditional.else_branch, ast->conditional.token);
    }
}

static void analyze_conditional_condition(Analyzer* analyzer, ASTNode* ast)
{
    analyze_node(analyzer, ast->conditional.condition);

    Type type_base = get_node_representation(ast->conditional.condition);

    if (type_base.kind != TypeBool) {
        semantic_error("Condition must have type bool", ast->conditional.token);
    }
}

static void analyze_conditional_branches(Analyzer* analyzer, ASTNode* ast, Type* then_type, Type* else_type)
{
    Vector* continuation_nodes = analyzer->current_nodes;
    size_t continuation_start = analyzer->next_node;
    Vector then_states;
    Vector else_states;

    analyze_conditional_condition(analyzer, ast);
    capture_ownership_states(analyzer, &then_states, analyzer->current_scope);
    copy_ownership_states(&else_states, &then_states);

    analyzer->current_nodes = continuation_nodes;
    analyzer->next_node = continuation_start;

    release_references_dead_on_branch(analyzer, &then_states, ast->conditional.then_branch, NULL);

    Type type = ast->conditional.type_id;
    *then_type = analyze_scoped_branch(analyzer, ast->conditional.then_branch, NULL, type, ast->conditional.expression);

    update_ownership_states(analyzer, &then_states);

    analyzer->current_nodes = continuation_nodes;
    analyzer->next_node = continuation_start;

    analyze_ownership_branch(analyzer, &else_states, ast->conditional.else_branch, type, else_type,
        ast->conditional.expression);
    merge_ownership_states(analyzer, &then_states, &else_states);
    free_ownership_states(&then_states);
    free_ownership_states(&else_states);
}

static void validate_conditional_result(ASTNode* ast, Type then_type, Type else_type)
{
    Type then_type_base = get_type_representation(then_type);
    Type else_type_base = get_type_representation(else_type);

    if (!ast->conditional.else_branch) {
        semantic_token_error("If expression requires an else branch ", ast->conditional.token);
    }

    if (then_type_base.kind == TypeVoid || else_type_base.kind == TypeVoid) {
        semantic_token_error("Conditional expression branch must produce a value ", ast->conditional.token);
    }

    if (!types_equal(then_type, else_type)) {
        semantic_token_error("Conditional expression branches have incompatible types ", ast->conditional.token);
    }
}

static void merge_conditional_references(Analyzer* analyzer, ASTNode* ast)
{
    TypeKind kind = ast->conditional.type_id.kind;
    bool has_expected_type = kind != TypeUnknown && kind != TypeVoid;
    ASTNode* then_result = get_branch_result(ast->conditional.then_branch);
    ASTNode* else_result = get_branch_result(ast->conditional.else_branch);

    merge_branch_reference(analyzer, ast, then_result, true, has_expected_type, ast->conditional.token);
    merge_branch_reference(analyzer, ast, else_result, false, has_expected_type, ast->conditional.token);
}

static void resolve_for_binding_type(ASTNode* binding, Type type)
{
    Type declared = binding->binding.type_id;
    Type declared_base = get_type_representation(declared);

    if (declared_base.kind == TypeUnknown) {
        binding->binding.type_id = type;
    } else if (!can_assign_type(type, declared, RefNone, RefNone)) {
        semantic_error("For binding type is incompatible with the element type", binding->binding.token);
    }

    if (binding->binding.reference_type != RefNone) {
        semantic_error("For bindings require value types", binding->binding.token);
    }
}

static void define_for_binding(Analyzer* analyzer, ASTNode* binding, StringView id)
{
    binding->binding.scope = analyzer->current_scope;

    initialize_variable(binding);
    set_local_symbol(analyzer->current_scope, id, binding);
}

static void analyze_for_binding(Analyzer* analyzer, ASTNode* binding, Type type)
{
    if (!binding) {
        return;
    }

    resolve_type(analyzer, &binding->binding.type_id);

    StringView id = get_string_view(binding->binding.id);

    if (get_local_symbol(analyzer->current_scope, id)) {
        redefinition_error("Variable", binding->binding.token);
    }

    resolve_for_binding_type(binding, type);
    define_for_binding(analyzer, binding, id);
}

static void collect_for_origins(ASTNode* array, Vector* origins)
{
    if (array->type == ASTIndex) {
        collect_for_origins(array->index.target, origins);

        return;
    }

    Vector* references = get_reference_origins_from_expression(array);

    merge_reference_origins(origins, references);

    if (array->type == ASTIdentifier) {
        add_reference_origin(origins, array->identifier.symbol);
    }
}

static void adjust_for_shared_access_counts(Vector* origins, int change)
{
    for (size_t i = 0; i < origins->count; i++) {
        ASTNode* origin = origins->data[i];
        size_t* count = get_shared_access_count(origin);
        *count += change;
    }
}

static void analyze_for_index(Analyzer* analyzer, ASTNode* index)
{
    if (!index) {
        return;
    }

    Type type = get_node_representation(index);

    if (type.kind != TypeUnknown && type.kind != TypeUsize) {
        semantic_error("For index binding requires usize", index->binding.token);
    }

    analyze_for_binding(analyzer, index, (Type){.kind = TypeUsize});
}

static void analyze_for_body(Analyzer* analyzer, ASTNode* ast, Type element_type)
{
    ASTNode* body = ast->for_statement.body;
    Scope* previous_scope = enter_branch_scope(analyzer, body, NULL);

    analyze_for_index(analyzer, ast->for_statement.index);
    ASTNode* value = ast->for_statement.value;
    analyze_for_binding(analyzer, value, element_type);

    if (value && has_reference_members(element_type)) {
        size_t leaves = count_type_leaves(element_type);
        copy_array_item_references(analyzer, value, ast->for_statement.array, leaves);
    }

    analyze_branch_contents(analyzer, body, (Type){.kind = TypeVoid}, false);

    analyzer->current_scope = previous_scope;
}

static void analyze_for_ownership(Analyzer* analyzer, ASTNode* ast, Type element_type)
{
    Vector entry_states;
    Vector body_states;
    LoopPath path = {ast, analyzer->loop_path, &entry_states};
    analyzer->loop_path = &path;

    capture_ownership_states(analyzer, &entry_states, analyzer->current_scope);
    copy_ownership_states(&body_states, &entry_states);
    analyze_for_body(analyzer, ast, element_type);
    validate_loop_ownership(analyzer, &entry_states, ast->for_statement.token);
    update_ownership_states(analyzer, &body_states);

    analyzer->loop_path = path.previous;

    merge_ownership_states(analyzer, &entry_states, &body_states);
    free_ownership_states(&entry_states);
    free_ownership_states(&body_states);
}

static void infer_range_literals(ASTNode* start, ASTNode* end)
{
    bool start_negative;
    bool end_negative;
    ASTNode* first = get_integer_literal(start, &start_negative);
    ASTNode* last = get_integer_literal(end, &end_negative);
    bool both_literals = first && last;

    if (both_literals && !start_negative && !end_negative) {
        Type type = {.kind = TypeUsize};

        apply_integer_literal_type(start, type);
        apply_integer_literal_type(end, type);

        return;
    }

    if (both_literals || (!first && !last)) {
        return;
    }

    ASTNode* literal = first ? first : last;
    bool negative = first ? start_negative : end_negative;
    Type type = get_node_representation(first ? end : start);

    if (integer_literal_fits_type(literal->integer_literal.value, negative, type)) {
        apply_integer_literal_type(first ? start : end, type);
    }
}

static Type resolve_range_type(ASTNode* start, ASTNode* end, Token token)
{
    if (get_reference_type(start) != RefNone || get_reference_type(end) != RefNone) {
        semantic_error("Range bounds require integer values", token);
    }

    infer_range_literals(start, end);

    Type left = get_node_representation(start);
    Type right = get_node_representation(end);
    TypeKind kind = get_common_numeric_type(left.kind, right.kind);

    if (!is_integer_type(kind)) {
        semantic_error("Range bounds require a common integer type", token);
    }

    return (Type){.kind = kind};
}

Type analyze_branch_contents(Analyzer* analyzer, ASTNode* branch, Type type, bool moves_result)
{
    size_t count = count_vector(&branch->compound.statements);
    Type base = get_type_representation(type);
    bool contextual = base.kind != TypeVoid && !is_slice_type(base.kind);
    Type expected = contextual ? type : (Type){0};

    analyze_branch_nodes(analyzer, &branch->compound.statements, expected);

    if (!count) {
        return (Type){.kind = TypeVoid};
    }

    ASTNode* result = get_vector_at(&branch->compound.statements, count - 1);
    Type result_type = get_node_data_type(result);

    if (moves_result) {
        consume_transferred_value(analyzer, result);
        consume_exclusive_reference(analyzer, result);
    }

    if (can_assign_type(result_type, type, RefNone, RefNone)) {
        return type;
    }

    return result_type;
}

void analyze_conditional(Analyzer* analyzer, ASTNode* ast)
{
    Type then_type;
    Type else_type;

    validate_conditional_expression(ast);
    analyze_conditional_branches(analyzer, ast, &then_type, &else_type);

    if (!ast->conditional.expression) {
        ast->conditional.type_id = (Type){.kind = TypeVoid};

        return;
    }

    validate_conditional_result(ast, then_type, else_type);
    merge_conditional_references(analyzer, ast);

    ast->conditional.type_id = then_type;
}

Type analyze_else_branch(Analyzer* analyzer, ASTNode* branch, Type type, bool moves_result)
{
    if (!branch) {
        return (Type){.kind = TypeVoid};
    }

    if (branch->type == ASTConditional) {
        branch->conditional.type_id = type;
        analyze_node(analyzer, branch);

        return get_node_data_type(branch);
    }

    return analyze_scoped_branch(analyzer, branch, NULL, type, moves_result);
}

static void track_tuple_iteration_read(ASTNode* source, Type element_type)
{
    Type element = get_type_representation(element_type);

    if (is_inline_aggregate(element.kind) && is_identifier(source)) {
        track_non_escaping_member_read(source->identifier.symbol);
    }
}

static void analyze_for_range_bounds(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* start = ast->for_statement.array;
    ASTNode* end = ast->for_statement.end;

    analyze_node(analyzer, start);
    analyze_node(analyzer, end);

    Type type = {.kind = ast->for_statement.range_kind};

    if (type.kind == TypeUnknown) {
        type = resolve_range_type(start, end, ast->for_statement.token);
        ast->for_statement.range_kind = type.kind;
    }

    analyze_for_ownership(analyzer, ast, type);
}

static void analyze_for_collection(Analyzer* analyzer, ASTNode* ast, Type source_type)
{
    ASTNode* source = ast->for_statement.array;
    Type type = get_type_representation(source_type);

    if (!is_contiguous_type(type.kind)) {
        semantic_error("For iteration requires an array, slice or numeric Range", ast->for_statement.token);
    }

    Type element_type = type.array->element_type;

    if (has_exclusive_member(element_type)) {
        semantic_error("Iteration cannot copy an item containing exclusive access", ast->for_statement.token);
    }

    Vector origins = {0};

    track_tuple_iteration_read(source, element_type);
    collect_for_origins(source, &origins);
    adjust_for_shared_access_counts(&origins, 1);
    analyze_for_ownership(analyzer, ast, element_type);
    adjust_for_shared_access_counts(&origins, -1);
    free_vector(&origins);
}

void analyze_for(Analyzer* analyzer, ASTNode* ast)
{
    if (ast->for_statement.end) {
        analyze_for_range_bounds(analyzer, ast);

        return;
    }

    ASTNode* source = ast->for_statement.array;
    analyze_node(analyzer, source);

    Type source_type = get_node_data_type(source);
    Type range_element = get_range_element_type(source_type);

    if (range_element.kind != TypeUnknown) {
        analyze_for_ownership(analyzer, ast, range_element);

        return;
    }

    analyze_for_collection(analyzer, ast, source_type);
}

void analyze_loop_control(Analyzer* analyzer, ASTNode* ast)
{
    LoopPath* path = analyzer->loop_path;

    if (!path) {
        semantic_error("Loop control requires an enclosing loop", ast->loop_control.token);
    }

    validate_loop_ownership(analyzer, path->entry_states, ast->loop_control.token);
}

void analyze_while(Analyzer* analyzer, ASTNode* ast)
{
    Vector entry_states;
    Vector body_states;
    LoopPath path = {ast, analyzer->loop_path, &entry_states};
    analyzer->loop_path = &path;

    capture_ownership_states(analyzer, &entry_states, analyzer->current_scope);
    copy_ownership_states(&body_states, &entry_states);
    analyze_node(analyzer, ast->while_statement.condition);

    Type type_base = get_node_representation(ast->while_statement.condition);

    if (type_base.kind != TypeBool) {
        semantic_error("While condition must have type bool", ast->while_statement.token);
    }

    analyze_scoped_branch(analyzer, ast->while_statement.body, NULL, (Type){.kind = TypeVoid}, false);
    validate_loop_ownership(analyzer, &entry_states, ast->while_statement.token);
    update_ownership_states(analyzer, &body_states);

    analyzer->loop_path = path.previous;

    merge_ownership_states(analyzer, &entry_states, &body_states);
    free_ownership_states(&entry_states);
    free_ownership_states(&body_states);
}

Scope* enter_branch_scope(Analyzer* analyzer, ASTNode* branch, ASTNode* binding)
{
    Scope* previous_scope = analyzer->current_scope;
    branch->compound.scope = create_scope(previous_scope);
    analyzer->current_scope = branch->compound.scope;

    if (binding) {
        binding->binding.scope = analyzer->current_scope;
        
        StringView id = get_string_view(binding->binding.id);

        initialize_variable(binding);
        set_local_symbol(analyzer->current_scope, id, binding);
    }

    return previous_scope;
}

void merge_branch_reference(Analyzer* analyzer, ASTNode* ast, ASTNode* result, bool first, bool has_expected_type,
    Token token)
{
    ReferenceType type = get_reference_type(result);

    if (first && !has_expected_type) {
        set_expression_reference_type(ast, type);
    } else if (get_reference_type(ast) != type) {
        semantic_token_error("Expression branches have incompatible reference types ", token);
    }

    Vector* origins = get_reference_origins_from_expression(result);
    Vector* expression_origins = get_reference_origins(ast);
    
    merge_reference_origins(expression_origins, origins);

    Type value_type = get_node_data_type(result);
    size_t leaves = count_type_leaves(value_type);

    validate_aggregate_references(analyzer, result, token);
    copy_aggregate_references(analyzer, ast, result, 0, 0, leaves);
}

void validate_expression_branch(ASTNode* branch, Token token)
{
    if (branch->type == ASTConditional) {
        return;
    }

    Vector* statements = &branch->compound.statements;
    if (count_vector(statements) != 1) {
        semantic_token_error("Expression branch must contain exactly one expression ", token);
    }

    ASTNode* expression = get_vector_at(statements, 0);
    if (!is_expression_statement(expression)) {
        semantic_token_error("Expression branch must contain exactly one expression ", token);
    }
}
