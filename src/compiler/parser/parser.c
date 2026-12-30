#include "compiler/parser/parser.h"
#include "common/vector.h"
#include "compiler/ast/ast.h"
#include "compiler/lexer/literal.h"
#include "compiler/parser/control_flow.h"
#include "compiler/parser/expression.h"
#include "compiler/parser/function.h"
#include "compiler/parser/match.h"
#include "compiler/parser/namespace.h"
#include "compiler/parser/test_block.h"
#include "compiler/parser/type.h"
#include "compiler/parser/variable.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"
#include <stdint.h>
#include <string.h>

#define MAX_STACK_SIZE (1u << 30)
#define MIN_STACK_SIZE 1024u

static void validate_file_declaration(const ASTNode* ast, Token modifier)
{
    if (!ast) {
        return;
    }

    switch (ast->type) {
        case ASTBinding:
        case ASTCompound:
        case ASTFunctionDefinition:
        case ASTEnumDeclaration:
        case ASTTypeDeclaration:
            return;
        default:
            semantic_error("Expected a file declaration", modifier);
    }
}

static ASTNode* parse_file_statement(Parser* parser)
{
    Token token = parser->current_token;

    if (token.type == TokenKeywordUse) {
        return parse_use(parser);
    }

    if (token.type != TokenKeywordPrivate && token.type != TokenKeywordInternal) {
        return parse_statement(parser);
    }

    advance(parser);
    
    ASTNode* ast = parse_statement(parser);

    validate_file_declaration(ast, token);

    return ast;
}

static uint64_t decode_stack_size(Token token)
{
    switch (token.type) {
        case TokenIntegerLiteral:
            return decode_decimal_literal(token);
        case TokenBinaryLiteral:
            return decode_binary_literal(token);
        case TokenOctalLiteral:
            return decode_octal_literal(token);
        case TokenHexadecimalLiteral:
            return decode_hexadecimal_literal(token);
        default:
            expected_token_error(TokenIntegerLiteral, token);
    }
}

static void validate_directive(const Parser* parser, Token name)
{
    if (name.length != 9 || memcmp(name.chars, "stacksize", 9) != 0) {
        semantic_error("Unknown compiler directive", name);
    }

    if (parser->parent) {
        semantic_error("Stack size must be set in the main file", name);
    }

    if (parser->stack_size) {
        semantic_error("Stack size already specified", name);
    }
}

static bool parse_directive(Parser* parser)
{
    advance(parser);

    Token name = parser->current_token;

    consume(parser, TokenIdentifier);
    validate_directive(parser, name);
    consume(parser, TokenLparen);

    if (is_end_of_file(parser)) {
        return false;
    }

    Token size = parser->current_token;
    uint64_t bytes = decode_stack_size(size);

    if (bytes > MAX_STACK_SIZE) {
        semantic_error("Stack size cannot exceed 1 GiB (1073741824 bytes)", size);
    }

    if (bytes < MIN_STACK_SIZE) {
        semantic_error("Stack size must be at least 1 KiB (1024 bytes)", size);
    }

    advance(parser);

    if (is_end_of_file(parser)) {
        return false;
    }

    consume(parser, TokenRparen);
    consume_statement_separator(parser, TokenEof);
    parser->stack_size = (size_t)bytes;

    return true;
}

static bool parse_next_statement(Parser* parser, Vector* nodes, TokenType type)
{
    if (type == TokenEof && parser->current_token.type == TokenHash) {
        return parse_directive(parser);
    }

    bool file = type == TokenEof;
    bool is_private = parser->current_token.type == TokenKeywordPrivate;
    ASTNode* statement = file ? parse_file_statement(parser) : parse_statement(parser);

    if (!statement) {
        return false;
    }

    consume_statement_separator(parser, type);
    size_t start = nodes->count;

    append_statement(nodes, statement);

    for (size_t i = start; is_private && i < nodes->count; i++) {
        set_declaration_private(nodes->data[i]);
    }

    return true;
}

static bool parse_statements(Parser* parser, Vector* nodes, TokenType type)
{
    bool complete = true;

    while (complete && parser->current_token.type != type) {
        complete = parser->current_token.type != TokenIncompleteInput && parse_next_statement(parser, nodes, type);
    }

    return complete;
}

void advance(Parser* parser)
{
    parser->previous_token = parser->current_token;
    parser->current_token = scan_token(&parser->lexer);
}

void append_statement(Vector* nodes, ASTNode* statement)
{
    if (statement->type != ASTCompound || !statement->compound.flatten) {
        push_vector_item(nodes, statement);

        return;
    }

    Vector* bindings = &statement->compound.statements;

    for (size_t i = 0; i < bindings->count; i++) {
        push_vector_item(nodes, bindings->data[i]);
    }

    bindings->count = 0;

    free_ast_node(statement);
}

void consume(Parser* parser, TokenType type)
{
    if (parser->current_token.type != type) {
        expected_token_error(type, parser->current_token);
    }

    advance(parser);
}

void consume_statement_separator(Parser* parser, TokenType end_type)
{
    bool same_line_statement = parser->current_token.type != end_type && requires_statement_separator(parser);

    if (same_line_statement || parser->current_token.type == TokenSemicolon) {
        consume(parser, TokenSemicolon);
    }
}

_Noreturn void expected_expression_error(Token token)
{
    fatal_token_error(token, "", "Expected expression but found ");
}

_Noreturn void expected_token_error(TokenType type, Token token)
{
    const char* type_name = get_token_type_name(type);

    fatal_token_error(token, "", "Expected %s but found ", type_name);
}

_Noreturn void expected_tokens_error(TokenType first_type, TokenType second_type, Token token)
{
    const char* first_name = get_token_type_name(first_type);
    const char* second_name = get_token_type_name(second_type);

    fatal_token_error(token, "", "Expected %s or %s but found ", first_name, second_name);
}

void init_parser(Parser* parser, ASTNode* ast)
{
    *parser = (Parser){.top_level = ast};
}

bool is_end_of_file(Parser* parser)
{
    return parser->current_token.type == TokenIncompleteInput || parser->current_token.type == TokenEof;
}

bool parse(Parser* parser, const char* source)
{
    parser->stack_size = 0;
    parser->imports = parser->top_level->compound.scope->imports;
    init_lexer(&parser->lexer, source);
    advance(parser);

    bool complete = parse_statements(parser, &parser->top_level->compound.statements, TokenEof);

    return complete && parser->current_token.type != TokenIncompleteInput;
}

bool parse_braced_block(Parser* parser, ASTNode** block)
{
    *block = NULL;

    if (is_end_of_file(parser)) {
        return false;
    }

    consume(parser, TokenLbrace);

    *block = create_compound_node(NULL);
    bool complete = parse_statements(parser, &(*block)->compound.statements, TokenRbrace);

    if (!complete || is_end_of_file(parser)) {
        return false;
    }

    consume(parser, TokenRbrace);

    return true;
}

ASTNode* parse_statement(Parser* parser)
{
    switch (parser->current_token.type) {
        case TokenIdentifier:
            return parse_identifier_statement(parser);
        case TokenKeywordAlias:
        case TokenKeywordEnum:
        case TokenKeywordType:
            return parse_type_declaration(parser);
        case TokenKeywordFunc:
            return parse_function_definition(parser);
        case TokenKeywordTest:
            return parse_test_block(parser);
        case TokenKeywordConst:
            return parse_constant_statement(parser);
        case TokenKeywordStatic:
        case TokenKeywordLet:
        case TokenKeywordVar:
            return parse_binding(parser);
        case TokenKeywordReturn:
            return parse_return_statement(parser);
        case TokenKeywordFor:
            return parse_for_statement(parser);
        case TokenKeywordBreak:
        case TokenKeywordContinue:
            return parse_loop_control(parser);
        case TokenKeywordWhile:
            return parse_while_statement(parser);
        case TokenKeywordIf:
            return parse_conditional(parser, false);
        case TokenKeywordMatch:
            return parse_match(parser, false);
        default:
            return parse_expression(parser);
    }
}

bool requires_statement_separator(Parser* parser)
{
    if (is_end_of_file(parser) || parser->previous_token.type == TokenRbrace) {
        return false;
    }

    return parser->current_token.line == parser->previous_token.line;
}
