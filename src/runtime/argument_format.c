#include "runtime/argument_format.h"
#include "common/array_type.h"
#include "common/errors.h"
#include "common/tuple_type.h"
#include "compiler/generator/tuple.h"
#include "compiler/generator/type_layout.h"
#include "runtime/array_format.h"
#include "runtime/concatenation.h"
#include "runtime/module_object.h"
#include "runtime/tuple_format.h"
#include <stdint.h>
#include <string.h>

typedef struct FormattedArguments
{
    const Value* frame;
    const ArgumentFormat* formats;
    size_t count;
} FormattedArguments;

static void format_array_data(Writer* writer, const ArrayFormat* format, const uint8_t* data, size_t count);
static void format_tuple_data(Writer* writer, const TupleFormat* format, const uint8_t* data);

static void format_argument(Writer* writer, const Value* argument, const ArgumentFormat* format)
{
    if (format->tuple) {
        format_tuple_data(writer, format->tuple, (const uint8_t*)argument);

        return;
    }

    if (!format->array) {
        format->formatter(writer, argument);

        return;
    }

    const uint8_t* data = AS_POINTER(argument[0]);

    size_t count = format->array->count;

    if (count == SIZE_MAX) {
        count = AS_UNSIGNED(argument[1]);
    }

    format_array_data(writer, format->array, data, count);
}

static void write_argument_parts(Writer* writer, const void* context)
{
    const FormattedArguments* arguments = context;

    format_arguments(writer, arguments->frame, arguments->formats, arguments->count);
}

static size_t argument_capacity(const Value* frame, const ArgumentFormat* format)
{
    if (format->capacity) {
        return format->capacity;
    }

    if (format->array || format->tuple) {
        Writer writer;

        init_buffer_writer(&writer, NULL, 0);
        format_argument(&writer, frame + format->slot, format);

        return writer.length;
    }

    if (format->formatter == format_string_slice_argument) {
        return AS_UNSIGNED(frame[format->slot + 1]);
    }

    const StringObject* string = AS_POINTER(frame[format->slot]);

    return string->length;
}

static size_t add_argument_capacity(size_t capacity, const Value* frame, const ArgumentFormat* format)
{
    size_t length = argument_capacity(frame, format);

    if (length > SIZE_MAX - capacity) {
        out_of_memory_error();
    }

    return capacity + length;
}

static size_t get_arguments_capacity(const Value* frame, const ArgumentFormat* formats, size_t count)
{
    size_t capacity = 0;

    for (size_t i = 0; i < count; i++) {
        capacity = add_argument_capacity(capacity, frame, &formats[i]);
    }

    return capacity;
}

static void format_tuple_field(Writer* writer, const TupleFieldFormat* field, const uint8_t* data, size_t index)
{
    if (index) {
        write_bytes(writer, ", ", 2);
    }

    data += field->format.slot * sizeof(Value);

    if (!field->reference && field->format.tuple) {
        format_tuple_data(writer, field->format.tuple, data);

        return;
    }

    Value argument[2] = {0};

    memcpy(argument, data, field->size);

    const Value* value = argument;

    if (field->reference) {
        value = AS_POINTER(argument[0]);
    }

    format_argument(writer, value, &field->format);
}

static void format_tuple_data(Writer* writer, const TupleFormat* format, const uint8_t* data)
{
    write_bytes(writer, "(", 1);

    for (size_t i = 0; i < format->count; i++) {
        format_tuple_field(writer, &format->fields[i], data, i);
    }

    if (format->count == 1) {
        write_bytes(writer, ",", 1);
    }

    write_bytes(writer, ")", 1);
}

static void format_array_item(Writer* writer, const ArrayFormat* format, const uint8_t* data, size_t index)
{
    if (index) {
        write_bytes(writer, ", ", 2);
    }

    if (format->element.array) {
        format_array_data(writer, format->element.array, data, format->element.array->count);

        return;
    }

    if (format->element.tuple) {
        format_tuple_data(writer, format->element.tuple, data);

        return;
    }

    Value argument[2] = {0};

    memcpy(argument, data, format->stride);
    format->element.formatter(writer, argument);
}

static void format_array_data(Writer* writer, const ArrayFormat* format, const uint8_t* data, size_t count)
{
    write_bytes(writer, "[", 1);

    for (size_t i = 0; i < count; i++) {
        format_array_item(writer, format, data + i * format->stride, i);
    }

    write_bytes(writer, "]", 1);
}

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

StringObject* concatenate_arguments(const Value* frame, const ArgumentFormat* formats, size_t count)
{
    FormattedArguments arguments = {frame, formats, count};
    size_t capacity = get_arguments_capacity(frame, formats, count);

    return concatenate_string_parts(capacity, write_argument_parts, &arguments);
}

void format_arguments(Writer* writer, const Value* frame, const ArgumentFormat* formats, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        const ArgumentFormat* format = &formats[i];
        const Value* argument = frame + format->slot;

        format_argument(writer, argument, format);
    }
}

void format_bool_argument(Writer* writer, const Value* argument)
{
    bool value = AS_BOOL(argument[0]);

    format_bool(writer, value);
}

void format_char_argument(Writer* writer, const Value* argument)
{
    uint32_t value = AS_U32(argument[0]);

    format_char(writer, value);
}

void format_f32_argument(Writer* writer, const Value* argument)
{
    float value = AS_F32(argument[0]);

    format_f32(writer, value);
}

void format_f64_argument(Writer* writer, const Value* argument)
{
    double value = read_f64(argument, 0);

    format_f64(writer, value);
}

void format_i8_argument(Writer* writer, const Value* argument)
{
    int32_t value = AS_I8(argument[0]);

    format_i32(writer, value);
}

void format_i16_argument(Writer* writer, const Value* argument)
{
    int32_t value = AS_I16(argument[0]);

    format_i32(writer, value);
}

void format_i32_argument(Writer* writer, const Value* argument)
{
    int32_t value = AS_I32(argument[0]);

    format_i32(writer, value);
}

void format_i64_argument(Writer* writer, const Value* argument)
{
    int64_t value = read_i64(argument, 0);

    format_i64(writer, value);
}

void format_isize_argument(Writer* writer, const Value* argument)
{
    intptr_t value = AS_SIGNED(argument[0]);

    format_i64(writer, value);
}

void format_string_argument(Writer* writer, const Value* argument)
{
    const StringObject* value = AS_POINTER(argument[0]);

    format_string(writer, value);
}

void format_string_slice_argument(Writer* writer, const Value* argument)
{
    const char* data = AS_POINTER(argument[0]);
    size_t length = AS_UNSIGNED(argument[1]);

    write_bytes(writer, data, length);
}

void format_u8_argument(Writer* writer, const Value* argument)
{
    uint32_t value = AS_U8(argument[0]);

    format_u32(writer, value);
}

void format_u16_argument(Writer* writer, const Value* argument)
{
    uint32_t value = AS_U16(argument[0]);

    format_u32(writer, value);
}

void format_u32_argument(Writer* writer, const Value* argument)
{
    uint32_t value = AS_U32(argument[0]);

    format_u32(writer, value);
}

void format_u64_argument(Writer* writer, const Value* argument)
{
    uint64_t value = read_u64(argument, 0);

    format_u64(writer, value);
}

void format_usize_argument(Writer* writer, const Value* argument)
{
    uintptr_t value = AS_UNSIGNED(argument[0]);

    format_u64(writer, value);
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
