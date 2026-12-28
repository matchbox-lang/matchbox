#include "compiler/analyzer/enum.h"
#include "common/enum_type.h"
#include "common/tuple_type.h"
#include "compiler/analyzer/aggregate.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/expression.h"
#include "compiler/analyzer/tuple.h"
#include "compiler/analyzer/type.h"
#include "compiler/analyzer/type_declaration.h"
#include "compiler/ast/query.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"

static void check_variant_equality(Analyzer* analyzer, Token operator, const EnumVariant* variant)
{
    Type type = variant->payload.type;

    if (type.kind == TypeVoid) {
        return;
    }

    if (variant->payload.reference != RefNone || is_slice_type(type.kind)) {
        semantic_error("Cannot compare enum reference payloads", operator);
    }

    Type operand;
    analyze_value_binary_types(analyzer, operator, type, type, &operand);
}

Type analyze_enum_binary(Analyzer* analyzer, Token operator, Type type, Type* operand_type)
{
    if (!is_equality_token(operator.type)) {
        semantic_error("Enums only support equality comparisons", operator);
    }

    const EnumType* enumeration = type.enumeration;

    for (size_t i = 0; i < enumeration->count; i++) {
        check_variant_equality(analyzer, operator, &enumeration->variants[i]);
    }

    *operand_type = type;

    return (Type){.kind = TypeBool};
}

static bool prepare_variant_payload(Analyzer* analyzer, ASTNode* ast, ValueMember element)
{
    Type type = element.type;

    if (type.kind != TypeTuple || type.tuple->count != 1 || element.reference != RefNone) {
        return false;
    }

    ASTNode* argument = ast->constructor_call.expr;
    TupleElement field = type.tuple->elements[0];

    apply_declared_type(argument, field.type, field.reference);
    analyze_node(analyzer, argument);

    Type actual = get_node_data_type(argument);

    if (!types_equal(actual, type)) {
        ASTNode* tuple = create_tuple_node(ast->constructor_call.token, true);
        tuple->tuple.type_id = type;
        append_tuple_element(tuple, argument, (StringView){0});
        ast->constructor_call.expr = tuple;
        analyze_tuple_arguments(analyzer, tuple, false);
    }

    return true;
}

void analyze_enum_value(Analyzer* analyzer, ASTNode* ast)
{
    if (!ast->constructor_call.expr) {
        return;
    }

    Type layout = get_node_representation(ast);
    Token token = ast->constructor_call.token;
    ValueMember element = layout.enumeration->variants[ast->constructor_call.variant].payload;
    bool analyzed = prepare_variant_payload(analyzer, ast, element);
    ASTNode* payload = ast->constructor_call.expr;

    MemberAnalysis analysis = analyzed ? MemberAnalyzed : MemberUnanalyzed;
    analyze_member_initializer(analyzer, payload, element.type, element.reference, token, analysis);
    collect_member_references(analyzer, ast, payload, element, token);
}

static void register_variant(Scope* scope, ASTNode* variant)
{
    Token token = variant->enum_variant.token;
    StringView name = create_string_view(token.chars, token.length);
    ASTNode* previous = get_local_symbol(scope, name);

    if (previous == variant) {
        return;
    }

    if (previous && previous->type != ASTEnumVariant) {
        redefinition_error("Variant", token);
    }

    if (previous && previous->enum_variant.owner == variant->enum_variant.owner) {
        redefinition_error("Variant", token);
    }

    variant->enum_variant.ambiguous = previous != NULL;
    replace_local_symbol(scope, name, variant);
}

void register_variants(Scope* scope, const Vector* variants)
{
    for (size_t i = 0; i < variants->count; i++) {
        register_variant(scope, variants->data[i]);
    }
}

static EnumVariant resolve_variant_type(Analyzer* analyzer, ASTNode* variant)
{
    Token token = variant->enum_variant.token;
    StringView name = create_string_view(token.chars, token.length);
    Type* type = &variant->enum_variant.payload;
    ReferenceType* reference = &variant->enum_variant.reference;

    if (type->kind == TypeUnknown) {
        type->kind = TypeVoid;
    }

    resolve_named_type(analyzer, type, reference);
    resolve_type(analyzer, type);

    return (EnumVariant){.name = name, .payload = {.type = *type, .reference = *reference}};
}

Type resolve_enum_type(Analyzer* analyzer, const Vector* variants)
{
    EnumType* enumeration = create_enum_type(variants->count);
    push_vector_item(&analyzer->aggregate_types, enumeration);

    for (size_t i = 0; i < variants->count; i++) {
        enumeration->variants[i] = resolve_variant_type(analyzer, variants->data[i]);
    }

    resolve_enum_variants(enumeration);

    return (Type){.kind = TypeEnum, .enumeration = enumeration};
}

static bool pack_variant_arguments(ASTNode* ast, Token token, ValueMember element)
{
    bool call = ast->type == ASTFunctionCall;
    size_t count = call ? ast->function_call.args.count : 0;
    Type type = element.type;
    bool unit = type.kind == TypeVoid;

    if (!unit && !call) {
        semantic_token_error("Missing argument for variant ", token);
    }

    bool tuple = type.kind == TypeTuple && element.reference == RefNone;
    size_t expected = unit ? 0 : 1;

    if (!unit && tuple) {
        return count != 1;
    }

    if (count != expected) {
        semantic_token_error("Incorrect argument count for variant ", token);
    }

    return false;
}

bool resolve_unqualified_variant(Analyzer* analyzer, ASTNode* ast, Token token, ASTNode* symbol)
{
    if (!symbol || symbol->type != ASTEnumVariant) {
        return false;
    }

    if (symbol->enum_variant.ambiguous) {
        semantic_token_error("Ambiguous variant ", token);
    }

    resolve_variant(analyzer, ast, token, symbol->enum_variant.owner);

    return true;
}

void resolve_variant(Analyzer* analyzer, ASTNode* ast, Token token, ASTNode* owner)
{
    resolve_type_declaration(analyzer, owner);

    Type layout = get_type_representation(owner->type_declaration.type_id);
    const EnumType* enumeration = layout.enumeration;
    StringView name = create_string_view(token.chars, token.length);
    size_t index = find_enum_variant(enumeration, name);

    if (index == enumeration->count) {
        semantic_token_error("Unknown variant ", token);
    }

    if (ast->type == ASTFunctionCall && ast->function_call.type_args.count) {
        semantic_error("Variants do not take type arguments", token);
    }

    bool pack = pack_variant_arguments(ast, token, enumeration->variants[index].payload);
    convert_variant(ast, token, owner->type_declaration.type_id, index, pack);
}

bool resolve_variant_call(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* callee = ast->function_call.callee;
    Token token = ast->function_call.token;

    if (!callee) {
        ASTNode* symbol = get_symbol(analyzer->current_scope, token);

        return resolve_unqualified_variant(analyzer, ast, token, symbol);
    }

    Token target = callee->index.target->identifier.token;
    ASTNode* owner = get_symbol(analyzer->current_scope, target);

    if (!owner || owner->type != ASTEnumDeclaration) {
        semantic_token_error("Expected enum type ", target);
    }

    resolve_variant(analyzer, ast, callee->index.token, owner);

    return true;
}
