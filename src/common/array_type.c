#include "common/array_type.h"
#include "common/errors.h"
#include "common/memory.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static bool matches_array_type(const ArrayType* info, Type element_type, size_t count)
{
    return info->count == count && types_equal(info->element_type, element_type);
}

static void format_array_type_name(ArrayType* info, const char* element_name, size_t length)
{
    if (!is_array_type(info->element_type.kind)) {
        snprintf(info->name, length, "%s[%" PRIu64 "]", element_name, (uint64_t)info->count);

        return;
    }

    const char* dimensions = strchr(element_name, '[');
    int prefix_length = (int)(dimensions - element_name);

    snprintf(info->name, length, "%.*s[%" PRIu64 "]%s", prefix_length,
        element_name, (uint64_t)info->count, dimensions);
}

static ArrayType* create_array_type(Type element_type, size_t count)
{
    const char* element_name = get_data_type_name(element_type);
    size_t length = strlen(element_name) + 32;
    ArrayType* info = allocate_memory(sizeof(ArrayType) + length);
    info->element_type = element_type;
    info->dimensions = NULL;
    info->count = count;

    format_array_type_name(info, element_name, length);

    return info;
}

Type add_array_type(Vector* array_types, Type element_type, size_t count)
{
    ArrayType* info = create_array_type(element_type, count);

    push_vector_item(array_types, info);

    return (Type){.kind = TypeArray, .array = info};
}

bool array_shapes_equal(Type left, Type right)
{
    right = get_type_representation(right);
    left = get_type_representation(left);

    bool left_array = is_array_type(left.kind);
    bool right_array = is_array_type(right.kind);

    if (!left_array || !right_array) {
        return left_array == right_array;
    }

    if (left.array->count != right.array->count) {
        return false;
    }

    return array_shapes_equal(left.array->element_type, right.array->element_type);
}

size_t count_array_leaves(Type type)
{
    type = get_type_representation(type);

    if (!is_array_type(type.kind)) {
        return 1;
    }

    size_t leaves = count_array_leaves(type.array->element_type);

    if (leaves && type.array->count > SIZE_MAX / leaves) {
        fatal_error("Array element count exceeds supported range");
    }

    return type.array->count * leaves;
}

Type find_array_type(const Vector* array_types, Type element_type, size_t count)
{
    size_t index = 0;

    while (index < array_types->count && !matches_array_type(array_types->data[index], element_type, count)) {
        index++;
    }

    if (index == array_types->count) {
        return (Type){.kind = TypeUnknown};
    }

    return (Type){.kind = TypeArray, .array = array_types->data[index]};
}

Type get_array_leaf_type(Type type)
{
    Type type_base = get_type_representation(type);

    if (!is_array_type(type_base.kind)) {
        return type;
    }

    const ArrayType* info = type_base.array;

    return get_array_leaf_type(info->element_type);
}

Type get_array_operand_type(Type type)
{
    if (type.kind != TypeArray) {
        return type;
    }

    return get_array_operand_type(type.array->element_type);
}

bool has_inferred_dimensions(Type type)
{
    type = get_type_representation(type);

    if (type.kind != TypeArray || !type.array->dimensions) {
        return false;
    }

    const Vector* dimensions = type.array->dimensions;
    size_t index = 0;

    while (index < dimensions->count && dimensions->data[index]) {
        index++;
    }

    return index < dimensions->count;
}
