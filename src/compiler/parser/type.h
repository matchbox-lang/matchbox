#ifndef PARSER_TYPE_H
#define PARSER_TYPE_H

#include "compiler/parser/parser.h"

void consume_type(Parser* parser);
bool parse_declared_type(Parser* parser, Type* type, ReferenceType* reference_type);
bool parse_dimensions(Parser* parser, Type* type);
ReferenceType parse_reference_type(Parser* parser);
ASTNode* parse_type_alias(Parser* parser);
ASTNode* parse_type_expression(Parser* parser);

#endif
