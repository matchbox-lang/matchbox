#ifndef BUILTIN_MATH_H
#define BUILTIN_MATH_H

#include "runtime/function_object.h"
#include "runtime/value.h"

void builtin_abs_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_abs_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_abs_i32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_abs_i64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_acos_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_acos_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_acosh_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_acosh_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_asin_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_asin_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_asinh_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_asinh_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_atan2_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_atan2_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_atan_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_atan_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_atanh_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_atanh_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_cbrt_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_cbrt_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_ceil_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_ceil_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_cos_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_cos_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_cosh_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_cosh_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_exp_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_exp_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_floor_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_floor_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_frexp_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_frexp_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_hypot_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_hypot_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_ldexp_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_ldexp_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_log2_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_log2_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_log10_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_log10_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_log_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_log_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_pow_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_pow_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_pow_i32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_pow_i64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_rand(VM* vm, const FunctionObject* function, Value* frame);
void builtin_randseed(VM* vm, const FunctionObject* function, Value* frame);
void builtin_round_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_round_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_round_places_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_round_places_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_sin_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_sin_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_sinh_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_sinh_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_sqrt_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_sqrt_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_tan_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_tan_f64(VM* vm, const FunctionObject* function, Value* frame);
void builtin_tanh_f32(VM* vm, const FunctionObject* function, Value* frame);
void builtin_tanh_f64(VM* vm, const FunctionObject* function, Value* frame);

#endif
