#ifndef GENERATOR_H
#define GENERATOR_H

#include "compiler/generator/operand.h"

void compile_block_level_statements(Compiler* compiler, Vector* nodes);
void compile_block_with_binding(Compiler* compiler, ASTNode* binding, Vector* nodes);
void compile_block_with_bindings(Compiler* compiler, const Vector* bindings, Vector* nodes);
Operand compile_expression(Compiler* compiler, ASTNode* ast, bool discard);
void compile_global_cleanup(Compiler* compiler, Vector* nodes);
Operand compile_reference_expression(Compiler* compiler, ASTNode* ast);
void compile_repl_statements(Compiler* compiler, Vector* nodes);
Operand compile_statement(Compiler* compiler, ASTNode* ast, bool discard);
void compile_top_level_statements(Compiler* compiler, Vector* nodes);

#endif
