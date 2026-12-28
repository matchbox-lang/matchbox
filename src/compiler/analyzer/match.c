#include "compiler/analyzer/match.h"
#include "common/enum_type.h"
#include "common/vector.h"
#include "compiler/analyzer/aggregate_reference.h"
#include "compiler/analyzer/control_flow.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/enum.h"
#include "compiler/analyzer/index.h"
#include "compiler/analyzer/ownership.h"
#include "compiler/analyzer/reference.h"
#include "compiler/analyzer/type.h"
#include "compiler/analyzer/type_declaration.h"
#include "compiler/analyzer/variable.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/control_flow.h"
#include "compiler/ast/match.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/diagnostics.h"

static void update_boolean_match_coverage(ASTNode* pattern, bool* covers_false, bool* covers_true)
{
    if (!pattern) {
        return;
    }

    if (is_match_alternative(pattern)) {
        update_boolean_match_coverage(pattern->binary.left_expr, covers_false, covers_true);
        update_boolean_match_coverage(pattern->binary.right_expr, covers_false, covers_true);

        return;
    }

    if (pattern->type != ASTBoolean) {
        return;
    }

    if (pattern->boolean_literal.value) {
        *covers_true = true;

        return;
    }

    *covers_false = true;
}

static bool match_has_boolean_subject(ASTNode* ast)
{
    if (!ast->match.subject) {
        return true;
    }

    return get_node_representation(ast->match.subject).kind == TypeBool;
}

static bool match_covers_both_booleans(ASTNode* ast)
{
    if (!match_has_boolean_subject(ast)) {
        return false;
    }

    bool covers_false = false;
    bool covers_true = false;
    size_t count = count_vector(&ast->match.arms);

    for (size_t i = 0; i < count; i++) {
        MatchArm* arm = get_vector_at(&ast->match.arms, i);
        ASTNode* pattern = arm->guard ? NULL : arm->pattern;

        update_boolean_match_coverage(pattern, &covers_false, &covers_true);
    }

    return covers_false && covers_true;
}

static bool covers_variant(const Vector* arms, size_t index)
{
    size_t i = 0;
    bool covered = false;

    while (i < arms->count && !covered) {
        const MatchArm* arm = arms->data[i++];
        bool unconditional = arm->pattern && !arm->guard;

        covered = unconditional && arm->pattern->constructor_call.variant == index;
    }

    return covered;
}

static bool match_covers_enum(ASTNode* ast)
{
    Type type = get_node_representation(ast->match.subject);

    if (type.kind != TypeEnum) {
        return false;
    }

    size_t index = 0;

    while (index < type.enumeration->count && covers_variant(&ast->match.arms, index)) {
        index++;
    }

    return index == type.enumeration->count;
}

static bool match_is_exhaustive(ASTNode* ast)
{
    return match_has_wildcard(ast) || match_covers_both_booleans(ast) || match_covers_enum(ast);
}

static void merge_match_branch_type(ASTNode* ast, Type branch_type, Type* result_type)
{
    Type branch_type_base = get_type_representation(branch_type);

    if (branch_type_base.kind == TypeVoid) {
        semantic_token_error("Match expression arm must produce a value ", ast->match.token);
    }

    if (result_type->kind == TypeUnknown) {
        *result_type = branch_type;

        return;
    }

    if (!types_equal(*result_type, branch_type)) {
        semantic_token_error("Match expression arms have incompatible types ", ast->match.token);
    }
}

static void analyze_match_pattern_node(Analyzer* analyzer, ASTNode* ast, ASTNode* pattern)
{
    if (is_match_alternative(pattern)) {
        analyze_match_pattern_node(analyzer, ast, pattern->binary.left_expr);
        analyze_match_pattern_node(analyzer, ast, pattern->binary.right_expr);

        return;
    }

    analyze_node(analyzer, pattern);
    Type expected = ast->match.subject ? get_node_data_type(ast->match.subject) : (Type){.kind = TypeBool};
    Type expected_base = get_type_representation(expected);

    apply_literal_type(pattern, expected);

    if (expected_base.kind == TypeString) {
        semantic_token_error("String match patterns are not supported ", ast->match.token);
    }

    Type pattern_type = get_node_data_type(pattern);

    if (!types_equal(pattern_type, expected)) {
        semantic_token_error("Match pattern type does not match subject ", ast->match.token);
    }
}

static void analyze_match_pattern(Analyzer* analyzer, ASTNode* ast, MatchArm* arm)
{
    if (!arm->pattern || arm->pattern->type == ASTEnumValue) {
        return;
    }

    analyze_match_pattern_node(analyzer, ast, arm->pattern);
}

static void restore_match_continuation(Analyzer* analyzer, Vector* continuation_nodes, size_t continuation_start)
{
    analyzer->current_nodes = continuation_nodes;
    analyzer->next_node = continuation_start;
}

static void merge_match_result(Analyzer* analyzer, ASTNode* ast, ASTNode* branch, Type branch_type, Type* result_type)
{
    if (!ast->match.expression) {
        return;
    }

    bool first = result_type->kind == TypeUnknown;
    bool has_expected_type = ast->match.type_id.kind != TypeUnknown && ast->match.type_id.kind != TypeVoid;
    ASTNode* result = get_branch_result(branch);
    
    merge_branch_reference(analyzer, ast, result, first, has_expected_type, ast->match.token);
    merge_match_branch_type(ast, branch_type, result_type);
}

static void adjust_payload_access(MatchArm* arm, int change)
{
    if (!arm->binding || !arm->binding->binding.references_payload) {
        return;
    }

    ASTNode* binding = arm->binding;
    adjust_reference_origin_counts(&binding->binding.reference_origins, binding->binding.reference_type, change);
}

static void analyze_match_guard(Analyzer* analyzer, MatchArm* arm, Vector* fallthrough_states)
{
    if (!arm->guard) {
        return;
    }

    adjust_payload_access(arm, 1);
    analyze_node(analyzer, arm->guard);
    adjust_payload_access(arm, -1);

    if (get_node_representation(arm->guard).kind != TypeBool) {
        semantic_error("Match guard requires a bool operand", arm->guard_token);
    }

    Vector guard_states;

    copy_ownership_states(&guard_states, fallthrough_states);
    update_ownership_states(analyzer, &guard_states);

    if (arm->pattern) {
        merge_ownership_states(analyzer, fallthrough_states, &guard_states);
        update_ownership_states(analyzer, fallthrough_states);
        apply_ownership_states(analyzer, &guard_states);
    } else {
        update_ownership_states(analyzer, fallthrough_states);
    }

    release_references_dead_on_branch(analyzer, &guard_states, arm->branch, arm->binding);
    free_ownership_states(&guard_states);
}

static void copy_payload_references(Analyzer* analyzer, ASTNode* binding, ASTNode* subject, ValueMember member)
{
    size_t leaves = count_member_leaves(member);
    copy_aggregate_references(analyzer, binding, subject, member.leaf_offset, 0, leaves);
    const Vector* references = get_aggregate_references(analyzer, binding);

    for (size_t i = 0; member.reference != RefNone && i < references->count; i++) {
        const AggregateReference* access = references->data[i];
        add_reference_origin(&binding->binding.reference_origins, access->origin);
    }
}

static void bind_payload_reference(Analyzer* analyzer, ASTNode* subject, ASTNode* binding)
{
    Token token = binding->binding.token;
    ReferenceType requested = binding->binding.reference_type;

    if (!is_identifier(subject)) {
        semantic_error("Payload references require an enum binding", token);
    }

    ASTNode* owner = subject->identifier.symbol;
    ReferenceType reference = get_reference_type(owner);

    if (requested == RefExclusive && reference == RefShared) {
        semantic_error("Cannot take exclusive access to a payload through a shared reference", token);
    }

    if (requested == RefExclusive) {
        validate_writable_projection(subject);
    }

    validate_constant_mutation(owner, requested, subject->identifier.token);
    validate_constant_reference(analyzer, owner, token);
    validate_reference_binding_access(owner, requested, token);

    Vector* origins = &binding->binding.reference_origins;

    if (reference != RefNone) {
        Vector* sources = get_reference_origins_from_expression(subject);
        merge_reference_origins(origins, sources);
    }

    add_reference_origin(origins, owner);
    mark_address_taken(owner);
}

static void resolve_payload_binding(Analyzer* analyzer, ASTNode* subject, ASTNode* binding, ValueMember member)
{
    Type* declared = &binding->binding.type_id;
    ReferenceType* reference = &binding->binding.reference_type;
    bool inferred = declared->kind == TypeUnknown;

    if (!inferred) {
        resolve_named_type(analyzer, declared, reference);
        resolve_type(analyzer, declared);
    }

    if (binding->binding.binding_type != BindingMutable) {
        return;
    }

    bool temporary = !is_identifier(subject) && !is_index(subject);

    if (inferred && temporary) {
        return;
    }

    if (inferred) {
        *reference = RefExclusive;
    }

    if (*reference != RefExclusive) {
        semantic_error("Variable payload binding requires an exclusive reference", binding->binding.token);
    }

    Type type = get_type_representation(member.type);

    if (type.kind == TypeString || is_slice_type(type.kind)) {
        semantic_error("Variable payload binding cannot rebind a string or slice", binding->binding.token);
    }
}

static void bind_payload(Analyzer* analyzer, ASTNode* subject, MatchArm* arm, Type type)
{
    ASTNode* binding = arm->binding;
    size_t index = arm->pattern->constructor_call.variant;
    ValueMember member = type.enumeration->variants[index].payload;
    Type* declared = &binding->binding.type_id;

    resolve_payload_binding(analyzer, subject, binding, member);

    bool by_reference = binding->binding.reference_type != RefNone && member.reference == RefNone;
    binding->binding.references_payload = by_reference;
    bool string_slice = declared->kind == TypeStringSlice && member.type.kind == TypeString;
    Type expected = by_reference && string_slice ? *declared : member.type;

    if (declared->kind != TypeUnknown && !types_equal(*declared, expected)) {
        semantic_error("Binding type does not match variant payload", binding->binding.token);
    }

    *declared = expected;
    copy_payload_references(analyzer, binding, subject, member);

    if (by_reference) {
        bind_payload_reference(analyzer, subject, binding);

        return;
    }

    ReferenceType requested = binding->binding.reference_type;

    if (requested != RefNone && requested != member.reference) {
        semantic_error("Binding reference does not match variant payload", binding->binding.token);
    }

    binding->binding.reference_type = member.reference;
}

static void analyze_match_binding(Analyzer* analyzer, ASTNode* subject, MatchArm* arm)
{
    ASTNode* binding = arm->binding;

    if (!binding) {
        return;
    }

    Type type = get_node_data_type(subject);
    Type representation = get_type_representation(type);

    if (match_binds_payload(arm)) {
        bind_payload(analyzer, subject, arm, representation);

        return;
    }

    binding->binding.type_id = type;

    if (is_inline_aggregate(representation.kind)) {
        record_escaping_allocation(analyzer, subject);
    }
}

static void activate_payload(Analyzer* analyzer, ASTNode* subject, MatchArm* arm)
{
    ASTNode* binding = arm->binding;

    if (!match_binds_payload(arm)) {
        return;
    }

    if (binding->binding.references_payload) {
        adjust_payload_access(arm, 1);
        binding->binding.reference_access_active = true;

        return;
    }

    consume_enum_payload(analyzer, subject, binding);

    if (has_value_references(analyzer, binding)) {
        establish_reference_access(analyzer, binding, subject);
    }
}

static void analyze_match_arm(Analyzer* analyzer, ASTNode* ast, MatchArm* arm, Vector* continuation_nodes,
    size_t continuation_start, Type* result_type, Vector* fallthrough_states)
{
    restore_match_continuation(analyzer, continuation_nodes, continuation_start);
    analyze_match_pattern(analyzer, ast, arm);
    analyze_match_binding(analyzer, ast->match.subject, arm);

    Scope* previous_scope = enter_branch_scope(analyzer, arm->branch, arm->binding);

    analyze_match_guard(analyzer, arm, fallthrough_states);
    activate_payload(analyzer, ast->match.subject, arm);

    Type branch_type = analyze_branch_contents(analyzer, arm->branch, ast->match.type_id, ast->match.expression);

    if (arm->binding && arm->binding->binding.reference_access_active) {
        release_reference_access(analyzer, arm->binding);
    }

    analyzer->current_scope = previous_scope;

    if (arm->binding && contains_vector_item(&analyzer->escaping_allocations, arm->binding)) {
        record_escaping_allocation(analyzer, ast->match.subject);
    }

    merge_match_result(analyzer, ast, arm->branch, branch_type, result_type);
}

static void analyze_match_arm_ownership(Analyzer* analyzer, ASTNode* ast, MatchArm* arm,
    Vector* continuation_nodes, size_t continuation_start, Type* result_type,
    Vector* initial_states, Vector* merged_states, bool* merged_initialized)
{
    Vector states;
    copy_ownership_states(&states, initial_states);
    apply_ownership_states(analyzer, &states);

    if (!arm->guard) {
        release_references_dead_on_branch(analyzer, &states, arm->branch, arm->binding);
    }

    analyze_match_arm(analyzer, ast, arm, continuation_nodes, continuation_start, result_type, initial_states);
    update_ownership_states(analyzer, &states);
    merge_ownership_outcome(analyzer, merged_states, &states, merged_initialized);
    free_ownership_states(&states);
}

static void prepare_match_arm(Analyzer* analyzer, ASTNode* ast, MatchArm* arm, bool last)
{
    prepare_enum_pattern(analyzer, ast, arm);

    if (!arm->pattern && !arm->guard && !last) {
        semantic_error("Catch-all match arm must be last", ast->match.token);
    }
}

static void analyze_match_arms(Analyzer* analyzer, ASTNode* ast, Vector* continuation_nodes, size_t continuation_start,
    Type* result_type, Vector* initial_states, Vector* merged_states, bool* merged_initialized)
{
    size_t count = count_vector(&ast->match.arms);

    for (size_t i = 0; i < count; i++) {
        MatchArm* arm = get_vector_at(&ast->match.arms, i);
        prepare_match_arm(analyzer, ast, arm, i + 1 == count);
        analyze_match_arm_ownership(analyzer, ast, arm, continuation_nodes, continuation_start, result_type,
            initial_states, merged_states, merged_initialized);
    }
}

static void analyze_match_subject(Analyzer* analyzer, ASTNode* ast)
{
    if (!ast->match.subject) {
        return;
    }

    analyze_node(analyzer, ast->match.subject);
}

static void finalize_match_type(ASTNode* ast, Type result_type)
{
    if (!ast->match.expression) {
        ast->match.type_id = (Type){.kind = TypeVoid};

        return;
    }

    if (!match_is_exhaustive(ast)) {
        semantic_token_error("Match expression must be exhaustive ", ast->match.token);
    }

    ast->match.type_id = result_type;
}

static void finalize_match_ownership(Analyzer* analyzer, ASTNode* ast, Vector* initial_states,
    Vector* merged_states, bool* merged_initialized)
{
    if (!match_is_exhaustive(ast)) {
        merge_ownership_outcome(analyzer, merged_states, initial_states, merged_initialized);
    }

    apply_ownership_states(analyzer, merged_states);
    free_ownership_states(merged_states);
    free_ownership_states(initial_states);
}

static void validate_match_expression(ASTNode* ast)
{
    if (!ast->match.expression) {
        return;
    }

    size_t count = count_vector(&ast->match.arms);

    for (size_t i = 0; i < count; i++) {
        MatchArm* arm = get_vector_at(&ast->match.arms, i);
        validate_expression_branch(arm->branch, ast->match.token);
    }
}

void analyze_match(Analyzer* analyzer, ASTNode* ast)
{
    Vector* continuation_nodes = analyzer->current_nodes;
    size_t continuation_start = analyzer->next_node;
    Type result_type = (Type){.kind = TypeUnknown};
    Vector initial_states;
    Vector merged_states;
    bool merged_initialized = false;

    validate_match_expression(ast);
    analyze_match_subject(analyzer, ast);
    capture_ownership_states(analyzer, &initial_states, analyzer->current_scope);
    analyze_match_arms(analyzer, ast, continuation_nodes, continuation_start, &result_type,
        &initial_states, &merged_states, &merged_initialized);
    restore_match_continuation(analyzer, continuation_nodes, continuation_start);
    finalize_match_ownership(analyzer, ast, &initial_states, &merged_states, &merged_initialized);
    finalize_match_type(ast, result_type);
}
