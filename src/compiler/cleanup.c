#include "compiler/cleanup.h"
#include "common/array_type.h"

CleanupType get_cleanup_type(Type type)
{
    type = get_type_representation(type);

    if (type.kind == TypeArray) {
        Type leaf = get_array_leaf_type(type);
        CleanupType cleanup = get_cleanup_type(leaf);

        return cleanup == CleanupNone ? CleanupAllocation : CleanupUnsupported;
    }

    if (!is_inline_aggregate(type.kind)) {
        bool scalar = is_integer_type(type.kind) || is_float_type(type.kind);
        scalar = scalar || type.kind == TypeBool || type.kind == TypeChar;

        return scalar || is_slice_type(type.kind) ? CleanupNone : CleanupUnsupported;
    }

    size_t count = count_value_members(type);
    bool supported = true;

    for (size_t i = 0; i < count && supported; i++) {
        ValueMember member = get_value_member(type, i);
        bool skip = member.reference != RefNone || member.type.kind == TypeVoid;
        supported = skip || get_cleanup_type(member.type) == CleanupNone;
    }

    if (!supported) {
        return CleanupUnsupported;
    }

    return CleanupNone;
}
