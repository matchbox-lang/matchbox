#include "compiler/parser/match.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/match.h"
#include "compiler/parser/control_flow.h"
#include "compiler/parser/expression.h"
#include "compiler/parser/namespace.h"
#include "compiler/parser/variable.h"
#include "compiler/diagnostics.h"
#include "runtime/string_object.h"

static bool is_match_branch_end(Parser* parser)
{
    return is_match_arm_end_token(parser->current_token.type) || is_end_of_file(parser);
}

static void consume_match_statement_separator(Parser* parser)
{
    bool same_line_statement = !is_match_branch_end(parser) && requires_statement_separator(parser);

    if (same_line_statement || parser->current_token.type == TokenSemicolon) {
        consume(parser, TokenSemicolon);
    }
}

static bool parse_match_branch_statement(Parser* parser, ASTNode* branch, bool expression)
{
    if (!parse_branch_statement(parser, branch, expression)) {
        return false;
    }

    consume_match_statement_separator(parser);

    return true;
}

static ASTNode* parse_match_branch(Parser* parser, bool expression)
{
    ASTNode* branch = create_compound_node(NULL);

    if (is_end_of_file(parser)) {
        free_ast_node(branch);

        return NULL;
    }

    if (is_match_arm_end_token(parser->current_token.type)) {
        free_ast_node(branch);
        expected_expression_error(parser->current_token);
    }

    while (!is_match_branch_end(parser)) {
        if (!parse_match_branch_statement(parser, branch, expression)) {
            free_ast_node(branch);

            return NULL;
        }
    }

    return branch;
}

static bool is_match_binding(Parser* parser)
{
    if (parser->current_token.type != TokenIdentifier) {
        return false;
    }

    Lexer lexer = parser->lexer;
    Token next = scan_token(&lexer);

    return next.type == TokenColon || next.type == TokenKeywordIf;
}

static ASTNode* parse_match_binding(Parser* parser)
{
    Token token = parser->current_token;
    StringObject* id = copy_string_object(token.chars, token.length);
    ASTNode* binding = create_binding_node(token, id, BindingFixed);

    consume(parser, TokenIdentifier);

    return binding;
}

static bool starts_variant_pattern(Parser lookahead, bool conditional)
{
    if (lookahead.current_token.type != TokenIdentifier) {
        return false;
    }

    consume_identifier(&lookahead);

    if (lookahead.current_token.type == TokenDot) {
        advance(&lookahead);
        advance(&lookahead);
    }

    if (conditional && lookahead.current_token.type == TokenEqual) {
        return true;
    }

    if (lookahead.current_token.type != TokenLparen) {
        return false;
    }

    Token binding = scan_token(&lookahead.lexer);

    if (binding.type == TokenKeywordVar || binding.type == TokenKeywordLet) {
        return true;
    }

    Token colon = scan_token(&lookahead.lexer);

    return binding.type == TokenIdentifier && colon.type == TokenColon;
}

static ASTNode* parse_variant_name(Parser* parser)
{
    consume_identifier(parser);
    Token name = parser->previous_token;

    if (parser->current_token.type == TokenEqual) {
        return create_identifier_node(name);
    }

    if (parser->current_token.type != TokenDot) {
        return create_function_call_node(name);
    }

    consume(parser, TokenDot);

    Token variant = parser->current_token;
    consume(parser, TokenIdentifier);

    ASTNode* target = create_identifier_node(name);

    if (parser->current_token.type == TokenEqual) {
        return create_member_access_node(variant, target, false);
    }

    ASTNode* pattern = create_function_call_node(variant);
    pattern->function_call.callee = create_member_access_node(variant, target, true);

    return pattern;
}

static ASTNode* parse_variant_binding(Parser* parser)
{
    consume(parser, TokenLparen);

    TokenType modifier = parser->current_token.type;
    bool explicit_binding = modifier == TokenKeywordVar || modifier == TokenKeywordLet;

    if (explicit_binding) {
        consume(parser, modifier);
    }

    if (is_end_of_file(parser)) {
        return NULL;
    }

    ASTNode* binding = parse_match_binding(parser);
    binding->binding.binding_type = modifier == TokenKeywordVar ? BindingMutable : BindingFixed;

    bool typed = parser->current_token.type == TokenColon;
    bool complete = !typed || parse_variable_type(parser, binding);

    if (!complete || is_end_of_file(parser)) {
        free_ast_node(binding);

        return NULL;
    }

    consume(parser, TokenRparen);

    return binding;
}

static bool parse_match_guard(Parser* parser, MatchArm* arm)
{
    if (parser->current_token.type != TokenKeywordIf) {
        return true;
    }

    arm->guard_token = parser->current_token;

    consume(parser, TokenKeywordIf);

    arm->guard = parse_expression(parser);

    return arm->guard != NULL;
}

static bool parse_variant_pattern(Parser* parser, MatchArm* arm)
{
    arm->pattern = parse_variant_name(parser);

    if (parser->current_token.type == TokenEqual) {
        return true;
    }

    arm->binding = parse_variant_binding(parser);

    return arm->binding != NULL;
}

static bool parse_match_pattern(Parser* parser, MatchArm* arm, bool has_subject, bool conditional)
{
    if (is_wildcard_token(parser->current_token)) {
        consume(parser, TokenIdentifier);

        return true;
    }

    if (has_subject && starts_variant_pattern(*parser, conditional)) {
        return parse_variant_pattern(parser, arm);
    }

    if (has_subject && is_match_binding(parser)) {
        arm->binding = parse_match_binding(parser);

        return true;
    }

    arm->pattern = parse_expression(parser);

    return arm->pattern != NULL;
}

static bool parse_match_arm(Parser* parser, ASTNode* ast)
{
    consume(parser, TokenKeywordCase);

    MatchArm* arm = create_match_arm(ast);
    bool complete = parse_match_pattern(parser, arm, ast->match.subject != NULL, false);

    if (!complete || is_end_of_file(parser)) {
        return false;
    }

    if (!parse_match_guard(parser, arm)) {
        return false;
    }

    consume(parser, TokenColon);
    arm->branch = parse_match_branch(parser, ast->match.expression);

    return arm->branch != NULL;
}

static ASTNode* parse_case_subject(Parser* parser, MatchArm* arm)
{
    consume(parser, TokenKeywordCase);

    if (!parse_match_pattern(parser, arm, true, true) || is_end_of_file(parser)) {
        return NULL;
    }

    consume(parser, TokenEqual);

    return parse_expression(parser);
}

static ASTNode* parse_optional_subject(Parser* parser, MatchArm* arm)
{
    Token keyword = parser->current_token;
    Parser lookahead = *parser;
    advance(&lookahead);

    if (lookahead.current_token.type == TokenIdentifier) {
        consume_identifier(&lookahead);
    }

    if (lookahead.current_token.type == TokenLparen || lookahead.current_token.type == TokenDot) {
        semantic_error("Use if case for an explicit variant pattern", keyword);
    }

    ASTNode* binding = parse_binding(parser);
    arm->binding = binding;

    if (!binding) {
        return NULL;
    }

    if (binding->type != ASTBinding || binding->binding.expr->type == ASTNone) {
        semantic_error("Expected a single binding with an initializer", keyword);
    }

    ASTNode* subject = binding->binding.expr;
    binding->binding.expr = NULL;

    return subject;
}

ASTNode* parse_conditional_match(Parser* parser, Token token, bool expression)
{
    bool explicit_case = parser->current_token.type == TokenKeywordCase;
    ASTNode* ast = create_match_node(explicit_case ? parser->current_token : token);
    MatchArm* arm = create_match_arm(ast);

    ast->match.expression = expression;
    ast->match.subject = explicit_case ? parse_case_subject(parser, arm) : parse_optional_subject(parser, arm);

    if (!ast->match.subject) {
        free_ast_node(ast);

        return NULL;
    }

    return ast;
}

ASTNode* parse_match(Parser* parser, bool expression)
{
    Token token = parser->current_token;
    consume(parser, TokenKeywordMatch);

    ASTNode* ast = create_match_node(token);
    ast->match.expression = expression;

    if (parser->current_token.type != TokenLbrace) {
        ast->match.subject = parse_expression(parser);
    }

    if (is_end_of_file(parser)) {
        free_ast_node(ast);

        return NULL;
    }

    consume(parser, TokenLbrace);
    
    while (parser->current_token.type == TokenKeywordCase) {
        if (!parse_match_arm(parser, ast)) {
            free_ast_node(ast);

            return NULL;
        }
    }

    if (is_end_of_file(parser)) {
        free_ast_node(ast);

        return NULL;
    }

    consume(parser, TokenRbrace);

    return ast;
}
