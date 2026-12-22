#include "compiler/cleanup.h"
#include "common/array_type.h"
#include "common/tuple_type.h"

CleanupType get_cleanup_type(Type type)
{
    type = get_type_representation(type);

    if (type.kind == TypeArray) {
        Type leaf = get_array_leaf_type(type);
        CleanupType cleanup = get_cleanup_type(leaf);

        return cleanup == CleanupNone ? CleanupAllocation : CleanupUnsupported;
    }

    if (type.kind != TypeTuple) {
        bool scalar = is_integer_type(type.kind) || is_float_type(type.kind);
        scalar = scalar || type.kind == TypeBool || type.kind == TypeChar;

        return scalar || is_slice_type(type.kind) ? CleanupNone : CleanupUnsupported;
    }

    for (size_t i = 0; i < type.tuple->count; i++) {
        TupleElement element = type.tuple->elements[i];

        if (element.reference == RefNone && get_cleanup_type(element.type) != CleanupNone) {
            return CleanupUnsupported;
        }
    }

    return CleanupNone;
}
