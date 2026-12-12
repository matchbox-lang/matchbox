#include "compiler/analyzer/constructor.h"
#include "common/nominal_type.h"
#include "common/tuple_type.h"
#include "common/vector.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/ownership.h"
#include "compiler/analyzer/reference.h"
#include "compiler/analyzer/tuple_reference.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/diagnostics.h"

static _Noreturn void unsupported_constructor_argument_error(Token token, Type source, Type destination)
{
    const char* source_name = get_data_type_name(source);
    const char* destination_name = get_data_type_name(destination);

    fatal_source_error(token.line, token.column, "Constructor for %s does not accept an argument of type %s",
        destination_name, source_name);
}

static void consume_constructor_argument_reference(ASTNode* expression)
{
    ReferenceType reference = get_reference_type(expression);

    if (reference == RefExclusive && expression->type == ASTIdentifier) {
        transfer_exclusive_reference(expression);
    }
}

void analyze_constructor_call(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* expression = ast->constructor_call.expr;

    analyze_node(analyzer, expression);

    Type type = get_node_data_type(expression);
    size_t leaves = count_type_leaves(type);

    consume_owned_value(analyzer, expression);
    copy_tuple_references(analyzer, ast, expression, 0, 0, leaves);
    consume_constructor_argument_reference(expression);
}

static ReferenceType validate_constructor_argument_reference(ASTNode* expression, Type source, Type destination,
    Token token)
{
    ReferenceType reference = get_reference_type(expression);
    ReferenceType destination_reference = RefNone;

    if (destination.kind == TypeNominal) {
        destination_reference = destination.nominal->reference;
    }

    if (reference != destination_reference) {
        semantic_error("Constructor argument reference does not match the target type", token);
    }

    if (destination_reference == RefNone) {
        return destination_reference;
    }

    Type referent = get_reference_target_type(source);
    Type reference_target = get_reference_target_type(destination);
    Type underlying = get_type_representation(reference_target);

    if (underlying.kind == TypeString) {
        ASTNode* origin = get_reference_origin_from_expression(expression);

        referent = get_node_data_type(origin ? origin : expression);
    }

    if (!types_equal(referent, reference_target)) {
        unsupported_constructor_argument_error(token, source, destination);
    }

    return destination_reference;
}

void analyze_type_constructor(ASTNode* ast, Type destination)
{
    Token token = ast->function_call.token;
    size_t count = count_vector(&ast->function_call.args);

    if (count != 1) {
        const char* name = get_data_type_name(destination);

        fatal_source_error(token.line, token.column, "Constructor for %s requires exactly one argument", name);
    }

    ASTNode* expression = ast->function_call.args.data[0];
    Type source = get_node_data_type(expression);
    Type representation = get_type_representation(source);
    Type target = get_type_representation(destination);
    bool nominal_conversion = source.kind == TypeNominal || destination.kind == TypeNominal;
    bool same_base = nominal_conversion && types_equal(representation, target);
    bool supported = same_base || can_explicitly_convert_type(representation.kind, target.kind);

    if (!supported) {
        unsupported_constructor_argument_error(token, source, destination);
    }

    ReferenceType destination_reference = validate_constructor_argument_reference(expression, source, destination,
        token);

    consume_constructor_argument_reference(expression);
    convert_call_to_constructor_call(ast, destination, destination_reference);
}

void infer_constructor_literal(ASTNode* ast, Type destination)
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
