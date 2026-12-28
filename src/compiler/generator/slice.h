#ifndef GENERATOR_SLICE_H
#define GENERATOR_SLICE_H

#include "compiler/generator/operand.h"
#include <stddef.h>

typedef struct Slice
{
    void* data;
    size_t length;
} Slice;

Operand compile_slice(Compiler* compiler, ASTNode* ast);
Operand compile_slice_length(Compiler* compiler, ASTNode* ast, bool discard);
Operand compile_string_slice_comparison(Compiler* compiler, ASTNode* ast);
Operand emit_string_slice(Compiler* compiler, Operand buffer);

#endif
