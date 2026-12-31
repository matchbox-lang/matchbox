#include "common/slice.h"
#include "common/array_type.h"
#include "common/memory.h"
#include "common/tuple_type.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

bool can_slice_type(Type source, Type destination)
{
    source = get_slice_source(source);

    bool nominal = source.kind == TypeNominal || destination.kind == TypeNominal;
    bool equal = types_equal(source, destination);
    Type source_base = get_type_representation(source);

    if (nominal && is_slice_type(source_base.kind)) {
        return equal;
    }

    source = source_base;
    destination = get_type_representation(destination);

    if (destination.kind == TypeStringSlice) {
        return source.kind == TypeString || source.kind == TypeStringSlice;
    }

    if (destination.kind != TypeArraySlice || !is_contiguous_type(source.kind)) {
        return false;
    }

    bool same_access = source.array->reference == destination.array->reference;

    return same_access && types_equal(source.array->element_type, destination.array->element_type);
}

Type get_slice_source(Type type)
{
    Type source = type;
    Type base = get_type_representation(source);

    while (base.kind == TypeTuple && base.tuple->transparent) {
        source = base.tuple->transparent->type;
        base = get_type_representation(source);
    }

    bool sliceable = is_contiguous_type(base.kind) || base.kind == TypeString;

    return sliceable ? source : type;
}

Type get_slice_type(Vector* array_types, Type element_type, ReferenceType reference)
{
    Type type = find_array_type(array_types, element_type, SIZE_MAX, reference);
    
    if (type.kind != TypeUnknown) {
        type.kind = TypeArraySlice;

        return type;
    }

    const char* name = get_data_type_name(element_type);
    size_t length = strlen(name) + 6;
    ArrayType* info = allocate_zeroed_memory(1, sizeof(ArrayType) + length);
    info->element_type = element_type;
    info->reference = reference;
    info->count = SIZE_MAX;

    if (reference == RefNone) {
        snprintf(info->name, length, "%s[]", name);
    } else {
        char access = reference == RefShared ? '&' : '^';
        snprintf(info->name, length, "(%c%s)[]", access, name);
    }

    push_vector_item(array_types, info);

    return (Type){.kind = TypeArraySlice, .array = info};
}

Type get_string_slice_type(Vector* array_types)
{
    Type element = {.kind = TypeU8};
    Type type = get_slice_type(array_types, element, RefNone);
    type.kind = TypeStringSlice;

    return type;
}
