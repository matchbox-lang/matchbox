#ifndef AST_OPTIMIZER_H
#define AST_OPTIMIZER_H

#include "compiler/ast/ast.h"
#include <stddef.h>

void mark_reachable_functions(Vector* nodes);
void optimize_ast(Vector* nodes);
void remove_discarded_reads(Vector* nodes);

#endif
