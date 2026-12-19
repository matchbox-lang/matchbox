#ifndef AST_REFERENCE_H
#define AST_REFERENCE_H

#include "compiler/ast/ast.h"

void add_reference_origin(Vector* origins, ASTNode* origin);
bool apply_slice_reference_operator(ASTNode* ast, Token operator);
void apply_slice_type(ASTNode* ast, Type type, ReferenceType reference_type);
bool can_apply_slice_reference_operator(const ASTNode* ast, TokenType operator);
void convert_string_reference_to_slice(ASTNode* ast, Type type);
void copy_reference_origins(Vector* destination, Vector* source);
ASTNode* get_argument_reference_origin(ASTNode* argument);
ASTNode* get_reference_origin(const ASTNode* ast);
ASTNode* get_reference_origin_from_expression(ASTNode* ast);
ASTNode* get_reference_origin_or_self(ASTNode* symbol);
Vector* get_reference_origins(ASTNode* ast);
Vector* get_reference_origins_from_expression(ASTNode* ast);
ReferenceType get_reference_type(const ASTNode* ast);
size_t* get_shared_access_count(ASTNode* symbol);
bool has_exclusive_access(ASTNode* symbol);
bool is_reassignable_global_reference(const ASTNode* symbol);
void merge_reference_origins(Vector* destination, Vector* source);
void set_exclusive_access(ASTNode* symbol, bool active);
void set_expression_reference_type(ASTNode* ast, ReferenceType type);

#endif
