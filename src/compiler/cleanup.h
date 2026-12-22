#ifndef COMPILER_CLEANUP_H
#define COMPILER_CLEANUP_H

#include "common/type.h"

typedef enum CleanupType
{
    CleanupAllocation,
    CleanupNone,
    CleanupUnsupported
} CleanupType;

CleanupType get_cleanup_type(Type type);

#endif
