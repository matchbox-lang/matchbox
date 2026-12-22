#ifndef GENERATOR_VALUE_OWNERSHIP_H
#define GENERATOR_VALUE_OWNERSHIP_H

#include "compiler/generator/operand.h"

bool can_own_appended_members(const Compiler* compiler, const ASTNode* ast);
bool can_own_string_array_members(const Compiler* compiler, const ASTNode* binding);
Operand compile_owned_expression(Compiler* compiler, ASTNode* ast, Type type);
void discard_typed_value(Compiler* compiler, Operand value, Type type);
void discard_value(Compiler* compiler, Operand value);
void emit_binding_cleanup(Compiler* compiler, ASTNode* binding);
bool is_allocation_value(Type type);
Operand own_value(Compiler* compiler, Operand value, Type type);
void record_binding_allocation(Compiler* compiler, ASTNode* binding, bool allocation);

#endif
