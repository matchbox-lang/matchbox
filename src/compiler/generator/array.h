#ifndef GENERATOR_ARRAY_H
#define GENERATOR_ARRAY_H

#include "compiler/generator/operand.h"

Operand compile_array(Compiler* compiler, ASTNode* ast);
Operand compile_array_binary(Compiler* compiler, ASTNode* ast, Type left_type, Type right_type);
void compile_array_compound_assignment(Compiler* compiler, ASTNode* ast);
Operand compile_array_copy(Compiler* compiler, ASTNode* ast, bool discard);
Operand compile_array_index(Compiler* compiler, ASTNode* ast);
Operand compile_array_length(Compiler* compiler, ASTNode* ast, bool discard);
Operand compile_array_prefix(Compiler* compiler, ASTNode* ast, Type type);
bool compile_inline_array_store(Compiler* compiler, Operand buffer, size_t offset, ASTNode* expression, Type type);
Operand emit_array_binary(Compiler* compiler, TokenType operator_type, Type left_type, Type right_type,
    Type result_type, Type operand_type, Operand left, Operand right);
Operand emit_array_copy(Compiler* compiler, const Builtin* definition, Type type, Operand source, bool discard);
void emit_array_members_cleanup(Compiler* compiler, Type type, int reg, OwnedMembers members);
Operand emit_array_prefix(Compiler* compiler, TokenType operator_type, Type type, Operand source);

#endif
