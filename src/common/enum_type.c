#include "common/enum_type.h"
#include "common/memory.h"

EnumType* create_enum_type(size_t count)
{
    EnumType* enumeration = allocate_zeroed_memory(1, sizeof(EnumType) + count * sizeof(EnumVariant));
    enumeration->count = count;

    return enumeration;
}

size_t enum_payload_offset(const EnumType* enumeration)
{
    return enumeration->count > 1;
}

size_t find_enum_variant(const EnumType* enumeration, StringView name)
{
    size_t index = 0;

    while (index < enumeration->count && !string_views_equal(enumeration->variants[index].name, name)) {
        index++;
    }

    return index;
}

void resolve_enum_variants(EnumType* enumeration)
{
    size_t leaves = 0;

    for (size_t i = 0; i < enumeration->count; i++) {
        ValueMember* payload = &enumeration->variants[i].payload;
        payload->leaf_offset = leaves;
        leaves += count_member_leaves(*payload);
    }

    enumeration->leaf_count = leaves ? leaves : 1;
}
