#include "compiler/analyzer/aggregate.h"
#include "common/nominal_type.h"
#include "common/slice.h"
#include "compiler/analyzer/aggregate_reference.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/expression.h"
#include "compiler/analyzer/ownership.h"
#include "compiler/analyzer/reference.h"
#include "compiler/analyzer/slice.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/diagnostics.h"

static bool matches_nominal_reference(ASTNode* ast, Type actual, Type expected)
{
    if (expected.kind != TypeNominal || expected.nominal->reference == RefNone) {
        return false;
    }

    if (ast->type != ASTPrefix || get_reference_type(ast) == RefNone) {
        return false;
    }

    Type target = get_reference_target_type(expected);

    return types_equal(actual, target);
}

static void convert_member_initializer(Analyzer* analyzer, ASTNode* ast, Type expected, ReferenceType reference)
{
    Type actual = get_node_data_type(ast);

    if (types_equal(actual, expected) || expected.kind == TypeUnknown) {
        return;
    }

    Type base = get_type_representation(expected);

    if (is_slice_type(base.kind) && can_slice_type(actual, expected)) {
        apply_slice_type(ast, expected, reference);
        analyze_slice_argument(analyzer, ast);

        return;
    }

    if (matches_nominal_reference(ast, actual, expected)) {
        apply_declared_type(ast, expected, reference);

        return;
    }

    size_t cost = get_argument_conversion_cost(ast, expected);

    if (cost != SIZE_MAX) {
        apply_analyzed_argument_type(ast, expected);
    }
}

static void prepare_member_initializer(Analyzer* analyzer, ASTNode* ast, Type expected, ReferenceType reference,
    MemberAnalysis analysis)
{
    if (analysis == MemberCompoundOperand) {
        analyze_compound_operand(analyzer, ast, expected, reference);

        return;
    }

    if (analysis == MemberUnanalyzed) {
        apply_declared_type(ast, expected, reference);
        analyze_node(analyzer, ast);

        return;
    }

    convert_member_initializer(analyzer, ast, expected, reference);
}

static ValueMember resolve_member_type(ASTNode* ast, Type expected, ReferenceType reference, Token token,
    MemberAnalysis analysis)
{
    ValueMember member = {0};
    member.type = get_node_data_type(ast);
    member.reference = get_reference_type(ast);
    bool compatible = can_assign_type(member.type, expected, RefNone, RefNone);

    if (member.type.kind == TypeVoid || member.type.kind == TypeUnknown) {
        semantic_error("Invalid initializer type", token);
    }

    bool accepts_operand_type = analysis == MemberCompoundOperand;
    bool mismatch = (!compatible && !accepts_operand_type) || member.reference != reference;

    if (expected.kind != TypeUnknown && mismatch) {
        semantic_error("Initializer type does not match the declared type", token);
    }

    if (expected.kind != TypeUnknown && compatible) {
        member.type = expected;
    }

    return member;
}

static void consume_member_initializer(Analyzer* analyzer, ASTNode* ast, Type type)
{
    type = get_type_representation(type);

    if (is_array_type(type.kind)) {
        consume_transferred_value(analyzer, ast);
    } else {
        consume_owned_value(analyzer, ast);
    }
}

ValueMember analyze_member_initializer(Analyzer* analyzer, ASTNode* ast, Type expected, ReferenceType reference,
    Token token, MemberAnalysis analysis)
{
    prepare_member_initializer(analyzer, ast, expected, reference, analysis);

    ValueMember member = resolve_member_type(ast, expected, reference, token, analysis);

    if (analysis != MemberMoved) {
        consume_member_initializer(analyzer, ast, member.type);
    }

    return member;
}

static bool member_references_conflict(const AggregateReference* previous, AggregateReference access)
{
    bool exclusive = previous->reference == RefExclusive || access.reference == RefExclusive;

    return previous->origin == access.origin && exclusive;
}

static void validate_member_reference(const Vector* references, size_t count, AggregateReference access, Token token)
{
    size_t index = 0;

    while (index < count && !member_references_conflict(references->data[index], access)) {
        index++;
    }

    if (index < count) {
        semantic_error("Conflicting references in initializer", token);
    }
}

static bool has_checked_references(const ASTNode* value)
{
    switch (value->type) {
        case ASTConditional:
        case ASTIdentifier:
        case ASTMatch:
        case ASTEnumValue:
        case ASTTuple:
            return true;
        case ASTConstructorCall:
            return has_checked_references(value->constructor_call.expr);
        case ASTIndex:
            return has_checked_references(value->index.target);
        default:
            return false;
    }
}

static void validate_carried_reference(const Vector* previous, AggregateReference access, size_t leaves, Token token)
{
    if (!aggregate_reference_in_range(&access, 0, leaves)) {
        return;
    }

    validate_member_reference(previous, previous->count, access, token);
}

static bool collect_carried_references(Analyzer* analyzer, ASTNode* owner, ASTNode* expression,
    ValueMember member, Token token)
{
    const Vector* carried = get_aggregate_references(analyzer, expression);

    if (!carried->count) {
        return false;
    }

    const Vector* previous = get_aggregate_references(analyzer, owner);
    size_t leaves = count_member_leaves(member);

    validate_aggregate_references(analyzer, expression, token);

    for (size_t i = 0; i < carried->count; i++) {
        AggregateReference access = *(AggregateReference*)carried->data[i];
        validate_carried_reference(previous, access, leaves, token);
    }

    copy_aggregate_references(analyzer, owner, expression, 0, member.leaf_offset, leaves);

    return true;
}

static void collect_direct_references(Analyzer* analyzer, ASTNode* owner, ASTNode* expression, ValueMember member,
    Token token)
{
    Vector* origins = get_reference_origins_from_expression(expression);

    for (size_t i = 0; i < origins->count; i++) {
        AggregateReference access = {origins->data[i], member.reference, member.leaf_offset, SIZE_MAX};
        const Vector* previous = get_aggregate_references(analyzer, owner);

        validate_member_reference(previous, previous->count, access, token);
        add_aggregate_reference(analyzer, owner, access);
    }
}

void collect_member_references(Analyzer* analyzer, ASTNode* owner, ASTNode* expression, ValueMember member,
    Token token)
{
    if (member.reference == RefExclusive) {
        consume_exclusive_reference(analyzer, expression);
    }

    bool carried = collect_carried_references(analyzer, owner, expression, member, token);

    if (carried || member.reference == RefNone) {
        return;
    }

    collect_direct_references(analyzer, owner, expression, member, token);
}

void validate_aggregate_references(Analyzer* analyzer, ASTNode* value, Token token)
{
    if (has_checked_references(value)) {
        return;
    }

    const Vector* references = get_aggregate_references(analyzer, value);

    for (size_t i = 0; i < references->count; i++) {
        AggregateReference access = *(AggregateReference*)references->data[i];

        validate_member_reference(references, i, access, token);
    }
}
