#ifndef GENERATOR_H
#define GENERATOR_H

#include "compiler/generator/operand.h"

void compile_block_level_statements(Compiler* compiler, Vector* nodes);
Operand compile_expression(Compiler* compiler, ASTNode* ast, bool discard);
Operand compile_reference_expression(Compiler* compiler, ASTNode* ast);
void compile_repl_statements(Compiler* compiler, Vector* nodes);
Operand compile_statement(Compiler* compiler, ASTNode* ast, bool discard);
void compile_top_level_statements(Compiler* compiler, Vector* nodes);
_Noreturn void global_index_overflow_error(void);

#endif
