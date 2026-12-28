#ifndef GENERATOR_ENUM_H
#define GENERATOR_ENUM_H

#include "common/enum_type.h"
#include "compiler/generator/operand.h"

void clear_enum_storage(Compiler* compiler, const EnumType* enumeration, ASTNode* binding, size_t offset);
Operand compile_enum_value(Compiler* compiler, ASTNode* ast);
void emit_enum_equality(Compiler* compiler, Type owner, Operand result, Operand left, Operand right);
size_t skip_inactive_variant(Compiler* compiler, Type type, Operand source, size_t index, int equal);

#endif
