#ifndef GENERATOR_OPERAND_H
#define GENERATOR_OPERAND_H

#include "compiler/compiler.h"
#include <stdbool.h>
#include <stddef.h>

typedef enum OwnedMembers
{
    OwnedMembersArrays,
    OwnedMembersConcatenated,
    OwnedMembersNone
} OwnedMembers;

typedef struct Operand
{
    int reg;
    bool temporary;
    size_t slots;
    bool pair;
    bool allocation;
    OwnedMembers owned_members;
} Operand;

int allocate_register(Compiler* compiler);
int allocate_registers(Compiler* compiler, size_t count);
void check_register_count(Compiler* compiler, int count);
Operand dereference_operand(Compiler* compiler, Operand operand, Type type);
_Noreturn void function_register_index_overflow_error(const char* name);
ASTNode* get_current_function_definition(Compiler* compiler);
bool is_compiling_top_level(Compiler* compiler);
Operand make_operand(int reg, bool temporary);
Operand make_slice_operand(int reg, bool temporary);
Operand make_typed_operand(int reg, bool temporary, Type type);
Operand make_wide_operand(int reg, bool temporary);
Operand materialize_operand(Compiler* compiler, Operand operand);
Operand no_operand(void);
void release_operand(Compiler* compiler, Operand operand);
void release_pointer_padding(Compiler* compiler);
int release_register(Compiler* compiler);
void reserve_pointer_padding(Compiler* compiler);
int select_binary_destination(Compiler* compiler, Operand left, Operand right, size_t slots);

#endif
