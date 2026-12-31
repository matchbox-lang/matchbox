#include "compiler/generator/argument_format.h"
#include "common/array_type.h"
#include "common/enum_type.h"
#include "common/errors.h"
#include "compiler/generator/aggregate.h"
#include "compiler/generator/type_layout.h"
#include "runtime/aggregate_format.h"
#include "runtime/array_format.h"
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

static MemberFormat compile_member_format(ModuleObject* module, Type owner, size_t index)
{
    MemberStorage element = get_member_storage(owner, index);
    ArgumentFormat format = compile_argument_format(module, element.type);
    format.slot = element.offset;
    size_t slots = get_reference_slot_count(element.type, element.reference);
    Type type = get_type_representation(element.type);
    bool reference = element.reference != RefNone && !is_slice_type(type.kind);
    MemberFormat field = {format, slots * sizeof(Value), reference, NULL};

    if (owner.kind == TypeEnum) {
        StringView id = owner.enumeration->variants[index].name;
        StringObject* name = copy_string_object(id.chars, id.length);
        push_vector_item(&module->objects, name);
        field.variant = name;
    }

    return field;
}

static ArgumentFormat compile_aggregate_format(ModuleObject* module, Type type)
{
    size_t count = count_value_members(type);

    if (count > (SIZE_MAX - sizeof(AggregateFormat)) / sizeof(MemberFormat)) {
        out_of_memory_error();
    }

    size_t size = sizeof(AggregateFormat) + count * sizeof(MemberFormat);
    AggregateFormat* format = (AggregateFormat*)allocate_object(size, ObjFormat);
    format->count = count;

    push_vector_item(&module->objects, format);

    for (size_t i = 0; i < count; i++) {
        format->fields[i] = compile_member_format(module, type, i);
    }

    return (ArgumentFormat){.aggregate = format};
}

static bool is_reference_item(const ArrayType* info)
{
    Type type = get_type_representation(info->element_type);

    return info->reference != RefNone && !is_slice_type(type.kind);
}

static bool matches_array_format(const ArrayFormat* format, Type type)
{
    type = get_type_representation(type);

    if (!format) {
        return false;
    }

    const ArrayType* info = type.array;
    size_t stride = get_array_stride(info);

    if (format->count != info->count || format->stride != stride) {
        return false;
    }

    bool reference = is_reference_item(info);

    return format->reference == reference && matches_argument_format(&format->element, info->element_type);
}

static bool matches_member(const MemberFormat* field, Type owner, size_t index)
{
    MemberStorage element = get_member_storage(owner, index);
    Type type = get_type_representation(element.type);
    bool reference = element.reference != RefNone && !is_slice_type(type.kind);
    size_t offset = element.offset;

    if (field->reference != reference || field->format.slot != offset) {
        return false;
    }

    if ((owner.kind == TypeEnum) != (field->variant != NULL)) {
        return false;
    }

    bool matches = matches_argument_format(&field->format, element.type);

    if (!matches || !field->variant) {
        return matches;
    }

    StringView name = owner.enumeration->variants[index].name;

    return string_object_chars_equal(field->variant, name.chars, name.length);
}

static bool matches_aggregate_format(const AggregateFormat* format, Type type)
{
    size_t count = count_value_members(type);

    if (!format || format->count != count) {
        return false;
    }

    size_t index = 0;

    while (index < count && matches_member(&format->fields[index], type, index)) {
        index++;
    }

    return index == count;
}

ArgumentFormat compile_argument_format(ModuleObject* module, Type type)
{
    type = get_type_representation(type);

    if (is_inline_aggregate(type.kind)) {
        return compile_aggregate_format(module, type);
    }

    if (!is_contiguous_type(type.kind) || type.kind == TypeStringSlice) {
        return get_scalar_argument_format(type.kind);
    }

    const ArrayType* info = type.array;
    
    ArrayFormat* format = ALLOCATE_OBJECT(ArrayFormat, ObjFormat);
    format->count = info->count;
    format->stride = get_array_stride(info);
    format->reference = is_reference_item(info);

    push_vector_item(&module->objects, format);

    format->element = compile_argument_format(module, info->element_type);

    return (ArgumentFormat){.array = format};
}

bool matches_argument_format(const ArgumentFormat* format, Type type)
{
    Type type_base = get_type_representation(type);

    if (is_inline_aggregate(type_base.kind)) {
        return matches_aggregate_format(format->aggregate, type_base);
    }

    if (is_contiguous_type(type_base.kind) && type_base.kind != TypeStringSlice) {
        return matches_array_format(format->array, type);
    }

    ArgumentFormat scalar = get_scalar_argument_format(type_base.kind);

    return !format->array && !format->aggregate && format->formatter == scalar.formatter;
}
