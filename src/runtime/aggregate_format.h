#ifndef AGGREGATE_FORMAT_H
#define AGGREGATE_FORMAT_H

#include "runtime/argument_format.h"
#include "runtime/object.h"
#include "runtime/string_object.h"

typedef struct MemberFormat
{
    ArgumentFormat format;
    size_t size;
    bool reference;
    const StringObject* variant;
} MemberFormat;

typedef struct AggregateFormat
{
    Object object;
    size_t count;
    MemberFormat fields[];
} AggregateFormat;

#endif
