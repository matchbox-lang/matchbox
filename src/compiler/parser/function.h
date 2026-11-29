#ifndef PARSER_FUNCTION_H
#define PARSER_FUNCTION_H

#include "compiler/parser/parser.h"

bool parse_argument_list(Parser* parser, Vector* args);
bool parse_function_body(Parser* parser, ASTNode* ast);
ASTNode* parse_function_call(Parser* parser);
ASTNode* parse_function_definition(Parser* parser);
ASTNode* parse_function_specialization(ASTNode* template, Vector* types);
ASTNode* parse_return_statement(Parser* parser);

#endif
