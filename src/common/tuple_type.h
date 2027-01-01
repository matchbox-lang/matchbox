#ifndef TUPLE_TYPE_H
#define TUPLE_TYPE_H

#include "common/string_view.h"
#include "common/type.h"

typedef struct TupleElement
{
    StringView name;
    Type type;
    ReferenceType reference;
    struct ASTNode* default_value;
    bool owns_default;
    bool readonly;
    bool transparent;
    size_t leaf_offset;
} TupleElement;

typedef struct TupleType
{
    size_t count;
    size_t leaf_count;
    bool resolved;
    const TupleElement* transparent;
    TupleElement elements[];
} TupleType;

size_t count_tuple_element_leaves(TupleElement element);
TupleType* create_tuple_type(size_t count);
size_t find_tuple_field(const TupleType* tuple, StringView name);
TupleElement get_tuple_operand_element(Type type, size_t index);
void resolve_tuple_fields(TupleType* tuple);
TupleElement share_tuple_element(TupleElement element);
bool tuple_accepts_argument_count(const TupleType* tuple, size_t count);
bool tuple_field_names_equal(const TupleType* left, const TupleType* right);
bool tuple_field_names_valid(const TupleType* tuple);
bool tuple_shapes_equal(Type left, Type right);
bool tuple_types_equal(const TupleType* left, const TupleType* right);

#endif
