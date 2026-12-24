#ifndef GENERATOR_MEMORY_H
#define GENERATOR_MEMORY_H

#include "compiler/generator/operand.h"
#include "vm/opcode.h"

void advance_offset(Compiler* compiler, Operand offset, size_t stride);
void emit_free(Compiler* compiler, int reg);
void emit_memory_access(Compiler* compiler, Opcode opcode, int value, int buffer, size_t offset);
Operand load_memory_slots(Compiler* compiler, Operand buffer, size_t offset, Type type);
Operand load_memory_value(Compiler* compiler, Operand buffer, Operand offset, Type type);
void store_memory_slots(Compiler* compiler, Operand buffer, Operand value, size_t offset);
void store_memory_value(Compiler* compiler, Operand buffer, Operand value, size_t offset, Type type);
void store_memory_value_at_offset(Compiler* compiler, Operand buffer, Operand value, Operand offset, Type type);
void store_reference_value(Compiler* compiler, Operand reference, Operand value, Type type);

#endif
