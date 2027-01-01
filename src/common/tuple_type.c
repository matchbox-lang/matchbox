#include "common/tuple_type.h"
#include "common/errors.h"
#include "common/memory.h"

static bool tuple_field_name_valid(const TupleType* tuple, size_t index)
{
    StringView name = tuple->elements[index].name;
    bool named = tuple->elements[0].name.length != 0;

    if ((name.length != 0) != named) {
        return false;
    }

    return !named || find_tuple_field(tuple, name) == index;
}

static bool tuple_elements_equal(TupleElement left, TupleElement right)
{
    bool same_name = string_views_equal(left.name, right.name);
    bool same_qualifiers = left.reference == right.reference && left.readonly == right.readonly;
    bool same_transparency = left.transparent == right.transparent;

    return same_name && same_qualifiers && same_transparency && types_equal(left.type, right.type);
}

size_t count_tuple_element_leaves(TupleElement element)
{
    Type type = get_type_representation(element.type);

    if (type.kind == TypeVoid) {
        fatal_error("Invalid tuple element type");
    }

    return element.reference == RefNone ? count_type_leaves(type) : 1;
}

TupleType* create_tuple_type(size_t count)
{
    TupleType* tuple = allocate_zeroed_memory(1, sizeof(TupleType) + count * sizeof(TupleElement));
    tuple->count = count;

    return tuple;
}

size_t find_tuple_field(const TupleType* tuple, StringView name)
{
    size_t index = 0;

    while (index < tuple->count && !string_views_equal(tuple->elements[index].name, name)) {
        index++;
    }

    return index;
}

TupleElement get_tuple_operand_element(Type type, size_t index)
{
    Type type_base = get_type_representation(type);

    if (type_base.kind == TypeTuple) {
        return type_base.tuple->elements[index];
    }

    return (TupleElement){.type = type, .reference = RefNone};
}

void resolve_tuple_fields(TupleType* tuple)
{
    size_t leaves = 0;

    for (size_t i = 0; i < tuple->count; i++) {
        TupleElement* element = &tuple->elements[i];
        tuple->transparent = element->transparent ? element : tuple->transparent;
        element->leaf_offset = leaves;
        size_t count = count_tuple_element_leaves(*element);
        leaves += count;
    }

    tuple->leaf_count = leaves;
    tuple->resolved = true;
}

TupleElement share_tuple_element(TupleElement element)
{
    element.owns_default = false;

    return element;
}

bool tuple_accepts_argument_count(const TupleType* tuple, size_t count)
{
    if (count >= tuple->count) {
        return count == tuple->count;
    }

    return tuple->elements[count].default_value != NULL;
}

bool tuple_field_names_equal(const TupleType* left, const TupleType* right)
{
    if (left->count != right->count) {
        return false;
    }

    size_t index = 0;

    while (index < left->count && string_views_equal(left->elements[index].name, right->elements[index].name)) {
        index++;
    }

    return index == left->count;
}

bool tuple_field_names_valid(const TupleType* tuple)
{
    size_t index = 0;

    while (index < tuple->count && tuple_field_name_valid(tuple, index)) {
        index++;
    }

    return index == tuple->count;
}

bool tuple_shapes_equal(Type left, Type right)
{
    right = get_type_representation(right);
    left = get_type_representation(left);

    if (left.kind != TypeTuple || right.kind != TypeTuple) {
        return left.kind != TypeTuple && right.kind != TypeTuple;
    }

    if (!tuple_field_names_equal(left.tuple, right.tuple)) {
        return false;
    }

    size_t index = 0;

    while (index < left.tuple->count
        && tuple_shapes_equal(left.tuple->elements[index].type, right.tuple->elements[index].type)) {
        index++;
    }

    return index == left.tuple->count;
}

bool tuple_types_equal(const TupleType* left, const TupleType* right)
{
    if (left->count != right->count) {
        return false;
    }

    size_t index = 0;

    while (index < left->count && tuple_elements_equal(left->elements[index], right->elements[index])) {
        index++;
    }

    return index == left->count;
}
