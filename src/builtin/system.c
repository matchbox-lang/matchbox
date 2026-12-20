#include "builtin/system.h"
#include "common/errors.h"
#include "runtime/string_object.h"
#include <stdio.h>

void builtin_assert(VM*, const FunctionObject*, Value* frame)
{
    if (AS_BOOL(frame[0])) {
        return;
    }

    fatal_error("Assertion failed");
}

void builtin_assert_message(VM*, const FunctionObject*, Value* frame)
{
    if (AS_BOOL(frame[0])) {
        return;
    }

    const StringObject* message = AS_STRING_OBJECT(frame[1]);

    fputs("Error: Assertion failed: ", stderr);
    fwrite(message->chars, 1, message->length, stderr);
    fputc('\n', stderr);
    raise_error();
}

void builtin_byteorder(VM*, const FunctionObject*, Value* frame)
{
    const int32_t i = 1;
    const char* c = (const char*)&i;
    
    frame[-2] = SIGNED_VALUE(*c == 0);
}

void builtin_panic(VM*, const FunctionObject*, Value* frame)
{
    const StringObject* message = AS_STRING_OBJECT(frame[0]);

    fputs("Panic: ", stderr);
    fwrite(message->chars, 1, message->length, stderr);
    fputc('\n', stderr);
    raise_error();
}
