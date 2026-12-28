#include "compiler/analyzer/enum.h"
#include "common/enum_type.h"
#include "common/nominal_type.h"
#include "common/tuple_type.h"
#include "compiler/analyzer/aggregate.h"
#include "compiler/analyzer/expression.h"
#include "compiler/analyzer/tuple.h"
#include "compiler/analyzer/type.h"
#include "compiler/analyzer/type_declaration.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/diagnostics.h"
#include "compiler/namespace.h"
#include "compiler/scope.h"
#include "runtime/string_object.h"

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

    analyze_node_as(analyzer, argument, field.type, field.reference);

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

void analyze_enum_value(Analyzer* analyzer, ASTNode* ast, bool analyzed)
{
    if (!ast->constructor_call.expr) {
        return;
    }

    Type layout = get_node_representation(ast);
    Token token = ast->constructor_call.token;
    ValueMember element = layout.enumeration->variants[ast->constructor_call.variant].payload;
    analyzed = analyzed || prepare_variant_payload(analyzer, ast, element);
    ASTNode* payload = ast->constructor_call.expr;
    MemberAnalysis analysis = analyzed ? MemberAnalyzed : MemberUnanalyzed;

    analyze_member_initializer(analyzer, payload, element.type, element.reference, token, analysis);
    collect_member_references(analyzer, ast, payload, element, token);
}

static bool is_standard_optional(const Analyzer* analyzer, Type subject)
{
    if (subject.kind != TypeNominal) {
        return false;
    }

    Token module = {.chars = "optional", .length = 8};
    StringView name = create_string_view("Optional", 8);
    ASTNode* declaration = find_standard_declaration(analyzer, module, name);

    if (!declaration || declaration->type != ASTEnumDeclaration) {
        return false;
    }

    while (subject.nominal->underlying.kind == TypeNominal) {
        subject = subject.nominal->underlying;
    }

    return subject.nominal->declaration == declaration->type_declaration.type_id.nominal;
}

static size_t optional_variant(const Analyzer* analyzer, Type subject, Token token)
{
    if (!is_standard_optional(analyzer, subject)) {
        semantic_error("Conditional binding requires the standard Optional type. Use if case for other enums", token);
    }

    Type type = get_type_representation(subject);
    StringView some = create_string_view("Some", 4);
    size_t index = find_enum_variant(type.enumeration, some);

    if (index == type.enumeration->count || type.enumeration->variants[index].payload.type.kind == TypeVoid) {
        semantic_error("Standard Optional requires a Some variant with a value", token);
    }

    return index;
}

static Token pattern_member(Analyzer* analyzer, ASTNode* pattern, Type subject, Token token)
{
    if (pattern->type != ASTIndex || !pattern->index.field_name.length) {
        semantic_error("Expected a variant pattern", token);
    }

    ASTNode* target = pattern->index.target;

    if (target->type != ASTIdentifier) {
        semantic_error("Expected an enum type", token);
    }

    ASTNode* owner = get_symbol(analyzer->current_scope, target->identifier.token);

    if (!resolve_enum_owner(analyzer, owner)) {
        semantic_error("Expected an enum type", target->identifier.token);
    }

    if (!matches_variant_type(analyzer, owner, subject)) {
        semantic_error("Variant does not belong to the matched enum", pattern->index.token);
    }

    return pattern->index.token;
}

static Token pattern_name(Analyzer* analyzer, MatchArm* arm, Type subject, Token token)
{
    ASTNode* pattern = arm->pattern;

    if (!pattern) {
        return arm->binding->binding.token;
    }

    if (pattern->type == ASTIdentifier) {
        return pattern->identifier.token;
    }

    if (pattern->type != ASTFunctionCall) {
        return pattern_member(analyzer, pattern, subject, token);
    }

    if (pattern->function_call.type_args.count) {
        semantic_error("Variant patterns do not take type arguments", pattern->function_call.token);
    }

    ASTNode* callee = pattern->function_call.callee;

    if (!callee) {
        return pattern->function_call.token;
    }

    return pattern_member(analyzer, callee, subject, token);
}

static ASTNode* payload_binding(ASTNode* pattern, ValueMember payload, Token token)
{
    bool call = pattern && pattern->type == ASTFunctionCall;
    size_t count = call ? pattern->function_call.args.count : 0;
    size_t required = payload.type.kind == TypeVoid ? 0 : 1;

    if (count != required) {
        semantic_error("Incorrect number of variant bindings", token);
    }

    if (!count) {
        return NULL;
    }

    ASTNode* argument = pattern->function_call.args.data[0];

    if (argument->type != ASTIdentifier) {
        semantic_error("Expected a payload binding or _", token);
    }

    Token name = argument->identifier.token;

    if (is_wildcard_token(name)) {
        return NULL;
    }

    StringObject* id = copy_string_object(name.chars, name.length);

    return create_binding_node(name, id, BindingFixed);
}

static void resolve_enum_pattern(Analyzer* analyzer, MatchArm* arm, Type subject, Token token)
{
    Type type = get_type_representation(subject);
    const EnumType* enumeration = type.enumeration;
    Token name = pattern_name(analyzer, arm, subject, token);
    StringView id = create_string_view(name.chars, name.length);
    size_t index = find_enum_variant(enumeration, id);

    if (index == enumeration->count && !arm->pattern) {
        return;
    }

    if (index == enumeration->count) {
        semantic_token_error("Unknown variant ", name);
    }

    ValueMember member = enumeration->variants[index].payload;
    bool parsed = arm->pattern && arm->binding;

    if (parsed && member.type.kind == TypeVoid) {
        semantic_error("Variant has no payload to bind", name);
    }

    if (!parsed) {
        ASTNode* binding = payload_binding(arm->pattern, member, name);
        free_ast_node(arm->binding);
        arm->binding = binding;
    }

    free_ast_node(arm->pattern);
    arm->pattern = create_enum_value_node(name, subject, index);
}

void prepare_enum_pattern(Analyzer* analyzer, ASTNode* ast, MatchArm* arm)
{
    if (!ast->match.subject || (!arm->pattern && !arm->binding)) {
        return;
    }

    Type subject = get_node_data_type(ast->match.subject);
    Type type = get_type_representation(subject);
    Token token = ast->match.token;

    if (type.kind != TypeEnum && arm->pattern && arm->binding) {
        semantic_error("Variant binding requires an enum", token);
    }

    if (arm->pattern && arm->pattern->type == ASTEnumValue) {
        return;
    }

    if (token.type == TokenKeywordIf) {
        size_t index = optional_variant(analyzer, subject, token);
        arm->pattern = create_enum_value_node(token, subject, index);

        return;
    }

    if (type.kind == TypeEnum) {
        resolve_enum_pattern(analyzer, arm, subject, token);
    }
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

    variant->enum_variant.previous = previous;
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

bool resolve_enum_owner(Analyzer* analyzer, ASTNode* owner)
{
    if (!is_type_declaration(owner)) {
        return false;
    }

    if (owner->type_declaration.terms.count) {
        return false;
    }

    resolve_type_declaration(analyzer, owner);

    Type type = owner->type_declaration.type_id;

    if (type.kind != TypeNominal || owner->type_declaration.reference_type != RefNone) {
        return false;
    }

    return type.nominal->reference == RefNone && type.nominal->representation.kind == TypeEnum;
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

bool resolve_unqualified_variant(Analyzer* analyzer, ASTNode* ast, ASTNode* symbol, Type expected)
{
    if (!symbol || symbol->type != ASTEnumVariant) {
        return false;
    }

    Token token = ast->type == ASTIdentifier ? ast->identifier.token : ast->function_call.token;
    const Scope* file = get_file_scope(analyzer->current_scope);
    const Scope* owner = get_file_scope(symbol->enum_variant.owner->type_declaration.scope);

    if (symbol->enum_variant.previous && file == owner) {
        semantic_token_error("Ambiguous variant ", token);
    }

    resolve_type_declaration(analyzer, symbol->enum_variant.owner);
    resolve_variant(analyzer, ast, token, symbol->enum_variant.owner, expected);

    return true;
}

void resolve_variant(Analyzer* analyzer, ASTNode* ast, Token token, ASTNode* owner, Type expected)
{
    Type layout = get_type_representation(owner->type_declaration.type_id);
    const EnumType* enumeration = layout.enumeration;
    StringView name = create_string_view(token.chars, token.length);
    size_t index = find_enum_variant(enumeration, name);

    if (index == enumeration->count) {
        semantic_token_error("Unknown variant ", token);
    }

    ValueMember payload = enumeration->variants[index].payload;
    bool pack = pack_variant_arguments(ast, token, payload);
    bool analyzed = false;
    Type type = specialize_variant(analyzer, ast, owner, payload.type, expected, token, &analyzed);

    convert_variant(ast, token, type, index, pack);

    if (analyzed && pack) {
        analyze_tuple_arguments(analyzer, ast->constructor_call.expr, true);
    }

    analyze_enum_value(analyzer, ast, analyzed);
}

bool resolve_variant_call(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* callee = ast->function_call.callee;
    Token token = ast->function_call.token;

    if (!callee) {
        ASTNode* symbol = get_symbol(analyzer->current_scope, token);

        return resolve_unqualified_variant(analyzer, ast, symbol, ast->function_call.expected_result);
    }

    Token target = callee->index.target->identifier.token;
    ASTNode* owner = get_symbol(analyzer->current_scope, target);

    if (!resolve_enum_owner(analyzer, owner)) {
        semantic_token_error("Expected enum type ", target);
    }

    resolve_variant(analyzer, ast, callee->index.token, owner, ast->function_call.expected_result);

    return true;
}
