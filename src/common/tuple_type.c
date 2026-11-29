#include "common/tuple_type.h"
#include "common/errors.h"
#include "common/memory.h"

TupleElement get_tuple_operand_element(Type type, size_t index)
{
    if (type.kind == TypeTuple) {
        return type.tuple->elements[index];
    }

    return (TupleElement){.type = type, .reference = RefNone};
}

TupleType* create_tuple_type(size_t count)
{
    TupleType* tuple = allocate_zeroed_memory(1, sizeof(TupleType) + count * sizeof(TupleElement));
    tuple->count = count;

    return tuple;
}

size_t get_tuple_element_slot_count(TupleElement element)
{
    if (element.type.kind == TypeVoid) {
        fatal_error("Invalid tuple element type");
    }

    if (element.reference != RefNone && !is_slice_type(element.type.kind)) {
        return 1;
    }

    return get_value_slot_count(element.type);
}

void layout_tuple_type(TupleType* tuple)
{
    size_t slots = 0;

    for (size_t i = 0; i < tuple->count; i++) {
        TupleElement* element = &tuple->elements[i];
        element->offset = slots;
        size_t count = get_tuple_element_slot_count(*element);
        slots += count;
    }

    tuple->slots = slots;
    tuple->resolved = true;
}

size_t find_tuple_field(const TupleType* tuple, StringView name)
{
    size_t index = 0;

    while (index < tuple->count && !string_views_equal(tuple->elements[index].name, name)) {
        index++;
    }

    return index;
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

static bool tuple_field_name_valid(const TupleType* tuple, size_t index)
{
    StringView name = tuple->elements[index].name;
    bool named = tuple->elements[0].name.length != 0;

    if ((name.length != 0) != named) {
        return false;
    }

    return !named || find_tuple_field(tuple, name) == index;
}

bool tuple_field_names_valid(const TupleType* tuple)
{
    size_t index = 0;

    while (index < tuple->count && tuple_field_name_valid(tuple, index)) {
        index++;
    }

    return index == tuple->count;
}

static bool tuple_elements_equal(TupleElement left, TupleElement right)
{
    bool same_name = string_views_equal(left.name, right.name);

    return same_name && left.reference == right.reference && types_equal(left.type, right.type);
}

bool tuple_shapes_equal(Type left, Type right)
{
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

static bool is_owned_tuple_element(TupleElement element)
{
    if (element.reference == RefExclusive) {
        return true;
    }

    return element.reference == RefNone && is_owned_type(element.type);
}

bool is_owned_type(Type type)
{
    if (type.kind != TypeTuple) {
        return is_array_type(type.kind);
    }

    size_t index = 0;

    while (index < type.tuple->count && !is_owned_tuple_element(type.tuple->elements[index])) {
        index++;
    }

    return index < type.tuple->count;
}

static bool is_exclusive_tuple_element(TupleElement element)
{
    return element.reference == RefExclusive || has_exclusive_tuple_reference(element.type);
}

bool has_exclusive_tuple_reference(Type type)
{
    if (type.kind != TypeTuple) {
        return false;
    }

    size_t index = 0;

    while (index < type.tuple->count && !is_exclusive_tuple_element(type.tuple->elements[index])) {
        index++;
    }

    return index < type.tuple->count;
}
