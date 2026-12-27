#include "builtin/math.h"
#include "common/math.h"
#include "common/random.h"
#include "vm/vm.h"
#include <math.h>

void builtin_abs_f32(VM*, const FunctionObject*, Value* frame)
{
    float n = AS_F32(frame[0]);
    float result = fabsf(n);

    frame[-2] = F32_VALUE(result);
}

void builtin_abs_f64(VM*, const FunctionObject*, Value* frame)
{
    double n = read_f64(frame, 0);
    double result = fabs(n);

    write_f64(frame, result);
}

void builtin_abs_i32(VM*, const FunctionObject*, Value* frame)
{
    int32_t n = AS_I32(frame[0]);
    int32_t result = n == INT32_MIN ? n : ABS(n);

    frame[-2] = I32_VALUE(result);
}

void builtin_abs_i64(VM*, const FunctionObject*, Value* frame)
{
    int64_t n = read_i64(frame, 0);
    int64_t result = n == INT64_MIN ? n : ABS(n);

    write_i64(frame, result);
}

void builtin_acos_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = acosf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_acos_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = acos(a);

    write_f64(frame, result);
}

void builtin_acosh_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = acoshf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_acosh_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = acosh(a);

    write_f64(frame, result);
}

void builtin_asin_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = asinf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_asin_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = asin(a);

    write_f64(frame, result);
}

void builtin_asinh_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = asinhf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_asinh_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = asinh(a);

    write_f64(frame, result);
}

void builtin_atan2_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float b = AS_F32(frame[1]);
    float result = atan2f(a, b);

    frame[-2] = F32_VALUE(result);
}

void builtin_atan2_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double b = read_f64(frame, 2);
    double result = atan2(a, b);

    write_f64(frame, result);
}

void builtin_atan_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = atanf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_atan_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = atan(a);

    write_f64(frame, result);
}

void builtin_atanh_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = atanhf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_atanh_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = atanh(a);

    write_f64(frame, result);
}

void builtin_cbrt_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = cbrtf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_cbrt_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = cbrt(a);

    write_f64(frame, result);
}

void builtin_ceil_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = ceilf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_ceil_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = ceil(a);

    write_f64(frame, result);
}

void builtin_cos_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = cosf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_cos_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = cos(a);

    write_f64(frame, result);
}

void builtin_cosh_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = coshf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_cosh_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = cosh(a);

    write_f64(frame, result);
}

void builtin_exp_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = expf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_exp_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = exp(a);

    write_f64(frame, result);
}

void builtin_floor_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = floorf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_floor_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = floor(a);

    write_f64(frame, result);
}

void builtin_frexp_f32(VM*, const FunctionObject*, Value* frame)
{
    float value = AS_F32(frame[0]);
    Value* result = AS_POINTER(frame[1]);
    int exponent = 0;
    float fraction = isfinite(value) ? frexpf(value, &exponent) : value;

    result[0] = F32_VALUE(fraction);
    result[1] = I32_VALUE(exponent);
}

void builtin_frexp_f64(VM*, const FunctionObject*, Value* frame)
{
    double value = read_f64(frame, 0);
    Value* result = AS_POINTER(frame[2]);
    int exponent = 0;
    double fraction = isfinite(value) ? frexp(value, &exponent) : value;

    write_f64(result + 2, fraction);
    result[2] = I32_VALUE(exponent);
}

void builtin_hypot_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float b = AS_F32(frame[1]);
    float result = hypotf(a, b);

    frame[-2] = F32_VALUE(result);
}

void builtin_hypot_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double b = read_f64(frame, 2);
    double result = hypot(a, b);

    write_f64(frame, result);
}

void builtin_ldexp_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    int32_t exponent = AS_I32(frame[1]);
    float result = ldexpf(a, exponent);

    frame[-2] = F32_VALUE(result);
}

void builtin_ldexp_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    int32_t exponent = AS_I32(frame[2]);
    double result = ldexp(a, exponent);

    write_f64(frame, result);
}

void builtin_log2_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = log2f(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_log2_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = log2(a);

    write_f64(frame, result);
}

void builtin_log10_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = log10f(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_log10_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = log10(a);

    write_f64(frame, result);
}

void builtin_log_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = logf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_log_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = log(a);

    write_f64(frame, result);
}

void builtin_pow_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float b = AS_F32(frame[1]);
    float result = powf(a, b);

    frame[-2] = F32_VALUE(result);
}

void builtin_pow_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double b = read_f64(frame, 2);
    double result = pow(a, b);

    write_f64(frame, result);
}

void builtin_pow_i32(VM*, const FunctionObject*, Value* frame)
{
    int32_t a = AS_I32(frame[0]);
    int32_t b = AS_I32(frame[1]);
    int64_t value = ipow(a, b);
    int32_t result = (int32_t)value;

    frame[-2] = I32_VALUE(result);
}

void builtin_pow_i64(VM*, const FunctionObject*, Value* frame)
{
    int64_t a = read_i64(frame, 0);
    int64_t b = read_i64(frame, 2);
    int64_t value = ipow(a, b);
    int64_t result = (int64_t)value;

    write_i64(frame, result);
}

void builtin_rand(VM* vm, const FunctionObject*, Value* frame)
{
    const uint64_t value = random_next(&vm->random);

    write_u64(frame, value);
}

void builtin_randseed(VM* vm, const FunctionObject*, Value* frame)
{
    const uint64_t seed = read_u64(frame, 0);

    random_seed(&vm->random, seed);
}

void builtin_round_f32(VM*, const FunctionObject*, Value* frame)
{
    float value = AS_F32(frame[0]);
    float result = roundf(value);

    frame[-2] = F32_VALUE(result);
}

void builtin_round_f64(VM*, const FunctionObject*, Value* frame)
{
    double value = read_f64(frame, 0);
    double result = round(value);

    write_f64(frame, result);
}

static double round_places(double value, int32_t places)
{
    double scale = pow(10.0, places);
    double scaled = value * scale;

    if (!isfinite(scaled)) {
        return value;
    }

    if (scale == 0.0) {
        return copysign(0.0, value);
    }

    return round(scaled) / scale;
}

void builtin_round_places_f32(VM*, const FunctionObject*, Value* frame)
{
    float value = AS_F32(frame[0]);
    int32_t places = AS_I32(frame[1]);
    float result = (float)round_places(value, places);

    frame[-2] = F32_VALUE(result);
}

void builtin_round_places_f64(VM*, const FunctionObject*, Value* frame)
{
    double value = read_f64(frame, 0);
    int32_t places = AS_I32(frame[2]);
    double result = round_places(value, places);

    write_f64(frame, result);
}

void builtin_sin_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = sinf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_sin_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = sin(a);

    write_f64(frame, result);
}

void builtin_sinh_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = sinhf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_sinh_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = sinh(a);

    write_f64(frame, result);
}

void builtin_sqrt_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = sqrtf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_sqrt_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = sqrt(a);

    write_f64(frame, result);
}

void builtin_tan_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = tanf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_tan_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = tan(a);

    write_f64(frame, result);
}

void builtin_tanh_f32(VM*, const FunctionObject*, Value* frame)
{
    float a = AS_F32(frame[0]);
    float result = tanhf(a);

    frame[-2] = F32_VALUE(result);
}

void builtin_tanh_f64(VM*, const FunctionObject*, Value* frame)
{
    double a = read_f64(frame, 0);
    double result = tanh(a);

    write_f64(frame, result);
}
