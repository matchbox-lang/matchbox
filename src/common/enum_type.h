#ifndef ENUM_TYPE_H
#define ENUM_TYPE_H

#include "common/string_view.h"
#include "common/type.h"

typedef struct EnumVariant
{
    StringView name;
    ValueMember payload;
} EnumVariant;

struct EnumType
{
    size_t count;
    size_t leaf_count;
    EnumVariant variants[];
};

EnumType* create_enum_type(size_t count);
size_t enum_payload_offset(const EnumType* enumeration);
size_t find_enum_variant(const EnumType* enumeration, StringView name);
void resolve_enum_variants(EnumType* enumeration);

#endif
