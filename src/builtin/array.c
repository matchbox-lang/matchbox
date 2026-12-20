#include "builtin/array.h"
#include "common/memory.h"
#include "common/vector.h"
#include "runtime/module_object.h"
#include "vm/vm.h"
#include <string.h>

void builtin_copy_array(VM* vm, const FunctionObject*, Value* frame)
{
    const void* source = AS_POINTER(frame[0]);
    size_t size = AS_UNSIGNED(frame[1]);
    void* array = allocate_memory(size);

    push_vector_item(&vm->module->arrays, array);
    memcpy(array, source, size);

    frame[-2] = POINTER_VALUE(array);
}

void builtin_create_array(VM* vm, const FunctionObject*, Value* frame)
{
    size_t size = AS_UNSIGNED(frame[0]);
    void* array = allocate_memory(size);

    push_vector_item(&vm->module->arrays, array);

    frame[-2] = POINTER_VALUE(array);
}
