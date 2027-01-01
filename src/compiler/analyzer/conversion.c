#include "compiler/analyzer/conversion.h"
#include "common/array_type.h"
#include "common/nominal_type.h"
#include "common/tuple_type.h"
#include "common/vector.h"
#include "compiler/ast/literal.h"
#include "compiler/ast/match.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/diagnostics.h"
#include <float.h>

static _Noreturn void float_literal_out_of_range_error(Token token, Type type)
{
    const char* type_name = get_data_type_name(type);

    fatal_source_error(token.line, token.column, "Float literal is outside the range of %s", type_name);
}

static _Noreturn void integer_literal_not_representable_error(Token token, Type type)
{
    const char* type_name = get_data_type_name(type);

    fatal_source_error(token.line, token.column, "Integer literal cannot be represented as %s", type_name);
}

static _Noreturn void integer_literal_out_of_range_error(Token token, Type type)
{
    const char* type_name = get_data_type_name(type);

    fatal_source_error(token.line, token.column, "Integer literal is outside the range of %s", type_name);
}

static _Noreturn void negative_unsigned_integer_error(Token token)
{
    fatal_source_error(token.line, token.column, "Negative integer literal cannot have an unsigned type");
}

static size_t get_array_argument_conversion_cost(ASTNode* argument, Type type)
{
    type = get_type_representation(type);

    Type actual = get_node_representation(argument);

    if (actual.kind == TypeArray && actual.array->reference != type.array->reference) {
        return SIZE_MAX;
    }

    if (argument->array.fill || argument->array.elements.count != type.array->count) {
        return SIZE_MAX;
    }

    size_t cost = 0;

    for (size_t i = 0; i < argument->array.elements.count && cost != SIZE_MAX; i++) {
        cost = get_argument_conversion_cost(argument->array.elements.data[i], type.array->element_type);
    }

    return cost == SIZE_MAX ? SIZE_MAX : 1;
}

static void apply_tuple_element_type(ASTNode* argument, const TupleType* tuple, size_t index)
{
    ASTNode* element = argument->tuple.elements.data[index];

    if (element) {
        apply_analyzed_argument_type(element, tuple->elements[index].type);
    }
}

static void apply_tuple_argument_type(ASTNode* argument, Type type)
{
    Type type_base = get_type_representation(type);

    apply_tuple_defaults(argument, type_base.tuple);
    argument->tuple.type_id = type;

    for (size_t i = 0; i < argument->tuple.elements.count; i++) {
        apply_tuple_element_type(argument, type_base.tuple, i);
    }
}

static size_t get_float_literal_conversion_cost(ASTNode* floating, Type destination)
{
    destination = get_type_representation(destination);

    if (destination.kind == TypeF64) {
        return CONTEXTUAL_NUMERIC_LITERAL;
    }

    if (destination.kind == TypeF32 && floating->float_literal.value <= FLT_MAX) {
        return CONTEXTUAL_NUMERIC_LITERAL;
    }

    return SIZE_MAX;
}

static size_t get_scalar_argument_conversion_cost(ASTNode* argument, Type source, Type destination)
{
    Type source_base = get_type_representation(source);
    Type destination_base = get_type_representation(destination);

    bool negative;
    ASTNode* integer = get_integer_literal(argument, &negative);

    if (integer) {
        return get_integer_literal_conversion_cost(integer->integer_literal.value, negative, destination);
    }

    ASTNode* floating = get_float_literal(argument);

    if (floating) {
        return get_float_literal_conversion_cost(floating, destination);
    }

    if (source.kind == TypeNominal || destination.kind == TypeNominal) {
        return SIZE_MAX;
    }

    return get_implicit_conversion_cost(source_base.kind, destination_base.kind);
}

static size_t get_tuple_element_conversion_cost(ASTNode* argument, TupleElement element)
{
    if (get_reference_type(argument) != element.reference) {
        return SIZE_MAX;
    }

    return get_argument_conversion_cost(argument, element.type);
}

static size_t get_tuple_field_cost(ASTNode* argument, const TupleType* tuple, size_t field, size_t* index)
{
    TupleElement element = tuple->elements[field];

    if (!tuple_field_supplied(argument, tuple, field, *index)) {
        return element.default_value ? 0 : SIZE_MAX;
    }

    ASTNode* value = get_tuple_element_expression(argument, *index);
    (*index)++;

    return get_tuple_element_conversion_cost(value, element);
}

static size_t get_tuple_argument_conversion_cost(ASTNode* argument, Type type)
{
    type = get_type_representation(type);

    StringView first = get_tuple_literal_field_name(argument, 0);
    size_t count = argument->tuple.elements.count;

    if (!first.length && count != type.tuple->count) {
        return SIZE_MAX;
    }

    size_t index = 0;
    size_t cost = 0;

    for (size_t i = 0; i < type.tuple->count && cost != SIZE_MAX; i++) {
        cost = get_tuple_field_cost(argument, type.tuple, i, &index);
    }

    return cost == SIZE_MAX || index != count ? SIZE_MAX : 1;
}

static void apply_array_type(ASTNode* ast, Type type)
{
    if (ast->array.fill) {
        return;
    }

    ast->array.type_id = type;
}

static void apply_slice_branch_type(ASTNode* branch, Type type, ReferenceType reference_type)
{
    Type type_base = get_type_representation(type);

    if (!branch || !is_slice_type(type_base.kind)) {
        return;
    }

    if (branch->type == ASTConditional) {
        apply_declared_type(branch, type, reference_type);

        return;
    }

    Vector* statements = &branch->compound.statements;

    if (statements->count) {
        apply_declared_type(statements->data[statements->count - 1], type, reference_type);
    }
}

static void apply_match_slice_type(ASTNode* expression, Type type, ReferenceType reference_type)
{
    for (size_t i = 0; i < expression->match.arms.count; i++) {
        MatchArm* arm = expression->match.arms.data[i];

        apply_slice_branch_type(arm->branch, type, reference_type);
    }
}

static void apply_conditional_declared_type(ASTNode* expression, Type type, ReferenceType reference_type)
{
    apply_literal_type(expression, type);

    expression->conditional.type_id = type;
    expression->conditional.reference_type = reference_type;

    apply_slice_branch_type(expression->conditional.then_branch, type, reference_type);
    apply_slice_branch_type(expression->conditional.else_branch, type, reference_type);
}

static void apply_match_declared_type(ASTNode* expression, Type type, ReferenceType reference_type)
{
    apply_literal_type(expression, type);

    expression->match.type_id = type;
    expression->match.reference_type = reference_type;

    apply_match_slice_type(expression, type, reference_type);
}

static void apply_value_declared_type(ASTNode* expression, Type type, ReferenceType reference_type)
{
    Type type_base = get_type_representation(type);

    if (is_slice_type(type_base.kind)) {
        apply_slice_type(expression, type, reference_type);

        return;
    }

    apply_literal_type(expression, type);
}

void apply_analyzed_argument_type(ASTNode* argument, Type type)
{
    Type type_base = get_type_representation(type);

    apply_literal_type(argument, type);

    if (is_tuple_literal(argument) && type_base.kind == TypeTuple) {
        apply_tuple_argument_type(argument, type);

        return;
    }

    if (argument->type != ASTArray || type_base.kind != TypeArray || argument->array.fill) {
        return;
    }

    for (size_t i = 0; i < argument->array.elements.count; i++) {
        apply_analyzed_argument_type(argument->array.elements.data[i], type_base.array->element_type);
    }
}

void apply_declared_type(ASTNode* expression, Type type, ReferenceType reference_type)
{
    Type type_base = get_type_representation(type);

    if (expression->type == ASTPrefix && expression->prefix.operator.type == TokenKeywordConst) {
        apply_declared_type(expression->prefix.expr, type, reference_type);

        return;
    }

    if (type_base.kind == TypeUnknown) {
        return;
    }

    bool nominal_reference = type.kind == TypeNominal && type.nominal->reference != RefNone;
    bool prefix_reference = expression->type == ASTPrefix && get_reference_type(expression) != RefNone;

    if (nominal_reference && prefix_reference && !is_slice_type(type_base.kind)) {
        expression->prefix.type_id = type;

        return;
    }

    switch (expression->type) {
        case ASTConditional:
            apply_conditional_declared_type(expression, type, reference_type);
            break;
        case ASTFunctionCall:
            expression->function_call.expected_result = type;
            break;
        case ASTMatch:
            apply_match_declared_type(expression, type, reference_type);
            break;
        default:
            apply_value_declared_type(expression, type, reference_type);
            break;
    }
}

bool apply_integer_literal_type(ASTNode* expression, Type type)
{
    Type type_base = get_type_representation(type);

    bool negative;
    ASTNode* literal = get_integer_literal(expression, &negative);

    if (!literal) {
        return false;
    }

    if (negative && is_integer_type(type_base.kind) && !is_signed_integer_type(type_base.kind)) {
        negative_unsigned_integer_error(literal->integer_literal.token);
    }

    bool fits_integer = integer_literal_fits_type(literal->integer_literal.value, negative, type);
    bool fits_float = integer_literal_fits_float(literal->integer_literal.value, type);

    if (is_float_type(type_base.kind) && !fits_float) {
        integer_literal_not_representable_error(literal->integer_literal.token, type);
    }

    if (is_integer_type(type_base.kind) && !fits_integer) {
        integer_literal_out_of_range_error(literal->integer_literal.token, type);
    }

    literal->integer_literal.type_id = type;

    return true;
}

void apply_literal_type(ASTNode* expression, Type type)
{
    Type type_base = get_type_representation(type);
    Type source = get_node_representation(expression);

    if (expression->type == ASTBoolean && source.kind == type_base.kind) {
        expression->boolean_literal.type_id = type;
    }

    if (expression->type == ASTCharacter && source.kind == type_base.kind) {
        expression->character_literal.type_id = type;
    }

    if (expression->type == ASTString && source.kind == type_base.kind) {
        expression->string_literal.type_id = type;
    }

    if (is_tuple_literal(expression) && type_base.kind == TypeTuple) {
        expression->tuple.type_id = type;

        return;
    }

    if (expression->type == ASTArray && is_array_type(type_base.kind)) {
        apply_array_type(expression, type);

        return;
    }

    if (expression->type == ASTPrefix && expression->prefix.operator.type == TokenKeywordConst) {
        apply_literal_type(expression->prefix.expr, type);

        return;
    }

    if (is_integer_type(type_base.kind) || is_float_type(type_base.kind)) {
        apply_integer_literal_type(expression, type);
    }

    expression = get_float_literal(expression);

    if (!expression || !is_float_type(type_base.kind)) {
        return;
    }

    if (type_base.kind == TypeF32 && expression->float_literal.value > FLT_MAX) {
        float_literal_out_of_range_error(expression->float_literal.token, type);
    }

    expression->float_literal.type_id = type;
}

size_t get_argument_conversion_cost(ASTNode* argument, Type type)
{
    Type type_base = get_type_representation(type);
    Type source = get_node_data_type(argument);
    Type source_base = get_type_representation(source);

    if (types_equal(source, type)) {
        return 0;
    }

    if (source.kind == TypeNominal) {
        return SIZE_MAX;
    }

    if (is_tuple_literal(argument) && type_base.kind == TypeTuple) {
        return get_tuple_argument_conversion_cost(argument, type);
    }

    if (argument->type == ASTArray && type_base.kind == TypeArray) {
        return get_array_argument_conversion_cost(argument, type);
    }

    if (source_base.kind == type_base.kind && type.kind != TypeNominal) {
        return SIZE_MAX;
    }

    return get_scalar_argument_conversion_cost(argument, source, type);
}
