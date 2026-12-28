#ifndef PARSER_MATCH_H
#define PARSER_MATCH_H

#include "compiler/parser/parser.h"

ASTNode* parse_conditional_match(Parser* parser, Token token, bool expression);
ASTNode* parse_match(Parser* parser, bool expression);

#endif
