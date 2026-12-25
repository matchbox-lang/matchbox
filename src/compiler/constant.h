#ifndef CONSTANT_H
#define CONSTANT_H

#include "compiler/ast/ast.h"

typedef struct ConstantValue
{
    uint64_t integer;
    double floating;
} ConstantValue;

ASTNode* create_constant_node(ConstantValue value, Type type, Token token);
bool evaluate_constant(const ASTNode* ast, ConstantValue* value);
bool evaluate_integer_constant(const ASTNode* ast, uint64_t* value);
bool is_redundant_integer_assignment(const ASTNode* assignment, const ASTNode* condition);
bool validate_string_slice_constant(const ASTNode* ast);

#endif
