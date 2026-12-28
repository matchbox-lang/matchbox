#ifndef BUILTIN_SYSTEM_H
#define BUILTIN_SYSTEM_H

#include "runtime/function_object.h"
#include "runtime/value.h"

void builtin_assert(VM* vm, const FunctionObject* function, Value* frame);
void builtin_assert_message(VM* vm, const FunctionObject* function, Value* frame);
void builtin_isbigendian(VM* vm, const FunctionObject* function, Value* frame);
void builtin_islittleendian(VM* vm, const FunctionObject* function, Value* frame);
void builtin_panic(VM* vm, const FunctionObject* function, Value* frame);

#endif
