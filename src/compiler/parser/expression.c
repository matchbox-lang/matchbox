#include "compiler/parser/expression.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/reference.h"
#include "compiler/lexer/token.h"
#include "compiler/parser/array.h"
#include "compiler/parser/control_flow.h"
#include "compiler/parser/function.h"
#include "compiler/parser/literal.h"
#include "compiler/parser/match.h"
#include "compiler/parser/string.h"
#include "compiler/parser/tuple.h"
#include "compiler/parser/type.h"
#include "compiler/parser/variable.h"
#include "compiler/diagnostics.h"

typedef ASTNode* (*ParseOperand)(Parser* parser);
typedef bool (*IsBinaryOperator)(TokenType type);

static ASTNode* parse_prefix(Parser* parser);

static _Noreturn void expected_operand_error(Token token)
{
    fatal_token_error(token, "", "Expected operand but found ");
}

static ASTNode* parse_group_contents(Parser* parser, Token token)
{
    if (parser->current_token.type == TokenRparen) {
        return parse_tuple_tail(parser, NULL, token, (StringView){0});
    }

    StringView name = parse_tuple_field_name(parser);
    ASTNode* ast = parse_expression(parser);

    if (ast && (name.length || parser->current_token.type == TokenComma)) {
        return parse_tuple_tail(parser, ast, token, name);
    }

    return ast;
}

static ASTNode* finish_group_expression(Parser* parser, ASTNode* ast)
{
    if (!ast || is_end_of_file(parser)) {
        free_ast_node(ast);

        return NULL;
    }

    consume(parser, TokenRparen);

    return ast;
}

static ASTNode* parse_primary(Parser* parser)
{
    switch (parser->current_token.type) {
        case TokenLsquare:
            return parse_array(parser);
        case TokenKeywordTrue:
        case TokenKeywordFalse:
            return parse_boolean_literal_node(parser, parser->current_token);
        case TokenKeywordIf:
            return parse_conditional(parser, true);
        case TokenKeywordMatch:
            return parse_match(parser, true);
        case TokenKeywordI8:
        case TokenKeywordI16:
        case TokenKeywordI32:
        case TokenKeywordI64:
        case TokenKeywordU8:
        case TokenKeywordU16:
        case TokenKeywordU32:
        case TokenKeywordU64:
        case TokenKeywordIsize:
        case TokenKeywordUsize:
        case TokenKeywordF32:
        case TokenKeywordF64:
        case TokenKeywordChar:
        case TokenKeywordString:
        case TokenKeywordBool:
        case TokenKeywordVoid:
            return parse_type_expression(parser);
        case TokenStringLiteral:
            return parse_string_literal(parser);
        case TokenCharacterLiteral:
            return parse_character_literal(parser);
        case TokenIntegerLiteral:
            return parse_integer_literal_node(parser, parser->current_token);
        case TokenFloatLiteral:
            return parse_float_literal_node(parser, parser->current_token);
        case TokenBinaryLiteral:
            return parse_binary_literal_node(parser, parser->current_token);
        case TokenHexadecimalLiteral:
            return parse_hexadecimal_literal_node(parser, parser->current_token);
        case TokenOctalLiteral:
            return parse_octal_literal_node(parser, parser->current_token);
        case TokenLparen:
            return parse_group_expression(parser);
        case TokenIdentifier:
            return parse_identifier(parser);
        case TokenIncompleteInput:
        case TokenEof:
            return NULL;
        default:
            expected_expression_error(parser->current_token);
            return NULL;
    }
}

static ASTNode* parse_member_access(Parser* parser, ASTNode* source)
{
    consume(parser, TokenDot);

    if (is_end_of_file(parser)) {
        free_ast_node(source);

        return NULL;
    }

    Token token = parser->current_token;
    consume(parser, TokenIdentifier);

    bool is_call = source->type == ASTIdentifier && parser->current_token.type == TokenLparen;
    ASTNode* member = create_member_access_node(token, source, is_call);

    if (!is_call) {
        return member;
    }

    ASTNode* call = parse_function_call(parser);

    if (!call) {
        free_ast_node(member);

        return NULL;
    }

    call->function_call.callee = member;

    return call;
}

static ASTNode* parse_projection(Parser* parser, ASTNode* ast)
{
    if (parser->current_token.type == TokenDot) {
        return parse_member_access(parser, ast);
    }

    return parse_index(parser, ast);
}

static bool is_projection_token(TokenType type)
{
    return type == TokenLsquare || type == TokenDot;
}

static ASTNode* parse_postfix(Parser* parser)
{
    ASTNode* ast = parse_primary(parser);

    while (ast && is_projection_token(parser->current_token.type)) {
        ast = parse_projection(parser, ast);
    }

    if (!ast || ast->type != ASTIndex || !is_assignment_token(parser->current_token.type)) {
        return ast;
    }

    ast->type = ASTIndexAssignment;
    ast->index.operator = parser->current_token;

    consume(parser, parser->current_token.type);

    ast->index.value = parse_expression(parser);

    if (!ast->index.value) {
        free_ast_node(ast);

        return NULL;
    }

    return ast;
}

static ASTNode* parse_prefix_operand(Parser* parser, TokenType operator)
{
    Token token = parser->current_token;

    if (is_prefix_token(token.type)) {
        return parse_prefix(parser);
    }

    ASTNode* expr = parse_postfix(parser);

    if (!expr) {
        return NULL;
    }

    bool slice_operand = can_apply_slice_reference_operator(expr, operator);
    bool valid_operand = is_prefix(expr) || is_prefix_operand(expr) || slice_operand;

    if (!valid_operand) {
        expected_operand_error(token);
    }

    return expr;
}

static ASTNode* parse_prefix(Parser* parser)
{
    if (!is_prefix_token(parser->current_token.type)) {
        return parse_postfix(parser);
    }

    Token token = parser->current_token;

    consume(parser, token.type);

    ASTNode* expr = parse_prefix_operand(parser, token.type);

    if (!expr) {
        return NULL;
    }

    if (apply_slice_reference_operator(expr, token)) {
        return expr;
    }

    if (token.type == TokenMinus && expr->type == ASTInteger) {
        expr->integer_literal.type_id = (Type){.kind = infer_integer_literal_type(expr->integer_literal.value, true)};
    }

    return create_prefix_node(token, expr);
}

static ASTNode* parse_exponent(Parser* parser)
{
    ASTNode* expr = parse_prefix(parser);
    Token token = parser->current_token;

    if (token.type == TokenPower) {
        consume(parser, token.type);
        expr = create_binary_node(expr, parse_exponent(parser), token);
    }

    return expr;
}

static ASTNode* parse_binary_expression(Parser* parser, ParseOperand parse_operand, IsBinaryOperator is_operator)
{
    ASTNode* expression = parse_operand(parser);
    Token token = parser->current_token;

    while (is_operator(token.type)) {
        consume(parser, token.type);

        ASTNode* right = parse_operand(parser);
        expression = create_binary_node(expression, right, token);
        token = parser->current_token;
    }

    return expression;
}

static ASTNode* parse_factor(Parser* parser)
{
    return parse_binary_expression(parser, parse_exponent, is_factor_token);
}

static ASTNode* parse_term(Parser* parser)
{
    return parse_binary_expression(parser, parse_factor, is_term_token);
}

static ASTNode* parse_shift(Parser* parser)
{
    return parse_binary_expression(parser, parse_term, is_shift_token);
}

static ASTNode* parse_comparison(Parser* parser)
{
    return parse_binary_expression(parser, parse_shift, is_comparison_token);
}

static ASTNode* parse_equality(Parser* parser)
{
    return parse_binary_expression(parser, parse_comparison, is_equality_token);
}

static bool is_bitwise_and_operator(TokenType type)
{
    return type == TokenAmpersand;
}

static ASTNode* parse_bitwise_and(Parser* parser)
{
    return parse_binary_expression(parser, parse_equality, is_bitwise_and_operator);
}

static bool is_bitwise_xor_operator(TokenType type)
{
    return type == TokenCircumflex;
}

static ASTNode* parse_bitwise_xor(Parser* parser)
{
    return parse_binary_expression(parser, parse_bitwise_and, is_bitwise_xor_operator);
}

static bool is_bitwise_or_operator(TokenType type)
{
    return type == TokenPipe;
}

static ASTNode* parse_bitwise_or(Parser* parser)
{
    return parse_binary_expression(parser, parse_bitwise_xor, is_bitwise_or_operator);
}

static bool is_boolean_and_operator(TokenType type)
{
    return type == TokenKeywordAnd;
}

static ASTNode* parse_boolean_and(Parser* parser)
{
    return parse_binary_expression(parser, parse_bitwise_or, is_boolean_and_operator);
}

static bool is_boolean_or_operator(TokenType type)
{
    return type == TokenKeywordOr;
}

static ASTNode* parse_boolean_or(Parser* parser)
{
    return parse_binary_expression(parser, parse_boolean_and, is_boolean_or_operator);
}

bool parse_default_value(Parser* parser, ASTNode** value)
{
    if (parser->current_token.type != TokenEqual) {
        return true;
    }

    Token token = parser->current_token;
    token.type = TokenKeywordConst;
    consume(parser, TokenEqual);

    ASTNode* expression = parse_expression(parser);

    if (!expression) {
        return false;
    }

    *value = create_prefix_node(token, expression);

    return true;
}

ASTNode* parse_expression(Parser* parser)
{
    return parse_boolean_or(parser);
}

ASTNode* parse_group_expression(Parser* parser)
{
    if (is_parenthesized_initializer(parser)) {
        return parse_parenthesized_initializer(parser);
    }

    Token token = parser->current_token;

    consume(parser, TokenLparen);

    ASTNode* ast = parse_group_contents(parser, token);

    return finish_group_expression(parser, ast);
}
