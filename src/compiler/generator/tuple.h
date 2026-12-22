#ifndef GENERATOR_TUPLE_H
#define GENERATOR_TUPLE_H

#include "compiler/generator/operand.h"

typedef struct TupleStorageElement
{
    Type type;
    ReferenceType reference;
    size_t offset;
} TupleStorageElement;

void clear_tuple_allocations(Compiler* compiler, Type type, ASTNode* binding, size_t offset);
Operand compile_tuple(Compiler* compiler, ASTNode* ast);
Operand compile_tuple_address(Compiler* compiler, ASTNode* ast);
Operand compile_tuple_binary(Compiler* compiler, ASTNode* ast, Type left_type, Type right_type);
Operand compile_tuple_copy(Compiler* compiler, ASTNode* ast, bool discard);
Operand compile_tuple_index(Compiler* compiler, ASTNode* ast, bool reference);
void compile_tuple_index_assignment(Compiler* compiler, ASTNode* ast);
Operand compile_tuple_length(Compiler* compiler, ASTNode* ast, bool discard);
Operand compile_zero_tuple(Compiler* compiler, Type type);
Operand emit_tuple_binary_value(Compiler* compiler, TokenType operator_type, Type left_type, Type right_type,
    Type result_type, Type operand_type, Operand left, Operand right);
void emit_tuple_cleanup(Compiler* compiler, Type type, int reg, OwnedMembers members);
Operand emit_tuple_copy(Compiler* compiler, const Builtin* builtin, Type type, Operand source);
Operand emit_tuple_prefix(Compiler* compiler, TokenType operator_type, Type type, Operand source);
size_t get_tuple_element_offset(const TupleType* tuple, size_t index);
TupleStorageElement get_tuple_storage_element(Type type, size_t index);
Operand load_tuple_slots(Compiler* compiler, Operand buffer, size_t offset, Type type);
void store_tuple_slots(Compiler* compiler, Operand buffer, Operand value, size_t offset);

#endif
