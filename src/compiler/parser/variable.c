#include "compiler/parser/variable.h"
#include "common/array_type.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/literal.h"
#include "compiler/parser/expression.h"
#include "compiler/parser/function.h"
#include "compiler/parser/generic.h"
#include "compiler/parser/namespace.h"
#include "compiler/parser/type.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"
#include "runtime/string_object.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static ASTNode* parse_assignment(Parser* parser)
{
    Token operator = parser->current_token;
    Token token = parser->previous_token;
    consume(parser, operator.type);

    ASTNode* expr = parse_expression(parser);
    if (!expr) {
        return NULL;
    }

    ASTNode* ast = create_assignment_node(operator, token, expr);

    return ast;
}

static bool parse_variable_initializer(Parser* parser, ASTNode* ast)
{
    if (parser->current_token.type == TokenEqual) {
        consume(parser, TokenEqual);
        ast->binding.expr = parse_expression(parser);

        return ast->binding.expr != NULL;
    }

    ast->binding.expr = create_ast_node(ASTNone);

    if (ast->binding.type_id.kind == TypeUnknown) {
        ast->binding.type_id = (Type){.kind = TypeI32};
    }

    return true;
}

static BindingType get_binding_type(TokenType type)
{
    if (type == TokenKeywordConst) {
        return BindingConstant;
    }

    if (type == TokenKeywordLet) {
        return BindingFixed;
    }

    return BindingMutable;
}

static ASTNode* parse_variable_binding(Parser* parser, Token keyword)
{
    BindingType binding_type = get_binding_type(keyword.type);

    consume(parser, parser->current_token.type);

    if (is_end_of_file(parser)) {
        return NULL;
    }

    Token token = parser->current_token;

    consume(parser, TokenIdentifier);

    if (is_end_of_file(parser)) {
        return NULL;
    }

    StringObject* id = copy_string_object(token.chars, token.length);
    ASTNode* ast = create_binding_node(token, id, binding_type);

    return ast;
}

static bool is_incomplete_variable_value(Parser* parser, ASTNode* ast, bool requires_initializer)
{
    if (!is_end_of_file(parser)) {
        return false;
    }

    return requires_initializer || has_inferred_dimensions(ast->binding.type_id);
}

static ASTNode* parse_variable_value(Parser* parser, ASTNode* ast, Token keyword)
{
    if (!parse_variable_type(parser, ast)) {
        free_ast_node(ast);

        return NULL;
    }

    bool requires_initializer = requires_variable_initializer(ast);

    if (requires_initializer && parser->current_token.type != TokenEqual && !is_end_of_file(parser)) {
        expected_token_error(TokenEqual, parser->current_token);
    }

    bool incomplete = is_incomplete_variable_value(parser, ast, requires_initializer);

    if (incomplete || !parse_variable_initializer(parser, ast)) {
        free_ast_node(ast);

        return NULL;
    }

    bool initialized = ast->binding.expr->type != ASTNone;
    bool evaluate = ast->binding.is_static && initialized && !is_literal_array_tree(ast->binding.expr);

    if (ast->binding.binding_type == BindingConstant || evaluate) {
        keyword.type = TokenKeywordConst;
        ast->binding.expr = create_prefix_node(keyword, ast->binding.expr);
    }

    return ast;
}

static ASTNode* parse_destructuring_name(Parser* parser, ASTNode* group, Token keyword)
{
    consume(parser, TokenComma);

    Token token = parser->current_token;

    if (is_end_of_file(parser)) {
        return NULL;
    }

    consume(parser, TokenIdentifier);

    StringObject* id = copy_string_object(token.chars, token.length);
    BindingType binding_type = get_binding_type(keyword.type);
    ASTNode* binding = create_binding_node(token, id, binding_type);

    push_vector_item(&group->compound.statements, binding);

    return binding;
}

static ASTNode* parse_destructuring(Parser* parser, ASTNode* first, Token keyword)
{
    ASTNode* group = create_compound_node(NULL);

    push_vector_item(&group->compound.statements, first);

    ASTNode* binding = first;

    while (binding && parser->current_token.type == TokenComma) {
        binding = parse_destructuring_name(parser, group, keyword);
    }

    if (!binding) {
        free_ast_node(group);

        return NULL;
    }

    char name[80];
    Token token = first->binding.token;
    size_t index = parser->destructuring_count++;

    snprintf(name, sizeof(name), "$destructure_%" PRIu64, (uint64_t)index);

    size_t length = strlen(name);
    StringObject* id = copy_string_object(name, length);
    token.chars = id->chars;
    token.length = id->length;
    BindingType binding_type = first->binding.binding_type;
    BindingType source_type = binding_type == BindingConstant ? BindingConstant : BindingFixed;
    ASTNode* source = create_binding_node(token, id, source_type);
    source->binding.is_static = first->binding.is_static;
    source = parse_variable_value(parser, source, keyword);

    if (!source) {
        free_ast_node(group);

        return NULL;
    }

    initialize_destructuring(group, source);

    return group;
}

ASTNode* parse_binding(Parser* parser)
{
    bool is_static = parser->current_token.type == TokenKeywordStatic;

    if (is_static) {
        consume(parser, TokenKeywordStatic);
    }

    Token keyword = parser->current_token;

    bool variable = keyword.type == TokenKeywordVar || keyword.type == TokenKeywordLet;

    if (is_static && !variable) {
        expected_tokens_error(TokenKeywordVar, TokenKeywordLet, keyword);
    }

    ASTNode* ast = parse_variable_binding(parser, keyword);

    if (!ast) {
        return NULL;
    }

    ast->binding.is_static = is_static;

    if (parser->current_token.type == TokenComma) {
        return parse_destructuring(parser, ast, keyword);
    }

    return parse_variable_value(parser, ast, keyword);
}

ASTNode* parse_constant_statement(Parser* parser)
{
    Lexer lexer = parser->lexer;
    Token name = scan_token(&lexer);

    if (name.type != TokenIdentifier) {
        return parse_expression(parser);
    }

    Token next = scan_token(&lexer);

    if (next.type == TokenEqual || next.type == TokenColon || next.type == TokenComma) {
        return parse_binding(parser);
    }

    return parse_expression(parser);
}

ASTNode* parse_identifier(Parser* parser)
{
    consume_identifier(parser);

    if (is_assignment_token(parser->current_token.type)) {
        return parse_assignment(parser);
    }

    if (parser->current_token.type == TokenLparen || is_type_argument_list(parser)) {
        return parse_function_call(parser);
    }

    return create_identifier_node(parser->previous_token);
}

bool parse_static_field(Parser* parser, Type* type)
{
    ASTNode* group = parser->type_group;
    ASTNode* owner = group ? group->compound.statements.data[0] : NULL;
    bool nominal = owner && owner->type_declaration.nominal;

    if (!nominal || type != &owner->type_declaration.type_id) {
        semantic_error("Static fields require a nominal type", parser->current_token);
    }

    consume(parser, TokenKeywordStatic);

    bool readonly = parser->current_token.type == TokenKeywordReadonly;

    if (readonly) {
        consume(parser, TokenKeywordReadonly);
    }

    Token token = parser->current_token;

    if (is_end_of_file(parser)) {
        return false;
    }

    consume(parser, TokenIdentifier);

    StringObject* id = create_static_field_id(owner->type_declaration.id, token);
    BindingType kind = readonly ? BindingReadonly : BindingMutable;
    ASTNode* field = create_binding_node(token, id, kind);
    field->binding.is_static = true;
    field = parse_variable_value(parser, field, token);

    if (!field) {
        return false;
    }

    push_vector_item(&group->compound.statements, field);

    return true;
}

bool parse_variable_type(Parser* parser, ASTNode* ast)
{
    if (parser->current_token.type == TokenColon) {
        consume(parser, TokenColon);

        return parse_declared_type(parser, &ast->binding.type_id, &ast->binding.reference_type);
    }

    if (is_end_of_file(parser)) {
        return false;
    }

    if (parser->current_token.type != TokenEqual) {
        expected_token_error(TokenEqual, parser->current_token);
    }

    return true;
}
