#include "runtime/argument_format.h"
#include "common/errors.h"
#include "runtime/aggregate_format.h"
#include "runtime/array_format.h"
#include "runtime/concatenation.h"
#include <stdint.h>
#include <string.h>

typedef struct FormattedArguments
{
    const Value* frame;
    const ArgumentFormat* formats;
    size_t count;
} FormattedArguments;

static void format_array_data(Writer* writer, const ArrayFormat* format, const uint8_t* data, size_t count);
static void format_aggregate_data(Writer* writer, const AggregateFormat* format, const uint8_t* data);

static void format_argument(Writer* writer, const Value* argument, const ArgumentFormat* format)
{
    if (format->aggregate) {
        format_aggregate_data(writer, format->aggregate, (const uint8_t*)argument);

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

    if (format->array || format->aggregate) {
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

static void format_member(Writer* writer, const MemberFormat* field, const uint8_t* data, size_t index)
{
    if (index) {
        write_bytes(writer, ", ", 2);
    }

    data += field->format.slot * sizeof(Value);

    if (!field->reference && field->format.aggregate) {
        format_aggregate_data(writer, field->format.aggregate, data);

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

static void format_variant(Writer* writer, const AggregateFormat* format, const uint8_t* data)
{
    size_t index = 1;

    if (format->count > 1) {
        memcpy(&index, data, sizeof(index));
    }

    if (!index || index > format->count) {
        fatal_error("Invalid enum tag");
    }

    const MemberFormat* field = &format->fields[index - 1];
    write_bytes(writer, field->variant->chars, field->variant->length);

    if (!field->size) {
        return;
    }

    const AggregateFormat* tuple = field->format.aggregate;

    if (tuple && tuple->count > 1 && !tuple->fields[0].variant) {
        format_member(writer, field, data, 0);

        return;
    }

    write_bytes(writer, "(", 1);
    format_member(writer, field, data, 0);
    write_bytes(writer, ")", 1);
}

static void format_aggregate_data(Writer* writer, const AggregateFormat* format, const uint8_t* data)
{
    if (format->count && format->fields[0].variant) {
        format_variant(writer, format, data);

        return;
    }

    write_bytes(writer, "(", 1);

    for (size_t i = 0; i < format->count; i++) {
        format_member(writer, &format->fields[i], data, i);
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

    if (format->reference) {
        const Value* target;
        memcpy(&target, data, sizeof(target));
        format_argument(writer, target, &format->element);

        return;
    }

    if (format->element.array) {
        format_array_data(writer, format->element.array, data, format->element.array->count);

        return;
    }

    if (format->element.aggregate) {
        format_aggregate_data(writer, format->element.aggregate, data);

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
