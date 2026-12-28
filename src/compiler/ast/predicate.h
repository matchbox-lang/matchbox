#ifndef AST_PREDICATE_H
#define AST_PREDICATE_H

#include "compiler/ast/ast.h"

bool is_binding_node(const ASTNode* ast);
bool is_constant_index(const ASTNode* ast);
bool is_expression_statement(const ASTNode* ast);
bool is_function_call(const ASTNode* ast);
bool is_function_definition(const ASTNode* ast);
bool is_identifier(const ASTNode* ast);
bool is_index(const ASTNode* ast);
bool is_inline_array_index(const ASTNode* ast);
bool is_none(const ASTNode* ast);
bool is_parameter(const ASTNode* ast);
bool is_prefix(const ASTNode* ast);
bool is_prefix_operand(const ASTNode* ast);
bool is_tuple_literal(const ASTNode* ast);
bool is_tuple_value(const ASTNode* ast);
bool is_type_declaration(const ASTNode* ast);
bool is_variable_parameter(const ASTNode* ast);
bool is_variable_reference(const ASTNode* ast);
bool is_variable_type(const ASTNode* ast);

#endif
