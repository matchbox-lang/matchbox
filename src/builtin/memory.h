#ifndef BUILTIN_MEMORY_H
#define BUILTIN_MEMORY_H

#include "runtime/function_object.h"

void builtin_free(VM* vm, const FunctionObject* function, Value* frame);

#endif
