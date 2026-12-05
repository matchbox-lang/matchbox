#ifndef VECTOR_H
#define VECTOR_H

#include <stdbool.h>
#include <stddef.h>

typedef struct Vector
{
    void** data;
    size_t capacity;
    size_t count;
} Vector;

bool contains_vector_item(const Vector* vector, const void* item);
size_t count_vector(const Vector* vector);
void free_vector(Vector* vector);
void free_vector_items(Vector* vector);
void* get_vector_at(const Vector* vector, size_t index);
void init_vector(Vector* vector);
void* pop_vector_item(Vector* vector);
size_t push_vector_item(Vector* vector, void* item);
void reserve_vector(Vector* vector, size_t capacity);
void resize_vector(Vector* vector, size_t size);
void set_vector_at(Vector* vector, size_t index, void* item);
void* vector_begin(const Vector* vector);
void* vector_end(const Vector* vector);

#endif
