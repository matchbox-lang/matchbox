#include "compiler/parser/variable.h"
#include "common/array_type.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/literal.h"
#include "compiler/ast/predicate.h"
#include "compiler/parser/expression.h"
#include "compiler/parser/function.h"
#include "compiler/parser/generic.h"
#include "compiler/parser/namespace.h"
#include "compiler/parser/tuple.h"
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

static ASTNode* parse_variable_binding(Parser* parser, Token keyword, bool is_static)
{
    BindingType binding_type = get_binding_type(keyword.type);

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
    ast->binding.is_static = is_static;

    if (parser->current_token.type != TokenComma && !parse_variable_type(parser, ast)) {
        free_ast_node(ast);

        return NULL;
    }

    return ast;
}

static bool is_incomplete_variable_value(Parser* parser, ASTNode* ast, bool requires_initializer)
{
    if (!is_end_of_file(parser)) {
        return false;
    }

    return requires_initializer || has_inferred_dimensions(ast->binding.type_id);
}

static ASTNode* finish_variable_value(ASTNode* ast, Token keyword)
{
    bool initialized = ast->binding.expr->type != ASTNone;
    bool evaluate = ast->binding.is_static && initialized && !is_literal_array_tree(ast->binding.expr);

    if (ast->binding.binding_type == BindingConstant || evaluate) {
        keyword.type = TokenKeywordConst;
        ast->binding.expr = create_prefix_node(keyword, ast->binding.expr);
    }

    return ast;
}

static ASTNode* parse_variable_value(Parser* parser, ASTNode* ast, Token keyword)
{
    bool requires_initializer = requires_variable_initializer(ast);

    if (requires_initializer && parser->current_token.type != TokenEqual && !is_end_of_file(parser)) {
        expected_token_error(TokenEqual, parser->current_token);
    }

    bool incomplete = is_incomplete_variable_value(parser, ast, requires_initializer);

    if (incomplete || !parse_variable_initializer(parser, ast)) {
        free_ast_node(ast);

        return NULL;
    }

    return finish_variable_value(ast, keyword);
}

static void add_group_binding(ASTNode* group, ASTNode* binding)
{
    bool wildcard = is_wildcard_token(binding->binding.token);

    if (wildcard && binding->binding.type_id.kind != TypeUnknown) {
        semantic_error("Cannot annotate a wildcard", binding->binding.token);
    }

    push_vector_item(&group->compound.statements, binding);
}

static bool parse_group_binding(Parser* parser, ASTNode* group, Token keyword, bool is_static)
{
    consume(parser, TokenComma);

    ASTNode* binding = parse_variable_binding(parser, keyword, is_static);

    if (!binding) {
        return false;
    }

    add_group_binding(group, binding);

    return true;
}

static bool defer_group_binding(Parser* parser, ASTNode* binding)
{
    bool required = binding->binding.type_id.kind == TypeUnknown || requires_variable_initializer(binding);

    if (is_incomplete_variable_value(parser, binding, required)) {
        return false;
    }

    if (required) {
        semantic_token_error("Initializer required for binding ", binding->binding.token);
    }

    return parse_variable_initializer(parser, binding);
}

static ASTNode* defer_group(Parser* parser, ASTNode* group)
{
    Vector bindings = group->compound.statements;
    size_t index = 0;

    while (index < bindings.count && defer_group_binding(parser, bindings.data[index])) {
        index++;
    }

    if (index != bindings.count) {
        free_ast_node(group);

        return NULL;
    }

    group->compound.flatten = true;

    return group;
}

static ASTNode* parse_group_initializer(Parser* parser)
{
    Token token = parser->current_token;
    consume(parser, TokenEqual);

    ASTNode* first = parse_expression(parser);

    if (!first || parser->current_token.type != TokenComma) {
        return first;
    }

    return parse_tuple_tail(parser, first, token, (StringView){0});
}

static bool can_initialize_directly(ASTNode* binding, ASTNode* value)
{
    if (!is_binding_node(binding) || is_wildcard_token(binding->binding.token)) {
        return false;
    }

    return is_literal_array_tree(value) || is_numeric_literal(value);
}

static bool initialize_literal_group(ASTNode* group, ASTNode* initializer, Token keyword)
{
    if (initializer->type != ASTTuple || initializer->tuple.token.type != TokenEqual) {
        return false;
    }

    Vector bindings = group->compound.statements;
    Vector values = initializer->tuple.elements;
    bool direct = bindings.count == values.count;

    for (size_t i = 0; direct && i < bindings.count; i++) {
        direct = can_initialize_directly(bindings.data[i], values.data[i]);
    }

    if (!direct) {
        return false;
    }

    for (size_t i = 0; i < bindings.count; i++) {
        ASTNode* binding = bindings.data[i];
        binding->binding.expr = values.data[i];
        finish_variable_value(binding, keyword);
    }

    initializer->tuple.elements.count = 0;
    free_ast_node(initializer);
    group->compound.flatten = true;

    return true;
}

static ASTNode* create_group_source(Parser* parser, Token token, Token keyword, bool is_static, ASTNode* initializer)
{
    char name[80];
    size_t index = parser->destructuring_count++;

    snprintf(name, sizeof(name), "$destructure_%" PRIu64, (uint64_t)index);

    size_t length = strlen(name);
    StringObject* id = copy_string_object(name, length);
    token.chars = id->chars;
    token.length = id->length;
    BindingType source_type = keyword.type == TokenKeywordConst ? BindingConstant : BindingFixed;
    ASTNode* source = create_binding_node(token, id, source_type);
    source->binding.is_static = is_static;
    source->binding.expr = initializer;

    return finish_variable_value(source, keyword);
}

static ASTNode* finish_destructuring(Parser* parser, ASTNode* group, Token first, Token keyword, bool is_static)
{
    Token operator = parser->current_token;
    ASTNode* initializer = parse_group_initializer(parser);

    if (!initializer) {
        free_ast_node(group);

        return NULL;
    }

    if (initialize_literal_group(group, initializer, keyword)) {
        return group;
    }

    ASTNode* source = create_group_source(parser, first, keyword, is_static, initializer);

    initialize_destructuring(group, source, operator);

    return group;
}

static ASTNode* parse_destructuring(Parser* parser, ASTNode* first, Token keyword)
{
    ASTNode* group = create_compound_node(NULL);

    add_group_binding(group, first);
    bool complete = true;

    while (complete && parser->current_token.type == TokenComma) {
        complete = parse_group_binding(parser, group, keyword, first->binding.is_static);
    }

    if (!complete) {
        free_ast_node(group);

        return NULL;
    }

    if (parser->current_token.type != TokenEqual) {
        return defer_group(parser, group);
    }

    return finish_destructuring(parser, group, first->binding.token, keyword, first->binding.is_static);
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

    consume(parser, keyword.type);

    ASTNode* ast = parse_variable_binding(parser, keyword, is_static);

    if (!ast) {
        return NULL;
    }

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

static bool parse_assignment_target(Parser* parser, ASTNode* group)
{
    if (is_end_of_file(parser)) {
        return false;
    }

    Token token = parser->current_token;
    consume(parser, TokenIdentifier);

    ASTNode* target = create_identifier_node(token);
    push_vector_item(&group->compound.statements, target);

    return true;
}

ASTNode* parse_identifier_statement(Parser* parser)
{
    Lexer lexer = parser->lexer;
    Token next = scan_token(&lexer);

    if (next.type != TokenComma) {
        return parse_expression(parser);
    }

    Token first = parser->current_token;
    ASTNode* group = create_compound_node(NULL);
    bool complete = parse_assignment_target(parser, group);

    while (complete && parser->current_token.type == TokenComma) {
        consume(parser, TokenComma);
        complete = parse_assignment_target(parser, group);
    }

    if (!complete || is_end_of_file(parser)) {
        free_ast_node(group);

        return NULL;
    }

    return finish_destructuring(parser, group, first, parser->current_token, false);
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

    if (!parse_variable_type(parser, field)) {
        free_ast_node(field);

        return false;
    }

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
