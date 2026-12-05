#include "compiler/parser/type.h"
#include "common/array_type.h"
#include "compiler/ast/named_type.h"
#include "compiler/parser/array.h"
#include "compiler/parser/function.h"
#include "compiler/parser/generic.h"
#include "compiler/parser/tuple.h"
#include "compiler/builtin_constant.h"
#include "compiler/diagnostics.h"
#include "runtime/string_object.h"

static _Noreturn void expected_type_error(Token token)
{
    fatal_token_error(token, "", "Expected type but found ");
}

static bool parse_type_declaration_target(Parser* parser, ASTNode* ast)
{
    if (is_end_of_file(parser)) {
        return false;
    }

    consume(parser, TokenEqual);

    return parse_declared_type(parser, &ast->type_declaration.type_id, &ast->type_declaration.reference_type);
}

static bool parse_type_declaration_definition(Parser* parser, ASTNode* ast)
{
    consume(parser, TokenIdentifier);

    if (!parse_generic_type_names(parser, &ast->type_declaration.bindings.names)) {
        return false;
    }

    GenericBindings* parent = parser->generic_bindings;
    ast->type_declaration.bindings.parent = parent;
    parser->generic_bindings = &ast->type_declaration.bindings;
    bool complete = parse_type_declaration_target(parser, ast);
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

static bool parse_declared_base_type(Parser* parser, Type* type, ReferenceType reference_type)
{
    TypeKind kind = get_token_data_type(parser->current_token.type);

    if (kind == TypeVoid) {
        semantic_error("Void is only valid as a function return type", parser->current_token);
    }

    *type = (Type){.kind = kind};

    if (parser->current_token.type == TokenLparen) {
        return parse_tuple_type(parser, type);
    }

    if (parser->current_token.type == TokenIdentifier) {
        bool complete = true;
        *type = parse_named_type(parser, parser->current_token, reference_type, &complete);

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

    bool complete = parse_declared_base_type(parser, type, *reference_type);
    complete = complete && parse_dimensions(parser, type);

    apply_declared_reference_type(type, *reference_type);

    return complete;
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

ASTNode* parse_type_declaration(Parser* parser)
{
    bool nominal = parser->current_token.type == TokenKeywordType;

    consume(parser, parser->current_token.type);

    if (is_end_of_file(parser)) {
        return NULL;
    }

    Token token = parser->current_token;
    StringObject* id = copy_string_object(token.chars, token.length);
    ASTNode* ast = create_type_declaration_node(token, id, nominal);

    if (!parse_type_declaration_definition(parser, ast)) {
        free_ast_node(ast);

        return NULL;
    }

    return ast;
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
