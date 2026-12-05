#include "runtime/type_layout.h"
#include "common/array_type.h"
#include "common/errors.h"
#include "common/tuple_type.h"
#include "runtime/slice.h"
#include "runtime/value.h"
#include <stdint.h>

static size_t get_scalar_storage_size(TypeKind kind)
{
    switch (kind) {
        case TypeBool:
            return sizeof(uint8_t);
        case TypeChar:
        case TypeF32:
            return sizeof(uint32_t);
        case TypeF64:
            return sizeof(uint64_t);
        case TypeString:
            return sizeof(void*);
        default:
            return get_integer_type_size(kind);
    }
}

size_t get_reference_slot_count(Type type, ReferenceType reference)
{
    type = get_type_representation(type);

    if (reference != RefNone && !is_slice_type(type.kind)) {
        return 1;
    }

    return get_value_slot_count(type);
}

size_t get_tuple_element_offset(const TupleType* tuple, size_t index)
{
    size_t offset = 0;

    for (size_t i = 0; i < index; i++) {
        TupleElement element = tuple->elements[i];
        offset += get_reference_slot_count(element.type, element.reference);
    }

    return offset;
}

TupleStorageElement get_tuple_storage_element(Type type, size_t index)
{
    Type representation = get_type_representation(type);
    TupleElement element = get_tuple_operand_element(type, index);
    size_t offset = 0;

    if (representation.kind == TypeTuple) {
        offset = get_tuple_element_offset(representation.tuple, index);
    }

    return (TupleStorageElement){element.type, element.reference, offset};
}

size_t get_type_slot_count(TypeKind kind)
{
    return kind == TypeI64 || kind == TypeU64 || kind == TypeF64 || is_slice_type(kind) ? 2 : 1;
}

size_t get_type_storage_size(Type type)
{
    type = get_type_representation(type);

    if (type.kind == TypeTuple) {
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
    size_t element_size = get_type_storage_size(info->element_type);

    if (element_size && info->count > (SIZE_MAX - 128) / element_size) {
        fatal_error("Array size exceeds supported storage");
    }

    return info->count * element_size;
}

size_t get_value_slot_count(Type type)
{
    type = get_type_representation(type);

    if (is_array_type(type.kind)) {
        get_type_storage_size(type);
    }

    if (type.kind != TypeTuple) {
        return get_type_slot_count(type.kind);
    }

    size_t slots = 0;

    for (size_t i = 0; i < type.tuple->count; i++) {
        TupleElement element = type.tuple->elements[i];
        slots += get_reference_slot_count(element.type, element.reference);
    }

    return slots;
}
