#include "compiler/generator/type_layout.h"
#include "common/array_type.h"
#include "common/enum_type.h"
#include "common/errors.h"
#include "common/tuple_type.h"
#include "compiler/generator/slice.h"
#include "runtime/value.h"
#include <stdint.h>

static size_t get_scalar_storage_size(TypeKind kind)
{
    switch (kind) {
        case TypeBool:
            return sizeof(uint8_t);
        case TypeChar:
            return sizeof(uint32_t);
        case TypeString:
            return sizeof(void*);
        default:
            return get_numeric_type_size(kind);
    }
}

Type get_array_storage_leaf(Type type)
{
    const ArrayType* leaf = get_array_leaf_dimension(type);
    Type element = get_type_representation(leaf->element_type);
    bool indirect = leaf->reference != RefNone && !is_slice_type(element.kind);

    return indirect ? (Type){.kind = TypeUsize} : element;
}

size_t get_array_stride(const ArrayType* array)
{
    if (array->reference == RefNone) {
        return get_type_storage_size(array->element_type);
    }

    size_t slots = get_reference_slot_count(array->element_type, array->reference);

    return slots * sizeof(Value);
}

size_t get_reference_slot_count(Type type, ReferenceType reference)
{
    type = get_type_representation(type);

    if (reference != RefNone && !is_slice_type(type.kind)) {
        return 1;
    }

    return get_value_slot_count(type);
}

size_t get_type_slot_count(TypeKind kind)
{
    return kind == TypeI64 || kind == TypeU64 || kind == TypeF64 || is_slice_type(kind) ? 2 : 1;
}

size_t get_type_storage_size(Type type)
{
    type = get_type_representation(type);

    if (is_inline_aggregate(type.kind)) {
        size_t slots = get_value_slot_count(type);

        return slots * sizeof(Value);
    }

    if (is_slice_type(type.kind)) {
        return sizeof(Slice);
    }

    if (!is_array_type(type.kind)) {
        return get_scalar_storage_size(type.kind);
    }

    const ArrayType* info = type.array;
    size_t element_size = get_array_stride(info);

    if (element_size && info->count > (SIZE_MAX - 128) / element_size) {
        fatal_error("Array size exceeds supported storage");
    }

    return info->count * element_size;
}

size_t get_value_slot_count(Type type)
{
    type = get_type_representation(type);

    if (type.kind == TypeVoid) {
        return 0;
    }

    if (is_array_type(type.kind)) {
        get_type_storage_size(type);
    }

    if (!is_inline_aggregate(type.kind)) {
        return get_type_slot_count(type.kind);
    }

    size_t count = count_value_members(type);
    size_t slots = 0;

    for (size_t i = 0; i < count; i++) {
        ValueMember member = get_value_member(type, i);
        size_t width = get_reference_slot_count(member.type, member.reference);
        size_t largest = width > slots ? width : slots;
        slots = type.kind == TypeEnum ? largest : slots + width;
    }

    if (type.kind == TypeEnum) {
        size_t offset = enum_payload_offset(type.enumeration);

        return slots ? slots + offset : 1;
    }

    return slots;
}

bool uses_value_cells(TypeKind kind)
{
    return is_inline_aggregate(kind) || is_slice_type(kind);
}
