#ifndef PARSER_VARIABLE_H
#define PARSER_VARIABLE_H

#include "compiler/parser/parser.h"

ASTNode* parse_binding(Parser* parser);
ASTNode* parse_constant_statement(Parser* parser);
ASTNode* parse_identifier(Parser* parser);
ASTNode* parse_identifier_statement(Parser* parser);
bool parse_static_field(Parser* parser, Type* type);
bool parse_variable_type(Parser* parser, ASTNode* ast);

#endif
