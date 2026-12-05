#ifndef RUNTIME_SLICE_H
#define RUNTIME_SLICE_H

#include <stddef.h>

typedef struct Slice
{
    void* data;
    size_t length;
} Slice;

#endif
