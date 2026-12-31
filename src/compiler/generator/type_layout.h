#ifndef GENERATOR_TYPE_LAYOUT_H
#define GENERATOR_TYPE_LAYOUT_H

#include "common/type.h"

Type get_array_storage_leaf(Type type);
size_t get_array_stride(const ArrayType* array);
size_t get_reference_slot_count(Type type, ReferenceType reference);
size_t get_type_slot_count(TypeKind kind);
size_t get_type_storage_size(Type type);
size_t get_value_slot_count(Type type);
bool uses_value_cells(TypeKind kind);

#endif
