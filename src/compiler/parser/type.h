#ifndef PARSER_TYPE_H
#define PARSER_TYPE_H

#include "compiler/parser/parser.h"

ASTNode* parse_type_alias(Parser* parser);
void consume_type(Parser* parser);
ReferenceType parse_reference_type(Parser* parser);
ASTNode* parse_type_expression(Parser* parser);
StringView parse_tuple_field_name(Parser* parser);
bool is_tuple_initializer(Parser* parser);
ASTNode* parse_tuple_initializer(Parser* parser);
bool parse_dimensions(Parser* parser, Type* type);
bool parse_declared_type(Parser* parser, Type* type, ReferenceType* reference_type);
bool parse_function_return_type(Parser* parser, ASTNode* ast);
bool parse_variable_type(Parser* parser, ASTNode* ast);

#endif
