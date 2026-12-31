#ifndef ARRAY_TYPE_H
#define ARRAY_TYPE_H

#include "common/type.h"
#include "common/vector.h"

typedef struct ArrayType
{
    Type element_type;
    Vector* dimensions;
    ReferenceType reference;
    size_t count;
    char name[];
} ArrayType;

Type add_array_type(Vector* array_types, Type element_type, size_t count, ReferenceType reference);
bool array_shapes_equal(Type left, Type right);
size_t count_array_leaves(Type type);
Type find_array_type(const Vector* array_types, Type element_type, size_t count, ReferenceType reference);
ValueMember get_array_element(const ArrayType* array, size_t index);
const ArrayType* get_array_leaf_dimension(Type type);
Type get_array_leaf_type(Type type);
Type get_array_operand_type(Type type);
bool has_inferred_dimensions(Type type);

#endif
