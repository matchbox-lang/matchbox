#include "compiler/analyzer/index.h"
#include "common/array_type.h"
#include "common/tuple_type.h"
#include "compiler/analyzer/aggregate.h"
#include "compiler/analyzer/aggregate_reference.h"
#include "compiler/analyzer/array.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/expression.h"
#include "compiler/analyzer/ownership.h"
#include "compiler/analyzer/tuple.h"
#include "compiler/analyzer/validation.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/literal.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/constant.h"
#include "compiler/diagnostics.h"
#include <stdint.h>

static Type get_index_literal_type(ASTNode* expression)
{
    if (expression->type == ASTPrefix && expression->prefix.operator.type == TokenKeywordConst) {
        return get_index_literal_type(expression->prefix.expr);
    }

    bool negative;

    get_integer_literal(expression, &negative);

    if (negative) {
        return (Type){.kind = TypeI64};
    }

    return (Type){.kind = TypeUsize};
}

static void analyze_index_source(Analyzer* analyzer, ASTNode* ast)
{
    bool previous = analyzer->aggregate_projection;

    analyzer->aggregate_projection = ast->type == ASTIdentifier || ast->type == ASTIndex;
    analyze_node(analyzer, ast);
    analyzer->aggregate_projection = previous;

    Type type = get_node_data_type(ast);
    Type type_base = get_type_representation(type);

    if (ast->type == ASTIndex && is_array_type(type_base.kind)) {
        validate_aggregate_projection(ast);
    }
}

static bool is_compatible_index(ASTNode* ast, Type type, ASTNode* constant_expression)
{
    type = get_type_representation(type);

    if (ast->index.constant || can_implicitly_widen_integer(type.kind, TypeUsize)) {
        return true;
    }

    return is_integer_type(type.kind) && constant_expression;
}

static void track_index_read(ASTNode* ast)
{
    Type type = get_node_representation(ast);
    Type source = get_node_representation(ast->index.target);
    bool scalar = is_integer_type(type.kind) || is_float_type(type.kind);
    bool leaf = scalar || type.kind == TypeBool || type.kind == TypeChar || type.kind == TypeString;
    bool reads_leaf = leaf && is_aggregate_type(source.kind);

    if (reads_leaf && get_reference_type(ast) == RefNone) {
        ASTNode* binding = get_root_binding(ast);

        track_non_escaping_member_read(binding);
    }
}

static bool has_transparent_contiguous_field(Type type)
{
    if (type.kind != TypeTuple || !type.tuple->transparent) {
        return false;
    }

    Type field = get_type_representation(type.tuple->transparent->type);

    return is_contiguous_type(field.kind);
}

static void resolve_tuple_field(Analyzer* analyzer, ASTNode* ast)
{
    Type type = get_node_representation(ast->index.target);

    if (ast->index.bracket_access && has_transparent_contiguous_field(type)) {
        forward_field(analyzer, ast->index.target, ast->index.token);

        return;
    }

    if (!ast->index.field_name.length) {
        return;
    }

    if (type.kind != TypeTuple) {
        semantic_error("Field access requires a named tuple", ast->index.token);
    }

    size_t index = find_tuple_field(type.tuple, ast->index.field_name);

    if (index == type.tuple->count && forward_field(analyzer, ast->index.target, ast->index.token)) {
        resolve_tuple_field(analyzer, ast);

        return;
    }

    if (index == type.tuple->count) {
        semantic_token_error("Unknown tuple field ", ast->index.token);
    }

    ast->index.index->integer_literal.value = index;
}

static void analyze_index_access(Analyzer* analyzer, ASTNode* ast)
{
    Type literal_type = get_index_literal_type(ast->index.index);
    bool previous = analyzer->aggregate_projection;
    analyzer->aggregate_projection = false;

    analyze_index_source(analyzer, ast->index.target);
    resolve_tuple_field(analyzer, ast);
    apply_literal_type(ast->index.index, literal_type);
    analyze_node(analyzer, ast->index.index);

    analyzer->aggregate_projection = previous;

    Type source_type = get_node_data_type(ast->index.target);
    Type source_base = get_type_representation(source_type);
    Type index_type = get_node_data_type(ast->index.index);
    Type index_base = get_type_representation(index_type);
    uint64_t value = 0;
    ast->index.constant = evaluate_integer_constant(ast->index.index, &value);
    ASTNode* constant_expression = get_index_constant_expression(ast->index.index);
    bool compatible = is_compatible_index(ast, index_type, constant_expression);
    bool negative = is_signed_integer_type(index_base.kind) && (int64_t)value < 0;

    if (source_base.kind == TypeTuple) {
        analyze_tuple_index(analyzer, ast, source_type, value);

        return;
    }

    if (!is_contiguous_type(source_base.kind)) {
        const char* name = get_data_type_name(source_base);
        Token token = ast->index.token;

        fatal_source_error(token.line, token.column, "Type %s does not support indexing", name);
    }

    if (!compatible || get_reference_type(ast->index.index) != RefNone) {
        const char* name = get_data_type_name(source_type);
        Token token = ast->index.token;

        fatal_source_error(token.line, token.column, "Type %s requires a usize index", name);
    }

    const ArrayType* info = source_base.array;
    ast->index.type_id = info->element_type;

    bool slice = is_slice_type(source_base.kind);

    if (slice) {
        ast->index.constant = false;
    }

    bool outside = negative || value >= info->count;

    if (ast->index.constant && outside) {
        semantic_error("Array index is out of bounds", ast->index.token);
    }

    ast->index.position = ast->index.constant ? (size_t)value : 0;

    bool direct = info->reference != RefNone;

    if (direct || has_reference_members(info->element_type)) {
        ValueMember member = get_array_element(info, ast->index.position);

        analyze_index_member(analyzer, ast, member);
    }
}

static void validate_index_mutation(ASTNode* ast)
{
    validate_writable_projection(ast);

    Type source = get_node_representation(ast->index.target);

    if (source.kind == TypeStringSlice) {
        semantic_error("Cannot mutate string slice contents", ast->index.token);
    }

    ASTNode* target = ast->index.target;

    while (target->type == ASTIndex) {
        target = target->index.target;
    }

    if (target->type != ASTIdentifier) {
        semantic_error("Indexed assignment requires a binding", ast->index.token);
    }

    ASTNode* owner = target->identifier.symbol;
    Token binding = target->identifier.token;
    binding.line = ast->index.token.line;
    binding.column = ast->index.token.column;

    if (is_binding_node(owner) && owner->binding.binding_type == BindingConstant) {
        semantic_token_error("Cannot mutate constant ", binding);
    }

    Type owner_type = get_node_representation(owner);

    if (owner_type.kind == TypeTuple) {
        mark_address_taken(owner);
    }
}

static void validate_index_assignment_operator(ASTNode* ast)
{
    if (ast->index.operator.type == TokenEqual) {
        return;
    }

    Token operator = ast->index.operator;
    operator.type = get_assignment_binary_token(operator.type);
    Type right = get_node_data_type(ast->index.value);
    Type operand_type;
    Type result = analyze_binary_operand_types(operator, ast->index.type_id, right, &operand_type);

    if (!types_equal(result, ast->index.type_id)) {
        semantic_error("Compound element assignment cannot change element type", operator);
    }
}

static bool is_referenced_projection(const ASTNode* target)
{
    while (is_index(target) && get_reference_type(target) == RefNone) {
        target = target->index.target;
    }

    return get_reference_type(target) != RefNone;
}

static void validate_index_replacement(const ASTNode* ast, Type source)
{
    bool reference_field = is_aggregate_type(source.kind) && get_reference_type(ast) != RefNone;
    bool rebinds_reference = reference_field && ast->index.operator.type == TokenEqual;

    if (rebinds_reference || !is_referenced_projection(ast)) {
        return;
    }

    Type type = get_type_representation(ast->index.type_id);
    bool inline_array = source.kind != TypeTuple && is_array_type(type.kind);

    if (inline_array) {
        type = get_array_leaf_type(type);
    }

    validate_reference_replacement(type, ast->index.operator, false);
}

void analyze_index(Analyzer* analyzer, ASTNode* ast)
{
    analyze_index_access(analyzer, ast);
    track_index_read(ast);
}

static void validate_reference_index(ASTNode* ast)
{
    if (!ast->index.constant || get_reference_type(ast->index.target) != RefNone) {
        semantic_error("Changing reference origins requires a constant index into owned storage", ast->index.token);
    }
}

static void validate_reference_destination(ASTNode* ast)
{
    while (is_index(ast)) {
        validate_reference_index(ast);
        ast = ast->index.target;
    }
}

static void update_index_references(Analyzer* analyzer, ASTNode* ast)
{
    if (ast->index.operator.type != TokenEqual) {
        return;
    }

    ASTNode* owner = get_root_binding(ast->index.target);
    const Vector* replacement = get_aggregate_references(analyzer, ast->index.value);
    const Vector* previous = get_aggregate_references(analyzer, ast);

    bool tracked = previous->count || replacement->count;

    if (!tracked && get_reference_type(ast) == RefNone) {
        return;
    }

    if (!is_binding_node(owner) || get_reference_type(owner) != RefNone) {
        semantic_error("Cannot change reference origins through a reference", ast->index.token);
    }

    validate_reference_destination(ast);

    size_t offset = get_ownership_binding_offset(ast);
    ValueMember member = {ast->index.type_id, get_reference_type(ast), offset};
    size_t leaves = count_member_leaves(member);

    remove_aggregate_references(analyzer, owner, offset, leaves);
    collect_member_references(analyzer, owner, ast->index.value, member, owner->binding.token);

    if (owner->binding.reference_access_active) {
        activate_aggregate_region_access(analyzer, owner, offset, leaves);

        return;
    }

    activate_merged_aggregate_access(analyzer, owner);
}

static void analyze_index_value(Analyzer* analyzer, ASTNode* ast, bool analyzed)
{
    Type type = ast->index.type_id;
    ReferenceType reference = get_reference_type(ast);
    bool compound = ast->index.operator.type != TokenEqual;

    if (compound && reference == RefShared) {
        semantic_error("Cannot mutate through a shared reference", ast->index.token);
    }

    if (compound) {
        reference = RefNone;
    }

    if (analyzed) {
        apply_literal_type(ast->index.value, type);
    } else {
        analyze_node_as(analyzer, ast->index.value, type, reference);
    }

    if (compound) {
        forward_operand(analyzer, ast->index.value, ast->index.token, type);
    }

    Type actual = get_node_data_type(ast->index.value);
    bool same_reference = get_reference_type(ast->index.value) == reference;
    bool compatible = can_assign_type(actual, type, reference, reference);

    if (!same_reference || !compatible) {
        semantic_error("Element assignment type does not match", ast->index.token);
    }

    consume_owned_value(analyzer, ast->index.value);
    update_index_references(analyzer, ast);
}

static void finish_index_assignment(Analyzer* analyzer, ASTNode* ast, bool analyzed)
{
    validate_index_mutation(ast);
    Type source = get_node_representation(ast->index.target);

    bool member = source.kind == TypeTuple || get_reference_type(ast) != RefNone;

    if (member || has_reference_members(source)) {
        analyze_index_value(analyzer, ast, analyzed);
    } else {
        bool simple_assignment = ast->index.operator.type == TokenEqual;

        analyze_array_element(analyzer, ast->index.value, ast->index.type_id, ast->index.token, simple_assignment);
    }

    if (ast->index.constant && !is_slice_type(source.kind)) {
        restore_aggregate_element(ast);
    }

    validate_index_assignment_operator(ast);
    validate_index_replacement(ast, source);
}

void analyze_index_assignment(Analyzer* analyzer, ASTNode* ast)
{
    analyze_index_access(analyzer, ast);
    finish_index_assignment(analyzer, ast, false);
}

void analyze_index_member(Analyzer* analyzer, ASTNode* ast, ValueMember element)
{
    Type element_base = get_type_representation(element.type);
    bool aggregate = is_aggregate_type(element_base.kind);
    bool projection = analyzer->aggregate_projection && ast->index.constant;
    bool nested = projection && element.reference == RefNone;

    if (!nested || !aggregate) {
        validate_aggregate_projection(ast);
    }

    size_t leaves = count_member_leaves(element);

    if (ast->index.constant) {
        copy_aggregate_references(analyzer, ast, ast->index.target, element.leaf_offset, 0, leaves);
    } else {
        copy_array_item_references(analyzer, ast, ast->index.target, leaves);
    }

    const Vector* references = get_aggregate_references(analyzer, ast);

    if (element.reference != RefNone && !references->count) {
        Vector* origins = get_reference_origins_from_expression(ast->index.target);

        merge_reference_origins(&ast->index.reference_origins, origins);
    }

    for (size_t i = 0; element.reference != RefNone && i < references->count; i++) {
        AggregateReference* access = references->data[i];

        add_reference_origin(&ast->index.reference_origins, access->origin);
    }
}

bool forward_compound_assignment(Analyzer* analyzer, ASTNode* ast)
{
    Type left = get_node_data_type(ast->assignment.symbol);
    Type right = get_node_data_type(ast->assignment.expr);
    Token operator = ast->assignment.operator;
    Token binary = operator;
    binary.type = get_assignment_binary_token(operator.type);

    if (types_equal(left, right) && supports_binary(binary, left, right)) {
        return false;
    }

    ASTNode* symbol = ast->assignment.symbol;
    Token token = ast->assignment.token;
    ASTNode* value = ast->assignment.expr;
    ASTNode* target = create_identifier_node(token);
    target->identifier.symbol = symbol;
    target->identifier.scope = analyzer->current_scope;
    target->identifier.static_field = ast->assignment.static_field;

    replace_ast_node(ast, target);
    forward_field(analyzer, ast, token);
    forward_operand(analyzer, ast, token, right);

    ast->type = ASTIndexAssignment;
    ast->index.value = value;
    ast->index.operator = operator;
    
    finish_index_assignment(analyzer, ast, true);

    return true;
}

bool forward_field(Analyzer* analyzer, ASTNode* ast, Token token)
{
    Type type = get_node_data_type(ast);
    Type base = get_type_representation(type);

    if (base.kind != TypeTuple || !base.tuple->transparent) {
        return false;
    }

    const TupleType* tuple = base.tuple;
    size_t position = tuple->transparent - tuple->elements;

    wrap_tuple_index(ast, token, position);
    copy_aggregate_references(analyzer, ast->index.target, ast, 0, 0, tuple->leaf_count);
    clear_aggregate_references(analyzer, ast);
    analyze_tuple_index(analyzer, ast, type, position);
    track_index_read(ast);

    return true;
}

Type forward_operand(Analyzer* analyzer, ASTNode* ast, Token token, Type expected)
{
    Type type = get_node_data_type(ast);

    if (type.kind != TypeTuple && type.kind != TypeNominal) {
        return type;
    }

    while (!types_equal(type, expected) && forward_field(analyzer, ast, token)) {
        type = get_node_data_type(ast);
    }

    return type;
}

static void validate_projection_step(const ASTNode* ast)
{
    Type type = get_node_representation(ast->index.target);

    if (get_reference_type(ast->index.target) == RefShared) {
        semantic_error("Cannot mutate through shared access", ast->index.token);
    }

    if (type.kind == TypeTuple && type.tuple->elements[ast->index.position].readonly) {
        semantic_error("Cannot mutate readonly field", ast->index.token);
    }
}

void validate_writable_projection(const ASTNode* ast)
{
    while (ast->type == ASTIndex || ast->type == ASTIndexAssignment) {
        validate_projection_step(ast);
        ast = ast->index.target;
    }

    if (!is_identifier(ast)) {
        return;
    }

    ASTNode* symbol = ast->identifier.symbol;

    if (*get_shared_access_count(symbol)) {
        semantic_error("Cannot mutate while shared access is active", ast->identifier.token);
    }

    if (is_binding_node(symbol) && symbol->binding.binding_type == BindingReadonly) {
        semantic_error("Cannot mutate readonly field", ast->identifier.token);
    }
}
