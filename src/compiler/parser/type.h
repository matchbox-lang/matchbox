#ifndef PARSER_TYPE_H
#define PARSER_TYPE_H

#include "compiler/parser/parser.h"

void consume_type(Parser* parser);
bool is_parenthesized_initializer(Parser* parser);
bool parse_declared_type(Parser* parser, Type* type, ReferenceType* reference_type);
ASTNode* parse_parenthesized_initializer(Parser* parser);
ReferenceType parse_reference_type(Parser* parser);
ASTNode* parse_type_declaration(Parser* parser);
ASTNode* parse_type_expression(Parser* parser);

#endif
