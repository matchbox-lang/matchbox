#include "common/vector.h"
#include "common/errors.h"
#include "common/math.h"
#include "common/memory.h"
#include <stdint.h>

bool contains_vector_item(const Vector* vector, const void* item)
{
    size_t position = 0;

    while (position < vector->count && vector->data[position] != item) {
        position++;
    }

    return position < vector->count;
}

size_t count_vector(const Vector* vector)
{
    return vector->count;
}

void free_vector(Vector* vector)
{
    free_memory(vector->data);
}

void free_vector_items(Vector* vector)
{
    for (size_t i = 0; i < vector->count; i++) {
        free_memory(vector->data[i]);
    }

    free_vector(vector);
}

void* get_vector_at(const Vector* vector, size_t index)
{
    if (index >= vector->count) {
        return NULL;
    }

    return vector->data[index];
}

void init_vector(Vector* vector)
{
    vector->data = NULL;
    vector->capacity = 0;
    vector->count = 0;
}

void* pop_vector_item(Vector* vector)
{
    if (vector->count > 0) {
        return vector->data[--vector->count];
    }

    return NULL;
}

size_t push_vector_item(Vector* vector, void* item)
{
    if (vector->capacity == vector->count) {
        size_t capacity = MAX(vector->capacity * 2, 4);

        reserve_vector(vector, capacity);
    }
    
    vector->data[vector->count++] = item;
    
    return vector->count;
}

void reserve_vector(Vector* vector, size_t capacity)
{
    if (capacity <= vector->capacity) {
        return;
    }

    if (capacity > SIZE_MAX / sizeof(void*)) {
        out_of_memory_error();
    }

    void** data = reallocate_memory(vector->data, sizeof(void*) * capacity);
    vector->data = data;
    vector->capacity = capacity;
}

void resize_vector(Vector* vector, size_t size)
{
    if (vector->capacity < size) {
        size_t capacity = MAX(vector->capacity * 2, size);

        reserve_vector(vector, capacity);
    }

    for (size_t i = vector->count; i < size; i++) {
        vector->data[i] = NULL;
    }

    vector->count = size;
}

void set_vector_at(Vector* vector, size_t index, void* item)
{
    if (index < vector->count) {
        vector->data[index] = item;
    }
}

void* vector_begin(const Vector* vector)
{
    return vector->data;
}

void* vector_end(const Vector* vector)
{
    if (!vector->data) {
        return NULL;
    }

    return vector->data + vector->count;
}
