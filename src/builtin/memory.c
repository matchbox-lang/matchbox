#include "builtin/memory.h"
#include "common/memory.h"

void builtin_free(VM*, const FunctionObject*, Value* frame)
{
    void* allocation = AS_POINTER(frame[0]);

    free_memory(allocation);
}
