#ifndef TYPE_H
#define TYPE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAX_IMPLICIT_CONVERSION_COST 16
#define CONTEXTUAL_NUMERIC_LITERAL (SIZE_MAX - 1)
#define CONTEXTUAL_INTEGER_TO_F32 (SIZE_MAX - 2)
#define CONTEXTUAL_INTEGER_TO_F64 (SIZE_MAX - 3)

typedef enum TypeKind
{
    TypeUnknown,
    TypeI8,
    TypeI16,
    TypeI32,
    TypeI64,
    TypeU8,
    TypeU16,
    TypeU32,
    TypeU64,
    TypeIsize,
    TypeUsize,
    TypeF32,
    TypeF64,
    TypeChar,
    TypeString,
    TypeStringSlice,
    TypeBool,
    TypeVoid,
    TypeTuple,
    TypeEnum,
    TypeArray,
    TypeArraySlice,
    TypeGeneric,
    TypeNamed,
    TypeNominal,
} TypeKind;

typedef enum ReferenceType
{
    RefShared,
    RefExclusive,
    RefNone
} ReferenceType;

typedef struct ArrayType ArrayType;
typedef struct EnumType EnumType;
typedef struct TupleType TupleType;
typedef struct NamedType NamedType;
typedef struct NominalType NominalType;

typedef struct Type
{
    TypeKind kind;

    union {
        const ArrayType* array;
        const EnumType* enumeration;
        const TupleType* tuple;
        const NamedType* named;
        const NominalType* nominal;
        size_t generic_index;
    };
} Type;

typedef struct ValueMember
{
    Type type;
    ReferenceType reference;
    size_t leaf_offset;
} ValueMember;

size_t add_overload_argument_cost(size_t cost, size_t argument_cost, size_t count);
bool can_assign_type(Type source, Type destination, ReferenceType source_ref, ReferenceType dest_ref);
bool can_explicitly_convert_type(TypeKind source, TypeKind destination);
bool can_implicitly_convert_integer_to_float(TypeKind source, TypeKind destination);
bool can_implicitly_widen_float(TypeKind source, TypeKind destination);
bool can_implicitly_widen_integer(TypeKind source, TypeKind destination);
bool can_implicitly_widen_kind(TypeKind source, TypeKind destination);
bool can_implicitly_widen_type(Type source, Type destination);
size_t count_member_leaves(ValueMember member);
size_t count_type_leaves(Type type);
size_t count_value_members(Type type);
TypeKind get_common_numeric_type(TypeKind left, TypeKind right);
const char* get_data_type_name(Type type);
size_t get_implicit_conversion_cost(TypeKind source, TypeKind destination);
size_t get_integer_literal_conversion_cost(uint64_t value, bool negative, Type destination);
size_t get_integer_type_size(TypeKind kind);
const TypeKind* get_numeric_candidates(size_t* count);
size_t get_numeric_type_size(TypeKind kind);
Type get_range_element_type(Type type);
Type get_reference_target_type(Type type);
Type get_type_representation(Type type);
ValueMember get_value_member(Type type, size_t index);
bool has_exclusive_member(Type type);
bool has_readonly_field(Type type);
bool has_reference_members(Type type);
bool has_string_values(Type type);
bool integer_literal_fits_float(uint64_t value, Type type);
bool integer_literal_fits_type(uint64_t value, bool negative, Type type);
bool is_64_bit_integer_type(TypeKind kind);
bool is_aggregate_type(TypeKind kind);
bool is_array_type(TypeKind kind);
bool is_contiguous_type(TypeKind kind);
bool is_float_type(TypeKind kind);
bool is_inline_aggregate(TypeKind kind);
bool is_integer_type(TypeKind kind);
bool is_owned_type(Type type);
bool is_printable_type(TypeKind kind);
bool is_signed_integer_type(TypeKind kind);
bool is_slice_type(TypeKind kind);
bool types_equal(Type left, Type right);

#endif
