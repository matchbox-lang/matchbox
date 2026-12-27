#include "builtin/builtin.h"
#include "builtin/array.h"
#include "builtin/io.h"
#include "builtin/math.h"
#include "builtin/string.h"
#include "builtin/system.h"
#include "common/type.h"
#include <string.h>

static const Builtin builtins[] = {
    // I/O
    {"input",       builtin_input,              0,  {},                                     TypeString, false},
    {"print",       builtin_print,             -1,  {TypeUnknown},                          TypeVoid,   false},

    // Math                                                                             
    {"abs",         builtin_abs_i32,            1,  {TypeI32},                              TypeI32,    true},
    {"abs",         builtin_abs_i64,            1,  {TypeI64},                              TypeI64,    true},
    {"abs",         builtin_abs_f32,            1,  {TypeF32},                              TypeF32,    true},
    {"abs",         builtin_abs_f64,            1,  {TypeF64},                              TypeF64,    true},
    {"acos",        builtin_acos_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"acos",        builtin_acos_f64,           1,  {TypeF64},                              TypeF64,    true},
    {"acosh",       builtin_acosh_f32,          1,  {TypeF32},                              TypeF32,    true},
    {"acosh",       builtin_acosh_f64,          1,  {TypeF64},                              TypeF64,    true},
    {"asin",        builtin_asin_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"asin",        builtin_asin_f64,           1,  {TypeF64},                              TypeF64,    true},
    {"asinh",       builtin_asinh_f32,          1,  {TypeF32},                              TypeF32,    true},
    {"asinh",       builtin_asinh_f64,          1,  {TypeF64},                              TypeF64,    true},
    {"atan",        builtin_atan_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"atan",        builtin_atan_f64,           1,  {TypeF64},                              TypeF64,    true},
    {"atan2",       builtin_atan2_f32,          2,  {TypeF32, TypeF32},                     TypeF32,    true},
    {"atan2",       builtin_atan2_f64,          2,  {TypeF64, TypeF64},                     TypeF64,    true},
    {"atanh",       builtin_atanh_f32,          1,  {TypeF32},                              TypeF32,    true},
    {"atanh",       builtin_atanh_f64,          1,  {TypeF64},                              TypeF64,    true},
    {"cbrt",        builtin_cbrt_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"cbrt",        builtin_cbrt_f64,           1,  {TypeF64},                              TypeF64,    true},
    {"ceil",        builtin_ceil_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"ceil",        builtin_ceil_f64,           1,  {TypeF64},                              TypeF64,    true},
    {"cos",         builtin_cos_f32,            1,  {TypeF32},                              TypeF32,    true},
    {"cos",         builtin_cos_f64,            1,  {TypeF64},                              TypeF64,    true},
    {"cosh",        builtin_cosh_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"cosh",        builtin_cosh_f64,           1,  {TypeF64},                              TypeF64,    true},
    {"exp",         builtin_exp_f32,            1,  {TypeF32},                              TypeF32,    true},
    {"exp",         builtin_exp_f64,            1,  {TypeF64},                              TypeF64,    true},
    {"floor",       builtin_floor_f32,          1,  {TypeF32},                              TypeF32,    true},
    {"floor",       builtin_floor_f64,          1,  {TypeF64},                              TypeF64,    true},
    {"frexp",       builtin_frexp_f32,          1,  {TypeF32},                              TypeTuple,  true},
    {"frexp",       builtin_frexp_f64,          1,  {TypeF64},                              TypeTuple,  true},
    {"hypot",       builtin_hypot_f32,          2,  {TypeF32, TypeF32},                     TypeF32,    true},
    {"hypot",       builtin_hypot_f64,          2,  {TypeF64, TypeF64},                     TypeF64,    true},
    {"ldexp",       builtin_ldexp_f32,          2,  {TypeF32, TypeI32},                     TypeF32,    true},
    {"ldexp",       builtin_ldexp_f64,          2,  {TypeF64, TypeI32},                     TypeF64,    true},
    {"log",         builtin_log_f32,            1,  {TypeF32},                              TypeF32,    true},
    {"log",         builtin_log_f64,            1,  {TypeF64},                              TypeF64,    true},
    {"log10",       builtin_log10_f32,          1,  {TypeF32},                              TypeF32,    true},
    {"log10",       builtin_log10_f64,          1,  {TypeF64},                              TypeF64,    true},
    {"log2",        builtin_log2_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"log2",        builtin_log2_f64,           1,  {TypeF64},                              TypeF64,    true},
    {"pow",         builtin_pow_i32,            2,  {TypeI32, TypeI32},                     TypeI32,    true},
    {"pow",         builtin_pow_i64,            2,  {TypeI64, TypeI64},                     TypeI64,    true},
    {"pow",         builtin_pow_f32,            2,  {TypeF32, TypeF32},                     TypeF32,    true},
    {"pow",         builtin_pow_f64,            2,  {TypeF64, TypeF64},                     TypeF64,    true},
    {"rand",        builtin_rand,               0,  {},                                     TypeU64,    false},
    {"round",       builtin_round_f32,          1,  {TypeF32},                              TypeF32,    true},
    {"round",       builtin_round_f64,          1,  {TypeF64},                              TypeF64,    true},
    {"round",       builtin_round_places_f32,   2,  {TypeF32, TypeI32},                     TypeF32,    true},
    {"round",       builtin_round_places_f64,   2,  {TypeF64, TypeI32},                     TypeF64,    true},
    {"sin",         builtin_sin_f32,            1,  {TypeF32},                              TypeF32,    true},
    {"sin",         builtin_sin_f64,            1,  {TypeF64},                              TypeF64,    true},
    {"sinh",        builtin_sinh_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"sinh",        builtin_sinh_f64,           1,  {TypeF64},                              TypeF64,    true},
    {"sqrt",        builtin_sqrt_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"sqrt",        builtin_sqrt_f64,           1,  {TypeF64},                              TypeF64,    true},
    {"srand",       builtin_srand,              1,  {TypeU64},                              TypeVoid,   false},
    {"tan",         builtin_tan_f32,            1,  {TypeF32},                              TypeF32,    true},
    {"tan",         builtin_tan_f64,            1,  {TypeF64},                              TypeF64,    true},
    {"tanh",        builtin_tanh_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"tanh",        builtin_tanh_f64,           1,  {TypeF64},                              TypeF64,    true},

    // Memory
    {"bitcast",     NULL,                       1,  {TypeUnknown},                          TypeUnknown, true},
    {"copy",        builtin_copy_array,         1,  {TypeArray},                            TypeArray,  true},
    {"copy",        builtin_copy_string,        1,  {TypeString},                           TypeString, true},
    {"len",         NULL,                       1,  {TypeArray},                            TypeUsize,  true},

    // String
    {"string",      builtin_string,            -1,  {TypeUnknown},                          TypeString, true},

    // System
    {"assert",      builtin_assert,             1,  {TypeBool},                             TypeVoid,   false},
    {"assert",      builtin_assert_message,     2,  {TypeBool, TypeString},                 TypeVoid,   false},
    {"byteorder",   builtin_byteorder,          0,  {},                                     TypeI32,    true},
    {"exit",        NULL,                       0,  {},                                     TypeVoid,   false},
    {"exit",        NULL,                       1,  {TypeI32},                              TypeVoid,   false},
    {"panic",       builtin_panic,              1,  {TypeString},                           TypeVoid,   false}
};

static const size_t builtin_count = sizeof(builtins) / sizeof(*builtins);

static bool builtin_accepts_collection_type(const Builtin* builtin, TypeKind argument_type, TypeKind parameter_type)
{
    if (parameter_type != TypeArray) {
        return false;
    }

    if (argument_type == TypeTuple || argument_type == TypeArray) {
        return true;
    }

    if (!is_builtin_name(builtin, "len")) {
        return false;
    }

    return is_slice_type(argument_type) || argument_type == TypeString;
}

static size_t get_type_argument_cost(const Builtin* builtin, const void* args, size_t position)
{
    const Type* types = args;

    return get_builtin_type_cost(builtin, types[position], position);
}

static size_t get_builtin_conversion_cost(const Builtin* builtin, const char* name, const void* args,
    size_t count, BuiltinArgumentCost argument_cost)
{
    if (!is_builtin_name(builtin, name)) {
        return SIZE_MAX;
    }

    if (builtin->param_count == BUILTIN_VARIADIC) {
        return SIZE_MAX - 1;
    }

    if ((size_t)builtin->param_count != count) {
        return SIZE_MAX;
    }

    size_t cost = 0;

    for (size_t i = 0; i < count && cost != SIZE_MAX; i++) {
        const size_t conversion = argument_cost(builtin, args, i);
        cost = add_overload_argument_cost(cost, conversion, count);
    }

    return cost;
}

static const Builtin* consider_builtin_overload(const Builtin* builtin, size_t cost, const Builtin* best,
    size_t* best_cost, bool* ambiguous)
{
    if (cost == SIZE_MAX || cost > *best_cost) {
        return best;
    }

    *ambiguous = cost == *best_cost;
    *best_cost = cost;

    return builtin;
}

size_t get_builtin_type_cost(const Builtin* builtin, Type type, size_t position)
{
    const Type destination = {.kind = builtin->params[position]};
    const Type source = get_type_representation(type);

    if (destination.kind == TypeUnknown || source.kind == TypeUnknown) {
        return 0;
    }

    if (builtin_accepts_collection_type(builtin, source.kind, destination.kind)) {
        return 0;
    }

    if (!can_assign_type(type, destination, RefNone, RefNone)) {
        return SIZE_MAX;
    }

    const size_t cost = get_implicit_conversion_cost(type.kind, destination.kind);

    return cost == SIZE_MAX ? 0 : cost;
}

bool is_builtin_collection_copy(const Builtin* builtin)
{
    if (builtin->param_count != 1 || builtin->params[0] != TypeArray) {
        return false;
    }

    return is_builtin_name(builtin, "copy");
}

bool is_builtin_name(const Builtin* builtin, const char* name)
{
    return strcmp(builtin->name, name) == 0;
}

bool is_registered_builtin(const char* name)
{
    for (size_t i = 0; i < builtin_count; i++) {
        if (is_builtin_name(&builtins[i], name)) {
            return true;
        }
    }

    return false;
}

const Builtin* resolve_builtin(const char* name, const Type* argument_types, size_t argument_count)
{
    bool ambiguous;

    return resolve_builtin_overload(name, argument_types, argument_count, get_type_argument_cost, &ambiguous);
}

const Builtin* resolve_builtin_overload(const char* name, const void* args, size_t count, BuiltinArgumentCost cost,
    bool* ambiguous)
{
    const Builtin* best = NULL;
    size_t best_cost = SIZE_MAX;
    *ambiguous = false;

    for (size_t i = 0; i < builtin_count; i++) {
        const size_t candidate_cost = get_builtin_conversion_cost(&builtins[i], name, args, count, cost);
        best = consider_builtin_overload(&builtins[i], candidate_cost, best, &best_cost, ambiguous);
    }

    if (*ambiguous) {
        return NULL;
    }

    return best;
}
