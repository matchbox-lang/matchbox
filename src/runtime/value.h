#ifndef VALUE_H
#define VALUE_H

#include "common/type.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BOOL_VALUE(value) ((Value){.unsigned_integer = (bool)(value)})
#define SIGNED_VALUE(value) ((Value){.signed_integer = value})
#define UNSIGNED_VALUE(value) ((Value){.unsigned_integer = value})
#define F32_VALUE(value) ((Value){.f32 = value})
#define F64_VALUE(value) ((Value){.f64 = value})
#define POINTER_VALUE(ptr) ((Value){.pointer = ptr})

#define I8_VALUE(value) SIGNED_VALUE((int8_t)(value))
#define I16_VALUE(value) SIGNED_VALUE((int16_t)(value))
#define I32_VALUE(value) SIGNED_VALUE((int32_t)(value))
#define U8_VALUE(value) UNSIGNED_VALUE((uint8_t)(value))
#define U16_VALUE(value) UNSIGNED_VALUE((uint16_t)(value))
#define U32_VALUE(value) UNSIGNED_VALUE((uint32_t)(value))

#define AS_BOOL(value) ((bool)(uint32_t)(value).unsigned_integer)
#define AS_SIGNED(value) ((value).signed_integer)
#define AS_UNSIGNED(value) ((value).unsigned_integer)
#define AS_F32(value) ((value).f32)
#define AS_F64(value) ((value).f64)
#define AS_POINTER(value) ((value).pointer)

#define AS_I8(value) ((int8_t)AS_SIGNED(value))
#define AS_I16(value) ((int16_t)AS_SIGNED(value))
#define AS_I32(value) ((int32_t)AS_SIGNED(value))
#define AS_U8(value) ((uint8_t)AS_UNSIGNED(value))
#define AS_U16(value) ((uint16_t)AS_UNSIGNED(value))
#define AS_U32(value) ((uint32_t)AS_UNSIGNED(value))

#if UINTPTR_MAX == UINT32_MAX
typedef union Value
{
    int32_t signed_integer;
    uint32_t unsigned_integer;
    float f32;
    void* pointer;
} Value;
#elif UINTPTR_MAX == UINT64_MAX
typedef union Value
{
    int64_t signed_integer;
    uint64_t unsigned_integer;
    float f32;
    double f64;
    void* pointer;
} Value;
#else
#error Unsupported pointer width
#endif

typedef struct ValueArray
{
    Value* data;
    size_t capacity;
    size_t count;
} ValueArray;

size_t count_value_array(const ValueArray* array);
void free_value_array(ValueArray* array);
void* get_value_as_pointer(const ValueArray* array, size_t index);
void init_value_array(ValueArray* array);
size_t push_value(ValueArray* array, Value value);
double read_f64(const Value* frame, size_t position);
int64_t read_i64(const Value* frame, size_t position);
int32_t read_signed_value(Value value, Type type);
uint64_t read_u64(const Value* frame, size_t position);
uint32_t read_unsigned_value(Value value, Type type);
void reserve_value_array(ValueArray* array, size_t capacity);
void resize_value_array(ValueArray* array, size_t size);
void set_value_at(ValueArray* array, size_t index, Value item);
void write_f64(Value* frame, double value);
void write_i64(Value* frame, int64_t value);
void write_u64(Value* frame, uint64_t value);

#endif
