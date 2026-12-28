#include "builtin/system.h"
#include "common/errors.h"
#include "runtime/string_object.h"
#include <stdint.h>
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

static inline bool is_little_endian(void)
{
    const uint16_t value = 1;

    return *(const unsigned char*)&value == 1;
}

void builtin_isbigendian(VM*, const FunctionObject*, Value* frame)
{
    frame[-2] = BOOL_VALUE(!is_little_endian());
}

void builtin_islittleendian(VM*, const FunctionObject*, Value* frame)
{
    frame[-2] = BOOL_VALUE(is_little_endian());
}

void builtin_panic(VM*, const FunctionObject*, Value* frame)
{
    const StringObject* message = AS_STRING_OBJECT(frame[0]);

    fputs("Panic: ", stderr);
    fwrite(message->chars, 1, message->length, stderr);
    fputc('\n', stderr);
    raise_error();
}
