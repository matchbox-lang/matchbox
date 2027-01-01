#ifndef PARSER_EXPRESSION_H
#define PARSER_EXPRESSION_H

#include "compiler/parser/parser.h"

bool parse_default_value(Parser* parser, ASTNode** value);
ASTNode* parse_expression(Parser* parser);
ASTNode* parse_group_expression(Parser* parser);

#endif
