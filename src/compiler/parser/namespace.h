#ifndef PARSER_NAMESPACE_H
#define PARSER_NAMESPACE_H

#include "compiler/parser/parser.h"

void consume_identifier(Parser* parser);
ASTNode* parse_use(Parser* parser);

#endif
