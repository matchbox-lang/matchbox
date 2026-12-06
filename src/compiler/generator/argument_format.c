#include "compiler/generator/argument_format.h"
#include "common/array_type.h"
#include "common/errors.h"
#include "common/tuple_type.h"
#include "compiler/generator/tuple.h"
#include "compiler/generator/type_layout.h"
#include "runtime/array_format.h"
#include "runtime/tuple_format.h"
#include <stdint.h>

static ArgumentFormat get_scalar_argument_format(TypeKind kind)
{
    switch (kind) {
        case TypeI8:
            return (ArgumentFormat){.formatter = format_i8_argument, .capacity = 4};
        case TypeI16:
            return (ArgumentFormat){.formatter = format_i16_argument, .capacity = 6};
        case TypeI32:
            return (ArgumentFormat){.formatter = format_i32_argument, .capacity = 11};
        case TypeI64:
            return (ArgumentFormat){.formatter = format_i64_argument, .capacity = 20};
        case TypeU8:
            return (ArgumentFormat){.formatter = format_u8_argument, .capacity = 3};
        case TypeU16:
            return (ArgumentFormat){.formatter = format_u16_argument, .capacity = 5};
        case TypeU32:
            return (ArgumentFormat){.formatter = format_u32_argument, .capacity = 10};
        case TypeU64:
            return (ArgumentFormat){.formatter = format_u64_argument, .capacity = 20};
        case TypeIsize:
            return (ArgumentFormat){.formatter = format_isize_argument, .capacity = 20};
        case TypeUsize:
            return (ArgumentFormat){.formatter = format_usize_argument, .capacity = 20};
        case TypeF32:
            return (ArgumentFormat){.formatter = format_f32_argument, .capacity = 32};
        case TypeF64:
            return (ArgumentFormat){.formatter = format_f64_argument, .capacity = 32};
        case TypeChar:
            return (ArgumentFormat){.formatter = format_char_argument, .capacity = 4};
        case TypeString:
            return (ArgumentFormat){.formatter = format_string_argument};
        case TypeStringSlice:
            return (ArgumentFormat){.formatter = format_string_slice_argument};
        case TypeBool:
            return (ArgumentFormat){.formatter = format_bool_argument, .capacity = 5};
        default:
            return (ArgumentFormat){0};
    }
}

static TupleFieldFormat compile_tuple_field_format(ModuleObject* module, const TupleType* tuple, size_t index)
{
    TupleElement element = tuple->elements[index];
    ArgumentFormat format = compile_argument_format(module, element.type);
    format.slot = get_tuple_element_offset(tuple, index);
    size_t slots = get_reference_slot_count(element.type, element.reference);
    Type type = get_type_representation(element.type);
    bool reference = element.reference != RefNone && !is_slice_type(type.kind);
    TupleFieldFormat field = {format, slots * sizeof(Value), reference};

    return field;
}

static ArgumentFormat compile_tuple_format(ModuleObject* module, const TupleType* type)
{
    if (type->count > (SIZE_MAX - sizeof(TupleFormat)) / sizeof(TupleFieldFormat)) {
        out_of_memory_error();
    }

    size_t size = sizeof(TupleFormat) + type->count * sizeof(TupleFieldFormat);
    TupleFormat* format = (TupleFormat*)allocate_object(size, ObjTupleFormat);
    format->count = type->count;

    push_vector_item(&module->objects, format);

    for (size_t i = 0; i < type->count; i++) {
        format->fields[i] = compile_tuple_field_format(module, type, i);
    }

    return (ArgumentFormat){.tuple = format};
}

static bool matches_array_format(const ArrayFormat* format, Type type)
{
    type = get_type_representation(type);

    if (!format) {
        return false;
    }

    const ArrayType* info = type.array;
    size_t stride = get_type_storage_size(info->element_type);

    if (format->count != info->count || format->stride != stride) {
        return false;
    }

    return matches_argument_format(&format->element, info->element_type);
}

static bool matches_tuple_field(const TupleFieldFormat* field, const TupleType* tuple, size_t index)
{
    TupleElement element = tuple->elements[index];
    Type type = get_type_representation(element.type);
    bool reference = element.reference != RefNone && !is_slice_type(type.kind);
    size_t offset = get_tuple_element_offset(tuple, index);

    if (field->reference != reference || field->format.slot != offset) {
        return false;
    }

    return matches_argument_format(&field->format, element.type);
}

static bool matches_tuple_format(const TupleFormat* format, const TupleType* type)
{
    if (!format || format->count != type->count) {
        return false;
    }

    size_t index = 0;

    while (index < type->count && matches_tuple_field(&format->fields[index], type, index)) {
        index++;
    }

    return index == type->count;
}

ArgumentFormat compile_argument_format(ModuleObject* module, Type type)
{
    type = get_type_representation(type);

    if (type.kind == TypeTuple) {
        return compile_tuple_format(module, type.tuple);
    }

    if (!is_contiguous_type(type.kind) || type.kind == TypeStringSlice) {
        return get_scalar_argument_format(type.kind);
    }

    const ArrayType* info = type.array;
    ArrayFormat* format = ALLOCATE_OBJECT(ArrayFormat, ObjArrayFormat);
    format->count = info->count;
    format->stride = get_type_storage_size(info->element_type);

    push_vector_item(&module->objects, format);

    format->element = compile_argument_format(module, info->element_type);

    return (ArgumentFormat){.array = format};
}

bool matches_argument_format(const ArgumentFormat* format, Type type)
{
    Type type_base = get_type_representation(type);

    if (type_base.kind == TypeTuple) {
        return matches_tuple_format(format->tuple, type_base.tuple);
    }

    if (is_contiguous_type(type_base.kind) && type_base.kind != TypeStringSlice) {
        return matches_array_format(format->array, type);
    }

    ArgumentFormat scalar = get_scalar_argument_format(type_base.kind);

    return !format->array && !format->tuple && format->formatter == scalar.formatter;
}
