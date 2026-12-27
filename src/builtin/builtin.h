#ifndef BUILTIN_H
#define BUILTIN_H

#include "common/type.h"
#include "runtime/function_object.h"

#define BUILTIN_PARAMS_MAX 4
#define BUILTIN_VARIADIC -1

typedef struct Builtin
{
    const char* name;
    FunctionEntry entry;
    int param_count;
    TypeKind params[BUILTIN_PARAMS_MAX];
    TypeKind return_type_id;
    bool constant_evaluable;
} Builtin;

typedef size_t (*BuiltinArgumentCost)(const Builtin* builtin, const void* args, size_t position);

size_t get_builtin_type_cost(const Builtin* builtin, Type type, size_t position);
bool is_builtin_collection_copy(const Builtin* builtin);
bool is_builtin_name(const Builtin* builtin, const char* name);
bool is_registered_builtin(const char* name);
const Builtin* resolve_builtin(const char* name, const Type* argument_types, size_t argument_count);
const Builtin* resolve_builtin_overload(const char* name, const void* args, size_t count, BuiltinArgumentCost cost,
    bool* ambiguous);

#endif
