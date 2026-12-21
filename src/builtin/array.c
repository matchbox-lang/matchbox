#include "builtin/array.h"
#include "common/memory.h"
#include <string.h>

void builtin_copy_array(VM*, const FunctionObject*, Value* frame)
{
    const void* source = AS_POINTER(frame[0]);
    size_t size = AS_UNSIGNED(frame[1]);
    void* array = allocate_memory(size);

    memcpy(array, source, size);

    frame[-2] = POINTER_VALUE(array);
}

void builtin_create_array(VM*, const FunctionObject*, Value* frame)
{
    size_t size = AS_UNSIGNED(frame[0]);
    void* array = allocate_memory(size);

    frame[-2] = POINTER_VALUE(array);
}
