#include "compiler/analyzer/conversion.h"
#include "common/array_type.h"
#include "common/nominal_type.h"
#include "common/tuple_type.h"
#include "common/vector.h"
#include "compiler/analyzer/ownership.h"
#include "compiler/analyzer/reference.h"
#include "compiler/analyzer/tuple_reference.h"
#include "compiler/ast/literal.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/diagnostics.h"
#include "runtime/string_object.h"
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

static _Noreturn void unsupported_explicit_conversion_error(Token token, Type source, Type destination)
{
    const char* source_name = get_data_type_name(source);
    const char* destination_name = get_data_type_name(destination);

    fatal_source_error(token.line, token.column, "Unsupported explicit conversion from %s to %s",
        source_name, destination_name);
}

static size_t get_array_argument_conversion_cost(ASTNode* argument, Type type)
{
    type = get_type_representation(type);

    if (argument->array.fill || argument->array.elements.count != type.array->count) {
        return SIZE_MAX;
    }

    size_t cost = 0;

    for (size_t i = 0; i < argument->array.elements.count && cost != SIZE_MAX; i++) {
        cost = get_argument_conversion_cost(argument->array.elements.data[i], type.array->element_type);
    }

    return cost == SIZE_MAX ? SIZE_MAX : 1;
}

static void apply_tuple_argument_type(ASTNode* argument, Type type)
{
    Type type_base = get_type_representation(type);

    argument->tuple.type_id = type;

    for (size_t i = 0; i < argument->tuple.elements.count; i++) {
        apply_analyzed_argument_type(argument->tuple.elements.data[i], type_base.tuple->elements[i].type);
    }
}

static size_t get_float_literal_conversion_cost(ASTNode* floating, Type destination)
{
    destination = get_type_representation(destination);

    if (destination.kind == TypeF64) {
        return 1;
    }

    if (destination.kind == TypeF32 && floating->float_literal.value <= FLT_MAX) {
        return 1;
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
        bool fits_integer = integer_literal_fits_type(integer->integer_literal.value, negative, destination);
        bool fits_float = integer_literal_fits_float(integer->integer_literal.value, destination);

        return fits_integer || fits_float ? 1 : SIZE_MAX;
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

static size_t get_tuple_argument_conversion_cost(ASTNode* argument, Type type)
{
    type = get_type_representation(type);

    Type source = get_node_representation(argument);
    bool named = source.kind == TypeTuple && source.tuple->count && source.tuple->elements[0].name.length;

    if (named && !tuple_field_names_equal(source.tuple, type.tuple)) {
        return SIZE_MAX;
    }

    if (argument->tuple.elements.count != type.tuple->count) {
        return SIZE_MAX;
    }

    size_t cost = 0;

    for (size_t i = 0; i < type.tuple->count && cost != SIZE_MAX; i++) {
        cost = get_tuple_element_conversion_cost(argument->tuple.elements.data[i], type.tuple->elements[i]);
    }

    return cost == SIZE_MAX ? SIZE_MAX : 1;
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

static void consume_conversion_reference(ASTNode* expression)
{
    ReferenceType reference = get_reference_type(expression);

    if (reference == RefExclusive && expression->type == ASTVariable) {
        transfer_exclusive_reference(expression);
    }
}

void analyze_conversion(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* expression = ast->conversion.expr;

    analyze_node(analyzer, expression);

    Type type = get_node_data_type(expression);
    size_t slots = get_value_slot_count(type);

    consume_owned_value(analyzer, expression);
    copy_tuple_references(analyzer, ast, expression, 0, 0, slots);
    consume_conversion_reference(expression);
}

void analyze_type_conversion(ASTNode* ast, Type destination)
{
    Token token = ast->function_call.token;
    size_t count = count_vector(&ast->function_call.args);

    if (count != 1) {
        semantic_error("Explicit type conversion requires exactly one argument", token);
    }

    ASTNode* expression = ast->function_call.args.data[0];
    Type source = get_node_data_type(expression);
    Type representation = get_type_representation(source);
    Type target = get_type_representation(destination);
    bool nominal_conversion = source.kind == TypeNominal || destination.kind == TypeNominal;
    bool same_base = nominal_conversion && types_equal(representation, target);
    bool supported = same_base || can_explicitly_convert_type(representation.kind, target.kind);
    ReferenceType reference = get_reference_type(expression);

    if (!supported) {
        unsupported_explicit_conversion_error(token, source, destination);
    }

    ReferenceType destination_reference = RefNone;

    if (destination.kind == TypeNominal) {
        destination_reference = destination.nominal->reference;
    }

    if (reference != destination_reference) {
        semantic_error("Explicit type conversion reference does not match its target", token);
    }

    Type referent = get_reference_target_type(source);
    Type reference_target = get_reference_target_type(destination);

    bool matching_reference = destination_reference == RefNone;

    Type underlying = destination;

    if (destination.kind == TypeNominal) {
        underlying = get_type_representation(reference_target);
    }

    if (destination_reference != RefNone && underlying.kind == TypeString) {
        ASTNode* origin = get_reference_origin_from_expression(expression);

        referent = get_node_data_type(origin ? origin : expression);
    }

    if (destination_reference != RefNone) {
        matching_reference = types_equal(referent, reference_target);
    }

    if (!matching_reference) {
        unsupported_explicit_conversion_error(token, source, destination);
    }

    consume_conversion_reference(expression);


    free_type_argument_vector(&ast->function_call.type_args);
    free_string_object(ast->function_call.id);
    free_vector(&ast->function_call.args);
    free_vector(&ast->function_call.reference_origins);

    ast->type = ASTConversion;
    ast->conversion.expr = expression;
    ast->conversion.token = token;
    ast->conversion.type_id = destination;
    ast->conversion.reference_type = destination_reference;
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

void infer_conversion_literal(ASTNode* ast, Type destination)
{
    destination = get_type_representation(destination);

    TypeKind kind = destination.kind;
    size_t count = count_vector(&ast->function_call.args);

    if ((!is_integer_type(kind) && !is_float_type(kind) && kind != TypeChar) || count != 1) {
        return;
    }

    ASTNode* expression = ast->function_call.args.data[0];
    Type source = get_node_representation(expression);

    if (source.kind == TypeUnknown && expression->type == ASTInteger) {
        apply_integer_literal_type(expression, (Type){.kind = TypeU64});
    }
}
