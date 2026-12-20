#include "builtin/builtin.h"
#include "builtin/io.h"
#include "builtin/math.h"
#include "builtin/memory.h"
#include "builtin/string.h"
#include "builtin/system.h"
#include "common/type.h"
#include <string.h>

static const Builtin builtins[BUILTINS_MAX] = {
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
    {"avg",         builtin_avg_f32,           -2,  {TypeF32},                              TypeF32,    true},
    {"avg",         builtin_avg_f64,           -2,  {TypeF64},                              TypeF64,    true},
    {"cbrt",        builtin_cbrt_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"cbrt",        builtin_cbrt_f64,           1,  {TypeF64},                              TypeF64,    true},
    {"ceil",        builtin_ceil_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"ceil",        builtin_ceil_f64,           1,  {TypeF64},                              TypeF64,    true},
    {"clamp",       builtin_clamp_i32,          3,  {TypeI32, TypeI32, TypeI32},            TypeI32,    true},
    {"clamp",       builtin_clamp_i64,          3,  {TypeI64, TypeI64, TypeI64},            TypeI64,    true},
    {"clamp",       builtin_clamp_f32,          3,  {TypeF32, TypeF32, TypeF32},            TypeF32,    true},
    {"clamp",       builtin_clamp_f64,          3,  {TypeF64, TypeF64, TypeF64},            TypeF64,    true},
    {"cos",         builtin_cos_f32,            1,  {TypeF32},                              TypeF32,    true},
    {"cos",         builtin_cos_f64,            1,  {TypeF64},                              TypeF64,    true},
    {"cosh",        builtin_cosh_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"cosh",        builtin_cosh_f64,           1,  {TypeF64},                              TypeF64,    true},
    {"deg",         builtin_deg_f32,            1,  {TypeF32},                              TypeF32,    true},
    {"deg",         builtin_deg_f64,            1,  {TypeF64},                              TypeF64,    true},
    {"exp",         builtin_exp_f32,            1,  {TypeF32},                              TypeF32,    true},
    {"exp",         builtin_exp_f64,            1,  {TypeF64},                              TypeF64,    true},
    {"floor",       builtin_floor_f32,          1,  {TypeF32},                              TypeF32,    true},
    {"floor",       builtin_floor_f64,          1,  {TypeF64},                              TypeF64,    true},
    {"hypot",       builtin_hypot_f32,          2,  {TypeF32, TypeF32},                     TypeF32,    true},
    {"hypot",       builtin_hypot_f64,          2,  {TypeF64, TypeF64},                     TypeF64,    true},
    {"ilerp",       builtin_ilerp_f32,          3,  {TypeF32, TypeF32, TypeF32},            TypeF32,    true},
    {"ilerp",       builtin_ilerp_f64,          3,  {TypeF64, TypeF64, TypeF64},            TypeF64,    true},
    {"ldexp",       builtin_ldexp_f32,          2,  {TypeF32, TypeI32},                     TypeF32,    true},
    {"ldexp",       builtin_ldexp_f64,          2,  {TypeF64, TypeI32},                     TypeF64,    true},
    {"lerp",        builtin_lerp_f32,           3,  {TypeF32, TypeF32, TypeF32},            TypeF32,    true},
    {"lerp",        builtin_lerp_f64,           3,  {TypeF64, TypeF64, TypeF64},            TypeF64,    true},
    {"log",         builtin_log_f32,            1,  {TypeF32},                              TypeF32,    true},
    {"log",         builtin_log_f64,            1,  {TypeF64},                              TypeF64,    true},
    {"log10",       builtin_log10_f32,          1,  {TypeF32},                              TypeF32,    true},
    {"log10",       builtin_log10_f64,          1,  {TypeF64},                              TypeF64,    true},
    {"log2",        builtin_log2_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"log2",        builtin_log2_f64,           1,  {TypeF64},                              TypeF64,    true},
    {"max",         builtin_max_i32,           -2,  {TypeI32},                              TypeI32,    true},
    {"max",         builtin_max_i64,           -2,  {TypeI64},                              TypeI64,    true},
    {"max",         builtin_max_u32,           -2,  {TypeU32},                              TypeU32,    true},
    {"max",         builtin_max_u64,           -2,  {TypeU64},                              TypeU64,    true},
    {"max",         builtin_max_f32,           -2,  {TypeF32},                              TypeF32,    true},
    {"max",         builtin_max_f64,           -2,  {TypeF64},                              TypeF64,    true},
    {"min",         builtin_min_i32,           -2,  {TypeI32},                              TypeI32,    true},
    {"min",         builtin_min_i64,           -2,  {TypeI64},                              TypeI64,    true},
    {"min",         builtin_min_u32,           -2,  {TypeU32},                              TypeU32,    true},
    {"min",         builtin_min_u64,           -2,  {TypeU64},                              TypeU64,    true},
    {"min",         builtin_min_f32,           -2,  {TypeF32},                              TypeF32,    true},
    {"min",         builtin_min_f64,           -2,  {TypeF64},                              TypeF64,    true},
    {"pow",         builtin_pow_i32,            2,  {TypeI32, TypeI32},                     TypeI32,    true},
    {"pow",         builtin_pow_i64,            2,  {TypeI64, TypeI64},                     TypeI64,    true},
    {"pow",         builtin_pow_f32,            2,  {TypeF32, TypeF32},                     TypeF32,    true},
    {"pow",         builtin_pow_f64,            2,  {TypeF64, TypeF64},                     TypeF64,    true},
    {"rad",         builtin_rad_f32,            1,  {TypeF32},                              TypeF32,    true},
    {"rad",         builtin_rad_f64,            1,  {TypeF64},                              TypeF64,    true},
    {"sign",        builtin_sign_i32,           1,  {TypeI32},                              TypeI32,    true},
    {"sign",        builtin_sign_i64,           1,  {TypeI64},                              TypeI64,    true},
    {"sign",        builtin_sign_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"sign",        builtin_sign_f64,           1,  {TypeF64},                              TypeF64,    true},
    {"sin",         builtin_sin_f32,            1,  {TypeF32},                              TypeF32,    true},
    {"sin",         builtin_sin_f64,            1,  {TypeF64},                              TypeF64,    true},
    {"sinh",        builtin_sinh_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"sinh",        builtin_sinh_f64,           1,  {TypeF64},                              TypeF64,    true},
    {"sqrt",        builtin_sqrt_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"sqrt",        builtin_sqrt_f64,           1,  {TypeF64},                              TypeF64,    true},
    {"sum",         builtin_sum_i32,           -2,  {TypeI32},                              TypeI32,    true},
    {"sum",         builtin_sum_i64,           -2,  {TypeI64},                              TypeI64,    true},
    {"sum",         builtin_sum_u32,           -2,  {TypeU32},                              TypeU32,    true},
    {"sum",         builtin_sum_u64,           -2,  {TypeU64},                              TypeU64,    true},
    {"sum",         builtin_sum_f32,           -2,  {TypeF32},                              TypeF32,    true},
    {"sum",         builtin_sum_f64,           -2,  {TypeF64},                              TypeF64,    true},
    {"tan",         builtin_tan_f32,            1,  {TypeF32},                              TypeF32,    true},
    {"tan",         builtin_tan_f64,            1,  {TypeF64},                              TypeF64,    true},
    {"tanh",        builtin_tanh_f32,           1,  {TypeF32},                              TypeF32,    true},
    {"tanh",        builtin_tanh_f64,           1,  {TypeF64},                              TypeF64,    true},

    // Memory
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

static bool builtin_accepts_collection_type(const Builtin* builtin, TypeKind argument_type, TypeKind parameter_type)
{
    if (parameter_type != TypeArray) {
        return false;
    }

    if (argument_type == TypeTuple || argument_type == TypeArray) {
        return true;
    }

    if (!is_builtin_length(builtin->name)) {
        return false;
    }

    return is_slice_type(argument_type) || argument_type == TypeString;
}

static bool builtin_parameter_matches(Type argument_type, TypeKind parameter_type)
{
    Type destination = {.kind = parameter_type};

    return can_assign_type(argument_type, destination, RefNone, RefNone);
}

static bool builtin_argument_matches(const Builtin* builtin, const Type* argument_types, size_t position)
{
    Type representation = get_type_representation(argument_types[position]);
    TypeKind argument_type = representation.kind;
    TypeKind parameter_type = builtin->params[position];

    if (argument_type == TypeUnknown || builtin_accepts_collection_type(builtin, argument_type, parameter_type)) {
        return true;
    }

    return builtin_parameter_matches(argument_types[position], parameter_type);
}

static bool typed_variadic_matches(const Builtin* builtin, const Type* argument_types, size_t argument_count)
{
    if (!argument_count || !argument_types) {
        return false;
    }

    bool matches = true;

    for (size_t i = 0; i < argument_count && matches; i++) {
        TypeKind parameter_type = builtin->params[0];
        matches = builtin_parameter_matches(argument_types[i], parameter_type);
    }

    return matches;
}

static bool builtin_matches(const Builtin* builtin, const Type* argument_types, size_t argument_count)
{
    if (builtin->param_count == BUILTIN_VARIADIC) {
        return true;
    }

    if (builtin->param_count == BUILTIN_TYPED_VARIADIC) {
        return typed_variadic_matches(builtin, argument_types, argument_count);
    }

    if ((size_t)builtin->param_count != argument_count) {
        return false;
    }

    for (size_t i = 0; i < argument_count; i++) {
        if (!builtin_argument_matches(builtin, argument_types, i)) {
            return false;
        }
    }

    return true;
}

static bool builtin_call_matches(
    const Builtin* builtin, const char* name, const Type* argument_types, size_t argument_count)
{
    if (strcmp(name, builtin->name) != 0) {
        return false;
    }

    return builtin_matches(builtin, argument_types, argument_count);
}

static size_t get_builtin_argument_cost(TypeKind source, TypeKind destination, size_t count)
{
    size_t cost = get_implicit_conversion_cost(source, destination);

    if (!cost || cost == SIZE_MAX) {
        return 0;
    }

    return count * MAX_IMPLICIT_CONVERSION_COST + cost;
}

static size_t get_builtin_conversion_cost(const Builtin* builtin, const Type* types, size_t count)
{
    if (builtin->param_count == BUILTIN_VARIADIC) {
        return SIZE_MAX - 1;
    }

    size_t cost = 0;

    for (size_t i = 0; i < count; i++) {
        size_t position = builtin->param_count == BUILTIN_TYPED_VARIADIC ? 0 : i;
        cost += get_builtin_argument_cost(types[i].kind, builtin->params[position], count);
    }

    return cost;
}

static const Builtin* consider_builtin_overload(const Builtin* builtin, const char* name,
    const Type* types, size_t count, const Builtin* best, size_t* best_cost, bool* ambiguous)
{
    if (!builtin_call_matches(builtin, name, types, count)) {
        return best;
    }

    size_t cost = get_builtin_conversion_cost(builtin, types, count);

    if (cost > *best_cost) {
        return best;
    }

    *ambiguous = cost == *best_cost;
    *best_cost = cost;

    return builtin;
}

bool is_builtin_collection_copy(const Builtin* builtin)
{
    if (builtin->param_count != 1 || builtin->params[0] != TypeArray) {
        return false;
    }

    return strcmp(builtin->name, "copy") == 0;
}

bool is_builtin_exit(const char* name)
{
    return strcmp(name, "exit") == 0;
}

bool is_builtin_length(const char* name)
{
    return strcmp(name, "len") == 0;
}

bool is_builtin_name(const char* name)
{
    for (int i = 0; i < BUILTINS_MAX; i++) {
        if (strcmp(name, builtins[i].name) == 0) {
            return true;
        }
    }

    return false;
}

const Builtin* resolve_builtin(const char* name, const Type* argument_types, size_t argument_count)
{
    bool ambiguous;

    return resolve_builtin_overload(name, argument_types, argument_count, &ambiguous);
}

const Builtin* resolve_builtin_overload(const char* name, const Type* types, size_t count, bool* ambiguous)
{
    const Builtin* best = NULL;
    size_t best_cost = SIZE_MAX;
    *ambiguous = false;

    for (int i = 0; i < BUILTINS_MAX; i++) {
        best = consider_builtin_overload(&builtins[i], name, types, count, best, &best_cost, ambiguous);
    }

    if (*ambiguous) {
        return NULL;
    }

    return best;
}
