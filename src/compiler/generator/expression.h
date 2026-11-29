#ifndef GENERATOR_EXPRESSION_H
#define GENERATOR_EXPRESSION_H

#include "compiler/generator/operand.h"
#include "compiler/lexer/token.h"
#include "vm/opcode.h"

typedef enum IntegerOperation
{
    IntAdd,
    IntSub,
    IntMul,
    IntDiv,
    IntRem,
    IntBand,
    IntBor,
    IntBxor,
    IntBnot,
    IntLsl,
    IntLsr,
    IntNeg
} IntegerOperation;

typedef struct BinaryOperation
{
    TokenType operator_type;
    Type left_type;
    Type right_type;
    Type operand_type;
    Type result_type;
} BinaryOperation;

Operand compile_binary(Compiler* compiler, ASTNode* ast);
Operand compile_comparison_operand(Compiler* compiler, ASTNode* ast, Type type);
Operand compile_prefix(Compiler* compiler, ASTNode* ast);
Operand emit_binary_operands(Compiler* compiler, IntegerOperation operation, Type type, Operand left, Operand right);
Operand emit_binary_operator(Compiler* compiler, TokenType operator_type, Type type, Operand left, Operand right);
Operand emit_comparison(Compiler* compiler, Opcode opcode, Operand left, Operand right);
Operand emit_element_binary(Compiler* compiler, const BinaryOperation* operation, Operand left, Operand right);
Operand emit_float_operands(Compiler* compiler, Opcode opcode, Type type, Operand left, Operand right);
Operand emit_immediate_comparison(Compiler* compiler, Opcode opcode, Operand left, Operand right);
Operand emit_numeric_comparison(Compiler* compiler, TokenType operator_type, Type type, Operand left, Operand right);
Operand emit_prefix_operand(Compiler* compiler, TokenType operator_type, Type type, Operand operand);
Operand emit_value_copy(Compiler* compiler, const Builtin* builtin, Type type, Operand source);
Opcode get_float_opcode(Type type, TokenType operator_type);
Opcode get_integer_opcode(Type type, IntegerOperation operation);
Opcode get_three_way_opcode(Type type, TokenType operator_type);
Opcode get_width_opcode(Type type, Opcode opcode64, Opcode opcode32, Opcode opcode16, Opcode opcode8);
Operand normalize_integer_operand(Compiler* compiler, Operand operand, Type type);

#endif
