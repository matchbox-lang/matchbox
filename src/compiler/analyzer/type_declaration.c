#include "compiler/analyzer/type_declaration.h"
#include "common/array_type.h"
#include "common/enum_type.h"
#include "common/errors.h"
#include "common/memory.h"
#include "common/nominal_type.h"
#include "common/slice.h"
#include "common/tuple_type.h"
#include "compiler/analyzer/enum.h"
#include "compiler/analyzer/generic.h"
#include "compiler/analyzer/tuple.h"
#include "compiler/analyzer/type.h"
#include "compiler/ast/named_type.h"
#include "compiler/ast/predicate.h"
#include "compiler/parser/array.h"
#include "compiler/parser/generic.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"
#include "runtime/string_object.h"

static Type substitute_type_arguments(Analyzer* analyzer, Type type, Vector* arguments, Token token);

static void register_type_declaration(Analyzer* analyzer, ASTNode* ast)
{
    if (!is_type_declaration(ast)) {
        return;
    }

    StringView id = get_string_view(ast->type_declaration.id);
    Scope* scope = analyzer->current_scope;
    ASTNode* previous = get_local_symbol(scope, id);

    if (previous && previous != ast) {
        redefinition_error("Type", ast->type_declaration.token);
    }

    ast->type_declaration.scope = scope;

    set_local_symbol(scope, id, ast);

    if (ast->type == ASTEnumDeclaration) {
        register_variants(scope, &ast->type_declaration.variants);
    }
}

static Type substitute_enum_arguments(Analyzer* analyzer, const EnumType* source, Vector* arguments, Token token)
{
    EnumType* result = create_enum_type(source->count);
    push_vector_item(&analyzer->enum_types, result);

    for (size_t i = 0; i < source->count; i++) {
        result->variants[i] = source->variants[i];
        ValueMember* member = &result->variants[i].payload;
        member->type = substitute_type_arguments(analyzer, member->type, arguments, token);
        resolve_named_type(analyzer, &member->type, &member->reference);
    }

    resolve_enum_variants(result);

    return (Type){.kind = TypeEnum, .enumeration = result};
}

static Type substitute_tuple_type_arguments(Analyzer* analyzer, Type type, Vector* arguments, Token token)
{
    TupleType* tuple = create_tuple_type(type.tuple->count);
    push_vector_item(&analyzer->tuple_types, tuple);

    for (size_t i = 0; i < tuple->count; i++) {
        TupleElement* field = &tuple->elements[i];
        *field = share_tuple_element(type.tuple->elements[i]);
        Type element = field->type;
        field->type = substitute_type_arguments(analyzer, element, arguments, token);

        resolve_named_type(analyzer, &field->type, &field->reference);
        specialize_field_default(analyzer, field, element);
    }

    resolve_tuple_fields(tuple);

    return (Type){.kind = TypeTuple, .tuple = tuple};
}

static Type resolve_nominal_reference(Analyzer* analyzer, Type type)
{
    const NominalType* nominal = type.nominal;

    if (nominal->reference == RefNone || nominal->representation.kind != TypeString) {
        return type;
    }

    NominalType* resolved = (NominalType*)nominal;
    resolved->representation = get_string_slice_type(&analyzer->array_types);

    return type;
}

static Type substitute_nominal_arguments(Analyzer* analyzer, const NominalType* nominal, Vector* arguments, Token token)
{
    if (!nominal->argument_count || !arguments->count) {
        return (Type){.kind = TypeNominal, .nominal = nominal};
    }

    Vector substituted;

    init_vector(&substituted);

    for (size_t i = 0; i < nominal->argument_count; i++) {
        Type* argument = allocate_memory(sizeof(Type));
        *argument = substitute_type_arguments(analyzer, nominal->arguments[i], arguments, token);

        validate_type_constraint(nominal->declaration->constraints, i, *argument, token);
        push_vector_item(&substituted, argument);
    }

    Type representation = substitute_type_arguments(analyzer, nominal->underlying, arguments, token);
    Type type = get_nominal_type(&analyzer->nominal_types, nominal->declaration, representation, &substituted);

    free_type_argument_vector(&substituted);

    return resolve_nominal_reference(analyzer, type);
}

static Type substitute_type_arguments(Analyzer* analyzer, Type type, Vector* arguments, Token token)
{
    if (type.kind == TypeNominal) {
        return substitute_nominal_arguments(analyzer, type.nominal, arguments, token);
    }

    if (type.kind == TypeGeneric && type.generic_index < arguments->count) {
        return *(Type*)arguments->data[type.generic_index];
    }

    if (arguments->count && type.kind == TypeEnum) {
        return substitute_enum_arguments(analyzer, type.enumeration, arguments, token);
    }

    if (arguments->count && type.kind == TypeTuple) {
        return substitute_tuple_type_arguments(analyzer, type, arguments, token);
    }

    if (!arguments->count || !is_contiguous_type(type.kind) || type.kind == TypeStringSlice) {
        return type;
    }

    Type element = substitute_type_arguments(analyzer, type.array->element_type, arguments, token);

    if (element.kind == TypeVoid) {
        fatal_error("Invalid array element type");
    }

    if (type.kind == TypeArraySlice) {
        return get_slice_type(&analyzer->array_types, element, type.array->reference);
    }

    Type resolved = find_array_type(&analyzer->array_types, element, type.array->count, type.array->reference);

    if (resolved.kind == TypeUnknown) {
        resolved = add_array_type(&analyzer->array_types, element, type.array->count, type.array->reference);
    }

    return resolved;
}

static void parse_named_type_arguments(Parser* parser, const NamedType* named, bool generic, Vector* arguments,
    const Scope* file)
{
    init_vector(arguments);
    init_parser(parser, NULL);
    
    parser->imports = file->imports;

    if (named->suffix.chars) {
        init_lexer(&parser->lexer, named->suffix.chars);

        parser->lexer.current.line = named->suffix.line;
        parser->lexer.current.column = named->suffix.column;
        parser->generic_bindings = named->bindings;

        advance(parser);
    }

    if (generic && named->suffix.chars) {
        parse_type_arguments(parser, arguments);
    }
}

static void resolve_named_type_dimensions(Parser* parser, const NamedType* named, Type* type, ReferenceType access)
{
    if (named->suffix.chars) {
        parse_dimensions(parser, type, access);
    }

    if (type->kind == TypeArray && named->reference && type->array->dimensions
        && !type->array->dimensions->data[0]) {
        type->kind = TypeArraySlice;
    }

    if (type->kind == TypeString && named->reference) {
        type->kind = TypeStringSlice;
    }
}

static ASTNode* lookup_type_declaration(Scope* scope, Token token)
{
    ASTNode* declaration = get_symbol(scope, token);

    if (!is_type_declaration(declaration)) {
        return NULL;
    }

    return declaration;
}

static ASTNode* find_type_declaration(Analyzer* analyzer, Token token)
{
    ASTNode* declaration = lookup_type_declaration(analyzer->current_scope, token);

    if (!declaration) {
        semantic_token_error("Unknown type ", token);
    }

    return declaration;
}

static void resolve_named_type_arguments(Analyzer* analyzer, Parser* parser, const NamedType* named,
    ASTNode* declaration, Vector* arguments)
{
    size_t count = declaration->type_declaration.bindings.names.count;

    const Scope* file = get_file_scope(analyzer->current_scope);

    parse_named_type_arguments(parser, named, count != 0, arguments, file);

    if (arguments->count != count) {
        semantic_token_error("Incorrect type argument count for type ", named->token);
    }

    for (size_t i = 0; i < arguments->count; i++) {
        resolve_type(analyzer, arguments->data[i]);
    }
}

static void require_value_type(ASTNode* declaration, Token token)
{
    if (declaration->type_declaration.terms.count) {
        semantic_token_error("Type set cannot be used as a value type: ", token);
    }
}

static void resolve_constructor_declaration(Analyzer* analyzer, ASTNode* ast, ASTNode* declaration, size_t count)
{
    Token token = ast->function_call.token;

    if (ast->function_call.type_args.count > count) {
        semantic_token_error("Incorrect type argument count for type ", token);
    }

    require_value_type(declaration, token);
    resolve_type_declaration(analyzer, declaration);

    bool reference = declaration->type_declaration.reference_type != RefNone;

    if (reference && !declaration->type_declaration.nominal) {
        semantic_token_error("Constructor calls require a value type: ", token);
    }
}

static void analyze_constructor_arguments(Analyzer* analyzer, ASTNode* ast, Type pattern)
{
    Vector* arguments = &ast->function_call.args;
    bool positional_tuple = pattern.kind == TypeTuple && arguments->count > 1;

    if (positional_tuple && tuple_accepts_argument_count(pattern.tuple, arguments->count)) {
        analyze_moving_tuple_arguments(analyzer, arguments, pattern.tuple);

        return;
    }

    analyze_expression_nodes(analyzer, arguments);
}

static Type specialize_inferred_constructor(Analyzer* analyzer, ASTNode* ast, ASTNode* owner, Type pattern)
{
    Vector inferred;

    analyze_constructor_arguments(analyzer, ast, pattern);
    infer_constructor_type_arguments(ast, pattern, &owner->type_declaration.bindings, &inferred);

    Type type = owner->type_declaration.type_id;
    Type destination = substitute_type_arguments(analyzer, type, &inferred, ast->function_call.token);

    free_type_argument_vector(&inferred);

    return destination;
}

static void resolve_named_type_reference(ASTNode* declaration, Type type, ReferenceType* reference, Token token)
{
    ReferenceType target = declaration->type_declaration.reference_type;
    bool nominal_reference = type.kind == TypeNominal && type.nominal->reference != RefNone;

    if (nominal_reference) {
        target = type.nominal->reference;
    }

    if (target == RefNone || (!reference && nominal_reference)) {
        return;
    }

    if (!reference || *reference != RefNone) {
        semantic_token_error("Reference type cannot be used in this type: ", token);
    }

    *reference = target;
}

static void add_set_member(Vector* members, Type type)
{
    if (type_set_contains(members, type)) {
        return;
    }

    Type* member = allocate_memory(sizeof(Type));
    *member = type;

    push_vector_item(members, member);
}

static void resolve_set_member(Analyzer* analyzer, Vector* members, Type* type)
{
    ASTNode* set = NULL;

    if (type->kind == TypeNamed && !type->named->suffix.chars) {
        set = find_type_declaration(analyzer, type->named->token);
    }

    if (!set || !set->type_declaration.terms.count) {
        ReferenceType reference = RefNone;

        resolve_named_type(analyzer, type, &reference);
        resolve_type(analyzer, type);
        add_set_member(members, *type);

        return;
    }

    resolve_type_declaration(analyzer, set);

    Vector* nested = &set->type_declaration.terms;

    for (size_t i = 0; i < nested->count; i++) {
        add_set_member(members, *(Type*)nested->data[i]);
    }
}

static void resolve_set_members(Analyzer* analyzer, Vector* members)
{
    Vector resolved = {0};

    for (size_t i = 0; i < members->count; i++) {
        resolve_set_member(analyzer, &resolved, members->data[i]);
    }

    free_type_argument_vector(members);
    *members = resolved;
}

bool matches_variant_type(Analyzer* analyzer, ASTNode* owner, Type actual)
{
    Type type = owner->type_declaration.type_id;

    if (actual.kind != TypeNominal || actual.nominal->declaration != type.nominal->declaration) {
        return false;
    }

    if (owner->type == ASTEnumDeclaration) {
        return true;
    }

    size_t count = owner->type_declaration.bindings.names.count;

    if (!count) {
        return types_equal(type, actual);
    }

    Vector arguments;
    bool inferred = infer_nominal_arguments(type, actual, count, &arguments);
    Token token = owner->type_declaration.token;
    Type resolved = inferred ? substitute_type_arguments(analyzer, type, &arguments, token) : type;
    free_type_argument_vector(&arguments);

    return inferred && types_equal(resolved, actual);
}

void register_type_declarations(Analyzer* analyzer, Vector* nodes, size_t start)
{
    for (size_t i = start; i < nodes->count; i++) {
        register_type_declaration(analyzer, nodes->data[i]);
    }
}

Type resolve_named_constructor_type(Analyzer* analyzer, ASTNode* ast, bool* arguments_analyzed)
{
    ASTNode* declaration = lookup_type_declaration(analyzer->current_scope, ast->function_call.token);

    if (!declaration) {
        return (Type){.kind = TypeUnknown};
    }

    Vector* arguments = &ast->function_call.type_args;
    size_t count = declaration->type_declaration.bindings.names.count;

    resolve_constructor_declaration(analyzer, ast, declaration, count);

    Type type = declaration->type_declaration.type_id;

    if (arguments->count == count) {
        return substitute_type_arguments(analyzer, type, arguments, ast->function_call.token);
    }

    Type pattern = get_type_representation(type);
    Type destination = specialize_inferred_constructor(analyzer, ast, declaration, pattern);

    *arguments_analyzed = true;

    return destination;
}

void resolve_named_type(Analyzer* analyzer, Type* type, ReferenceType* reference)
{
    bool nominal_reference = type->kind == TypeNominal && type->nominal->reference != RefNone;

    if (nominal_reference && reference && *reference == RefNone) {
        *reference = type->nominal->reference;
    }

    if (type->kind != TypeNamed) {
        return;
    }

    const NamedType* named = type->named;
    ASTNode* declaration = find_type_declaration(analyzer, named->token);
    require_value_type(declaration, named->token);

    Parser parser = {0};
    Vector arguments;

    resolve_named_type_arguments(analyzer, &parser, named, declaration, &arguments);
    resolve_type_declaration(analyzer, declaration);
    *type = substitute_type_arguments(analyzer, declaration->type_declaration.type_id, &arguments, named->token);

    bool array = named->suffix.chars && parser.current_token.type == TokenLsquare;
    ReferenceType access = RefNone;
    ReferenceType* target = array ? &access : reference;

    resolve_named_type_reference(declaration, *type, target, named->token);
    resolve_named_type_dimensions(&parser, named, type, access);
    free_type_argument_vector(&arguments);
    free_named_type(named);
}

void resolve_type_declaration(Analyzer* analyzer, ASTNode* ast)
{
    if (ast->type_declaration.resolved) {
        return;
    }

    if (ast->type_declaration.resolving) {
        semantic_token_error("Circular type declaration ", ast->type_declaration.token);
    }

    Scope* previous = analyzer->current_scope;
    ast->type_declaration.resolving = true;
    analyzer->current_scope = ast->type_declaration.scope;

    resolve_generic_constraints(analyzer, &ast->type_declaration.bindings.constraints);

    Vector* members = &ast->type_declaration.terms;

    if (ast->type == ASTEnumDeclaration) {
        ast->type_declaration.type_id = resolve_enum_type(analyzer, &ast->type_declaration.variants);
    } else if (members->count) {
        resolve_set_members(analyzer, members);
    } else {
        resolve_named_type(analyzer, &ast->type_declaration.type_id, &ast->type_declaration.reference_type);
        resolve_type(analyzer, &ast->type_declaration.type_id);
    }

    analyzer->current_scope = previous;

    if (ast->type_declaration.nominal && !members->count) {
        size_t count = ast->type_declaration.bindings.names.count;

        ast->type_declaration.type_id = add_nominal_type(
            &analyzer->nominal_types,
            ast->type_declaration.type_id,
            ast->type_declaration.reference_type,
            ast->type_declaration.id->chars, count,
            ast->type_declaration.is_block, &ast->type_declaration.bindings.constraints
        );
        
        ast->type_declaration.type_id = resolve_nominal_reference(analyzer, ast->type_declaration.type_id);
    }

    ast->type_declaration.resolving = false;
    ast->type_declaration.resolved = true;
}

ASTNode* resolve_type_set(Analyzer* analyzer, Token name)
{
    ASTNode* set = find_type_declaration(analyzer, name);

    if (!set->type_declaration.terms.count) {
        semantic_token_error("Expected type set: ", name);
    }

    resolve_type_declaration(analyzer, set);

    return set;
}

Type specialize_variant(Analyzer* analyzer, ASTNode* ast, ASTNode* owner, Type pattern, Type expected, Token token,
    bool* analyzed)
{
    bool call = ast->type == ASTFunctionCall;
    Type type = owner->type_declaration.type_id;
    size_t count = owner->type_declaration.bindings.names.count;
    size_t explicit = call ? ast->function_call.type_args.count : 0;

    if (explicit > count) {
        semantic_token_error("Incorrect type argument count for variant ", token);
    }

    if (!count) {
        return type;
    }

    if (explicit == count) {
        return substitute_type_arguments(analyzer, type, &ast->function_call.type_args, token);
    }

    if (!explicit && matches_variant_type(analyzer, owner, expected)) {
        return expected;
    }

    if (!call || pattern.kind == TypeVoid) {
        semantic_token_error("Cannot infer type arguments for variant ", token);
    }

    *analyzed = true;

    return specialize_inferred_constructor(analyzer, ast, owner, pattern);
}

bool type_set_contains(const Vector* members, Type type)
{
    size_t i = 0;

    while (i < members->count && !types_equal(*(Type*)members->data[i], type)) {
        i++;
    }

    return i < members->count;
}
