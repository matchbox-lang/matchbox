#ifndef GENERATOR_VARIABLE_H
#define GENERATOR_VARIABLE_H

#include "compiler/generator/operand.h"

void clear_tuple_storage_slot(Compiler* compiler, ASTNode* binding, size_t offset);
void compile_assignment(Compiler* compiler, ASTNode* ast);
void compile_binding(Compiler* compiler, ASTNode* ast);
Operand compile_identifier(Compiler* compiler, ASTNode* ast);
int get_local_position(Compiler* compiler, ASTNode* ast);
bool is_direct_variable(Compiler* compiler, ASTNode* ast);
Operand load_tuple_storage(Compiler* compiler, ASTNode* binding, size_t offset, Type type);
Operand load_variable_value(Compiler* compiler, ASTNode* symbol);
Operand move_binding_allocation(Compiler* compiler, ASTNode* binding, Operand value);
Operand reference_variable(Compiler* compiler, ASTNode* ast);
void store_tuple_storage(Compiler* compiler, ASTNode* binding, size_t offset, Operand value);

#endif
