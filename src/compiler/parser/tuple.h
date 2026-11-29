#ifndef PARSER_TUPLE_H
#define PARSER_TUPLE_H

#include "compiler/parser/parser.h"

bool is_tuple_initializer(Parser* parser);
ASTNode* parse_tuple_field(Parser* parser, ASTNode* source);
StringView parse_tuple_field_name(Parser* parser);
ASTNode* parse_tuple_initializer(Parser* parser);
ASTNode* parse_tuple_tail(Parser* parser, ASTNode* first, Token token, StringView name);
bool parse_tuple_type(Parser* parser, Type* type);

#endif
