#ifndef GENERATOR_OPCODE_H
#define GENERATOR_OPCODE_H

#include "common/type.h"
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

Opcode get_comparison_opcode(TypeKind kind, bool or_equal);
Opcode get_float_opcode(TypeKind kind, TokenType operator_type);
Opcode get_integer_opcode(TypeKind kind, IntegerOperation operation);
Opcode get_memory_load_opcode(Type type);
Opcode get_memory_store_opcode(Type type);
Opcode get_numeric_conversion_opcode(TypeKind source, TypeKind destination);
Opcode get_prefix_opcode(TokenType operator_type, TypeKind kind);
Opcode get_three_way_opcode(TypeKind kind, TokenType operator_type);
Opcode get_value_width_opcode(Opcode opcode64, Opcode opcode32);
Opcode get_width_opcode(TypeKind kind, Opcode opcode64, Opcode opcode32, Opcode opcode16, Opcode opcode8);

#endif
