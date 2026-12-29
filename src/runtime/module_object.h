#ifndef MODULE_OBJECT_H
#define MODULE_OBJECT_H

#include "common/vector.h"
#include "runtime/object.h"

#define AS_MODULE_OBJECT(value) ((ModuleObject*)AS_OBJECT(value))

typedef struct ModuleObject
{
    Object obj;
    ValueArray constants;
    Vector arrays;
    Vector functions;
    Vector objects;
    size_t global_count;
    size_t stack_size;
} ModuleObject;

size_t add_string_constant(ModuleObject* module, const char* chars, size_t length);
ModuleObject* create_module_object();
size_t find_string_constant(const ModuleObject* module, const char* chars, size_t length);
void free_module_object(ModuleObject* module);

#endif
