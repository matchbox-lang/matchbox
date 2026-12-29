#ifndef PARSER_H
#define PARSER_H

#include "compiler/ast/ast.h"
#include "compiler/lexer/lexer.h"
#include "compiler/lexer/token.h"

typedef struct Parser
{
    ASTNode* top_level;
    const char* path;
    struct Parser* parent;
    ASTNode* imports;
    ASTNode* file;
    ASTNode* files;
    ASTNode* type_group;
    GenericBindings* generic_bindings;
    size_t destructuring_count;
    size_t stack_size;
    Lexer lexer;
    Token current_token;
    Token previous_token;
} Parser;

void advance(Parser* parser);
void append_statement(Vector* nodes, ASTNode* statement);
void consume(Parser* parser, TokenType type);
void consume_statement_separator(Parser* parser, TokenType end_type);
_Noreturn void expected_expression_error(Token token);
_Noreturn void expected_token_error(TokenType type, Token token);
_Noreturn void expected_tokens_error(TokenType first_type, TokenType second_type, Token token);
void init_parser(Parser* parser, ASTNode* ast);
bool is_end_of_file(Parser* parser);
bool parse(Parser* parser, const char* source);
bool parse_braced_block(Parser* parser, ASTNode** block);
ASTNode* parse_statement(Parser* parser);
bool requires_statement_separator(Parser* parser);

#endif
