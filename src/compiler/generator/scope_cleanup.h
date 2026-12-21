#ifndef GENERATOR_SCOPE_CLEANUP_H
#define GENERATOR_SCOPE_CLEANUP_H

#include "compiler/compiler.h"

struct BlockCleanup
{
    const BlockCleanup* previous;
    const Vector* nodes;
    size_t count;
};

void emit_scope_cleanup(Compiler* compiler, const BlockCleanup* limit);

#endif
