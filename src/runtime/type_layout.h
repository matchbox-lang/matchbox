#ifndef TYPE_LAYOUT_H
#define TYPE_LAYOUT_H

#include "common/type.h"

typedef struct TupleStorageElement
{
    Type type;
    ReferenceType reference;
    size_t offset;
} TupleStorageElement;

size_t get_reference_slot_count(Type type, ReferenceType reference);
size_t get_tuple_element_offset(const TupleType* tuple, size_t index);
TupleStorageElement get_tuple_storage_element(Type type, size_t index);
size_t get_type_slot_count(TypeKind kind);
size_t get_type_storage_size(Type type);
size_t get_value_slot_count(Type type);

#endif
