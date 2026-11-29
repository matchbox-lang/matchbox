#ifndef AST_OPTIMIZER_H
#define AST_OPTIMIZER_H

#include "compiler/ast/ast.h"
#include <stddef.h>

void mark_reachable_functions(Vector* nodes);
void optimize_ast(ASTNode* ast, size_t start);
void remove_discarded_reads(Vector* nodes, size_t start);

#endif
