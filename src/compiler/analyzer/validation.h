#ifndef VALIDATION_H
#define VALIDATION_H

#include "compiler/ast/ast.h"
#include <stddef.h>

void validate_constant_expression(const ASTNode* ast);
void validate_constant_expressions(const ASTNode* ast, size_t start);
void validate_reference_replacement(Type type, Token token, bool releases_allocation);

#endif
