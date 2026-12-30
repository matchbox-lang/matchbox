#ifndef PARSER_TUPLE_H
#define PARSER_TUPLE_H

#include "common/tuple_type.h"
#include "compiler/parser/parser.h"

bool parse_tuple_element_type(Parser* parser, TupleElement* element, bool require_name);
StringView parse_tuple_field_name(Parser* parser);
ASTNode* parse_tuple_tail(Parser* parser, ASTNode* first, Token token, StringView name);
bool parse_tuple_type_tail(Parser* parser, Type* type, const TupleElement* first);
bool parse_type_block(Parser* parser, Type* type);

#endif
