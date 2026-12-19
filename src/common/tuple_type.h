#ifndef TUPLE_TYPE_H
#define TUPLE_TYPE_H

#include "common/string_view.h"
#include "common/type.h"

typedef struct TupleElement
{
    StringView name;
    Type type;
    ReferenceType reference;
    bool readonly;
    size_t leaf_offset;
} TupleElement;

typedef struct TupleType
{
    size_t count;
    size_t leaf_count;
    bool resolved;
    TupleElement elements[];
} TupleType;

size_t count_tuple_element_leaves(TupleElement element);
TupleType* create_tuple_type(size_t count);
size_t find_tuple_field(const TupleType* tuple, StringView name);
TupleElement get_tuple_operand_element(Type type, size_t index);
bool has_exclusive_tuple_reference(Type type);
bool has_readonly_field(Type type);
void resolve_tuple_fields(TupleType* tuple);
bool tuple_field_names_equal(const TupleType* left, const TupleType* right);
bool tuple_field_names_valid(const TupleType* tuple);
bool tuple_shapes_equal(Type left, Type right);
bool tuple_types_equal(const TupleType* left, const TupleType* right);

#endif
