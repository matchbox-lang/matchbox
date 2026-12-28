#ifndef GENERATOR_AGGREGATE_H
#define GENERATOR_AGGREGATE_H

#include "compiler/generator/operand.h"

typedef struct MemberStorage
{
    Type type;
    ReferenceType reference;
    size_t offset;
} MemberStorage;

void clear_aggregate_allocations(Compiler* compiler, Type type, ASTNode* binding, size_t offset);
Operand compile_aggregate_binary(Compiler* compiler, ASTNode* ast, Type left_type, Type right_type);
Operand compile_aggregate_copy(Compiler* compiler, ASTNode* ast, bool discard);
bool compile_member(Compiler* compiler, Type type, Operand result, size_t index, ASTNode* expression);
Operand compile_zero_aggregate(Compiler* compiler, Type type);
Operand emit_aggregate_binary_value(Compiler* compiler, TokenType operator_type, Type left_type, Type right_type,
    Type result_type, Type operand_type, Operand left, Operand right);
void emit_aggregate_cleanup(Compiler* compiler, Type type, int reg, OwnedMembers members);
void emit_aggregate_cleanup_range(Compiler* compiler, Type type, int reg, OwnedMembers members,
    size_t start, size_t end);
Operand emit_aggregate_copy(Compiler* compiler, const Builtin* builtin, Type type, Operand source);
void emit_aggregate_operand_cleanup(Compiler* compiler, Operand operand, Type type);
MemberStorage get_member_storage(Type type, size_t index);

#endif
