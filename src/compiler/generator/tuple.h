#ifndef GENERATOR_TUPLE_H
#define GENERATOR_TUPLE_H

#include "compiler/generator/expression.h"

Operand compile_tuple(Compiler* compiler, ASTNode* ast);
Operand compile_tuple_address(Compiler* compiler, ASTNode* ast);
Operand compile_tuple_index(Compiler* compiler, ASTNode* ast, bool reference);
void compile_tuple_index_assignment(Compiler* compiler, ASTNode* ast);
Operand compile_tuple_length(Compiler* compiler, ASTNode* ast, bool discard);
void emit_tuple_binary(Compiler* compiler, const BinaryOperation* operation, Operand result, Operand left,
    Operand right);
Operand emit_tuple_prefix(Compiler* compiler, TokenType operator_type, Type type, Operand source);
size_t get_tuple_element_offset(const TupleType* tuple, size_t index);

#endif
