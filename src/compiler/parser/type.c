#include "compiler/parser/type.h"
#include "common/array_type.h"
#include "common/memory.h"
#include "common/tuple_type.h"
#include "compiler/ast/named_type.h"
#include "compiler/parser/array.h"
#include "compiler/parser/function.h"
#include "compiler/parser/generic.h"
#include "compiler/parser/tuple.h"
#include "compiler/builtin_constant.h"
#include "compiler/diagnostics.h"
#include "runtime/string_object.h"

typedef struct InitializerCandidate
{
    Lexer lexer;
    Token token;
    Token previous;
    size_t depth;
    size_t brackets;
    bool has_type;
    bool has_named_field;
    bool has_default;
} InitializerCandidate;

static bool parse_parenthesized_type(Parser* parser, Type* type, ReferenceType* reference);

static _Noreturn void expected_type_error(Token token)
{
    fatal_token_error(token, "", "Expected type but found ");
}

static bool parse_set_member(Parser* parser, Vector* members)
{
    ReferenceType reference;
    Type* member = allocate_zeroed_memory(1, sizeof(Type));

    push_vector_item(members, member);

    return parse_declared_type(parser, member, &reference);
}

static bool parse_type_declaration_target(Parser* parser, ASTNode* ast)
{
    if (is_end_of_file(parser)) {
        return false;
    }

    Type* type = &ast->type_declaration.type_id;

    if (ast->type_declaration.nominal && parser->current_token.type == TokenLbrace) {
        ast->type_declaration.is_block = true;

        return parse_type_block(parser, type);
    }

    consume(parser, TokenEqual);

    ReferenceType* reference = &ast->type_declaration.reference_type;
    bool complete = parse_declared_type(parser, type, reference);

    if (!complete || parser->current_token.type != TokenPipe) {
        return complete;
    }

    if (!ast->type_declaration.nominal || ast->type_declaration.bindings.names.count) {
        fatal_token_error(parser->current_token, "", "Unexpected ");
    }

    Vector* members = &ast->type_declaration.terms;
    Type* first = allocate_memory(sizeof(Type));

    *first = *type;
    *type = (Type){0};
    *reference = RefNone;

    push_vector_item(members, first);

    while (complete && parser->current_token.type == TokenPipe) {
        consume(parser, TokenPipe);
        complete = parse_set_member(parser, members);
    }

    return complete;
}

static bool parse_variant(Parser* parser, ASTNode* owner)
{
    ASTNode* variant = create_ast_node(ASTEnumVariant);
    variant->enum_variant.owner = owner;
    variant->enum_variant.token = parser->current_token;
    variant->enum_variant.reference = RefNone;

    push_vector_item(&owner->type_declaration.variants, variant);
    consume(parser, TokenIdentifier);

    if (parser->current_token.type != TokenLparen) {
        return true;
    }

    return parse_parenthesized_type(parser, &variant->enum_variant.payload, &variant->enum_variant.reference);
}

static bool parse_next_variant(Parser* parser, ASTNode* ast)
{
    if (!parse_variant(parser, ast) || is_end_of_file(parser)) {
        return false;
    }

    if (parser->current_token.type == TokenRbrace) {
        return true;
    }

    if (parser->current_token.type != TokenComma) {
        expected_tokens_error(TokenComma, TokenRbrace, parser->current_token);
    }

    advance(parser);

    return true;
}

static bool parse_enum(Parser* parser, ASTNode* ast)
{
    if (is_end_of_file(parser)) {
        return false;
    }

    consume(parser, TokenLbrace);

    bool complete = true;

    while (complete && parser->current_token.type == TokenIdentifier) {
        complete = parse_next_variant(parser, ast);
    }

    if (!complete || is_end_of_file(parser)) {
        return false;
    }

    consume(parser, TokenRbrace);

    return true;
}

static bool parse_type_declaration_definition(Parser* parser, ASTNode* ast)
{
    consume(parser, TokenIdentifier);

    GenericBindings* bindings = &ast->type_declaration.bindings;
    GenericBindings* parent = parser->generic_bindings;
    bindings->parent = parent;
    parser->generic_bindings = bindings;

    if (!parse_generic_names(parser, ast->type_declaration.nominal)) {
        parser->generic_bindings = parent;

        return false;
    }

    bool enumeration = ast->type == ASTEnumDeclaration;
    bool complete = enumeration ? parse_enum(parser, ast) : parse_type_declaration_target(parser, ast);

    parser->generic_bindings = parent;

    return complete;
}

void consume_type(Parser* parser)
{
    if (!is_type_token(parser->current_token.type)) {
        expected_type_error(parser->current_token);
    }

    consume(parser, parser->current_token.type);
}

static bool is_initializer_type_token(TokenType type)
{
    if (is_type_token(type)) {
        return true;
    }

    switch (type) {
        case TokenAmpersand:
        case TokenCircumflex:
        case TokenColon:
        case TokenComma:
        case TokenIdentifier:
        case TokenLparen:
        case TokenLsquare:
        case TokenKeywordReadonly:
        case TokenKeywordTransparent:
        case TokenRparen:
        case TokenRsquare:
            return true;
        default:
            return false;
    }
}

static bool match_initializer_type_token(InitializerCandidate* candidate)
{
    bool valid = is_initializer_type_token(candidate->token.type);

    candidate->has_named_field |= candidate->token.type == TokenColon;

    if (candidate->has_named_field && candidate->token.type == TokenEqual) {
        candidate->has_default = true;
    }

    if (!candidate->brackets && !candidate->has_default && !valid) {
        return false;
    }

    candidate->previous = candidate->token;
    candidate->brackets += candidate->token.type == TokenLsquare;
    candidate->brackets -= candidate->token.type == TokenRsquare;
    candidate->depth += candidate->token.type == TokenLparen;
    candidate->depth -= candidate->token.type == TokenRparen;
    candidate->token = scan_token(&candidate->lexer);
    bool type_token = is_type_token(candidate->previous.type);
    bool element_end = candidate->token.type == TokenComma || candidate->token.type == TokenRparen;
    bool typed_element = type_token && element_end;
    candidate->has_type = candidate->has_type || typed_element;

    return true;
}

static bool has_initializer_type_token(const InitializerCandidate* candidate)
{
    bool incomplete = candidate->token.type == TokenEof || candidate->token.type == TokenIncompleteInput;

    return candidate->depth && !incomplete;
}

static bool check_initializer_type_prefix(InitializerCandidate* candidate)
{
    bool valid = true;

    while (valid && has_initializer_type_token(candidate)) {
        valid = match_initializer_type_token(candidate);
    }

    return valid;
}

static bool has_initializer_arguments(const InitializerCandidate* candidate)
{
    if (candidate->depth) {
        return candidate->has_type;
    }

    bool incomplete = candidate->token.type == TokenEof || candidate->token.type == TokenIncompleteInput;

    if (incomplete) {
        return candidate->has_type;
    }

    bool adjacent = candidate->has_type || candidate->token.line == candidate->previous.line;

    return adjacent && candidate->token.type == TokenLparen;
}

bool is_parenthesized_initializer(Parser* parser)
{
    InitializerCandidate candidate = {
        .lexer = parser->lexer,
        .previous = parser->current_token,
        .depth = 1
    };

    candidate.token = scan_token(&candidate.lexer);
    bool valid = check_initializer_type_prefix(&candidate);

    if (!valid) {
        return false;
    }

    return has_initializer_arguments(&candidate);
}

static bool finish_grouped_type(Parser* parser, Type* type, ReferenceType inner_reference, ReferenceType* reference)
{
    Token closing = parser->current_token;

    consume(parser, TokenRparen);

    if (inner_reference == RefNone) {
        return true;
    }

    if (parser->current_token.type == TokenLsquare) {
        return parse_dimensions(parser, type, inner_reference);
    }

    if (*reference != RefNone) {
        semantic_error("Grouped type cannot have two reference qualifiers", closing);
    }

    *reference = inner_reference;

    return true;
}

static bool parse_parenthesized_type(Parser* parser, Type* type, ReferenceType* reference)
{
    consume(parser, TokenLparen);

    TokenType next = parser->current_token.type;

    if (next == TokenRparen || next == TokenKeywordStatic) {
        return parse_tuple_type_tail(parser, type, NULL);
    }

    TupleElement first = {0};
    bool complete = parse_tuple_element_type(parser, &first, false);

    if (!complete) {
        *type = first.type;
        return false;
    }

    bool grouped = !first.name.length && parser->current_token.type == TokenRparen;

    if (!grouped || first.transparent) {
        return parse_tuple_type_tail(parser, type, &first);
    }

    *type = first.type;

    return finish_grouped_type(parser, type, first.reference, reference);
}

static bool parse_declared_base_type(Parser* parser, Type* type, ReferenceType* reference_type)
{
    TypeKind kind = get_token_data_type(parser->current_token.type);

    if (kind == TypeVoid) {
        semantic_error("Void is only valid as a function return type", parser->current_token);
    }

    *type = (Type){.kind = kind};

    if (parser->current_token.type == TokenLparen) {
        return parse_parenthesized_type(parser, type, reference_type);
    }

    if (parser->current_token.type == TokenIdentifier) {
        bool complete = true;
        *type = parse_named_type(parser, *reference_type, &complete);

        return complete;
    }

    consume_type(parser);

    return true;
}

static void apply_declared_reference_type(Type* type, ReferenceType reference_type)
{
    if (reference_type == RefNone) {
        return;
    }

    if (type->kind == TypeNamed) {
        NamedType* named = (NamedType*)type->named;
        named->reference = true;
        return;
    }

    if (type->kind == TypeString) {
        type->kind = TypeStringSlice;

        return;
    }

    if (type->kind != TypeArray || !type->array->dimensions) {
        return;
    }

    if (!type->array->dimensions->data[0]) {
        type->kind = TypeArraySlice;
    }
}

bool parse_declared_type(Parser* parser, Type* type, ReferenceType* reference_type)
{
    *reference_type = parse_reference_type(parser);

    if (is_end_of_file(parser)) {
        return false;
    }

    bool complete = parse_declared_base_type(parser, type, reference_type);
    complete = complete && parse_dimensions(parser, type, RefNone);

    apply_declared_reference_type(type, *reference_type);

    return complete;
}

ASTNode* parse_parenthesized_initializer(Parser* parser)
{
    ASTNode* ast = create_function_call_node(parser->current_token);
    ReferenceType reference;

    if (!parse_declared_type(parser, &ast->function_call.constructor_type, &reference)) {
        free_ast_node(ast);

        return NULL;
    }

    if (is_end_of_file(parser)) {
        free_ast_node(ast);

        return NULL;
    }

    if (reference != RefNone) {
        semantic_error("Parenthesized initializers require a value type", ast->function_call.token);
    }

    if (!parse_argument_list(parser, &ast->function_call.args)) {
        free_ast_node(ast);

        return NULL;
    }

    return ast;
}

ReferenceType parse_reference_type(Parser* parser)
{
    if (parser->current_token.type == TokenAmpersand) {
        consume(parser, TokenAmpersand);

        return RefShared;
    }

    if (parser->current_token.type == TokenCircumflex) {
        consume(parser, TokenCircumflex);

        return RefExclusive;
    }

    return RefNone;
}

static void validate_static_field(const TupleType* tuple, const ASTNode* field)
{
    Token token = field->binding.token;
    StringView name = create_string_view(token.chars, token.length);
    size_t position = find_tuple_field(tuple, name);

    if (position < tuple->count) {
        redefinition_error("Field", token);
    }
}

ASTNode* parse_type_declaration(Parser* parser)
{
    TokenType keyword = parser->current_token.type;

    consume(parser, parser->current_token.type);

    if (is_end_of_file(parser)) {
        return NULL;
    }

    Token token = parser->current_token;
    StringObject* id = copy_string_object(token.chars, token.length);
    ASTNode* ast = create_type_declaration_node(token, id, keyword);
    ASTNode* previous = parser->type_group;
    ASTNode* group = create_compound_node(NULL);
    group->compound.flatten = true;
    parser->type_group = group;

    push_vector_item(&group->compound.statements, ast);

    bool complete = parse_type_declaration_definition(parser, ast);
    parser->type_group = previous;

    if (!complete) {
        free_ast_node(group);

        return NULL;
    }

    Vector* nodes = &group->compound.statements;
    Type type = ast->type_declaration.type_id;

    if (nodes->count > 1 && type.kind != TypeTuple) {
        semantic_error("Static fields require a nominal tuple", token);
    }

    for (size_t i = 1; i < nodes->count; i++) {
        validate_static_field(type.tuple, nodes->data[i]);
    }

    return group;
}

ASTNode* parse_type_expression(Parser* parser)
{
    Token type_token = parser->current_token;
    TypeKind kind = get_token_data_type(type_token.type);

    consume(parser, type_token.type);

    if (is_end_of_file(parser)) {
        return NULL;
    }

    if (parser->current_token.type == TokenLsquare) {
        return parse_array_initializer(parser, type_token, kind);
    }

    if (parser->current_token.type != TokenDot) {
        return parse_function_call(parser);
    }

    consume(parser, TokenDot);

    if (is_end_of_file(parser)) {
        return NULL;
    }

    Token name = parser->current_token;

    consume(parser, TokenIdentifier);

    ASTNode* ast = resolve_builtin_constant(kind, name);
    if (!ast) {
        fatal_source_error(name.line, name.column, "Unknown built-in constant %.*s.%.*s",
            (int)type_token.length, type_token.chars, (int)name.length, name.chars);
    }

    return ast;
}
