#include "compiler/generator/opcode.h"
#include "compiler/generator/type_layout.h"
#include "runtime/value.h"

Opcode get_comparison_opcode(TypeKind kind, bool or_equal)
{
    if (is_signed_integer_type(kind)) {
        return or_equal ? OpLeI32 : OpLtI32;
    }

    return or_equal ? OpLeU32 : OpLtU32;
}

Opcode get_float_opcode(TypeKind kind, TokenType operator_type)
{
    switch (operator_type) {
        case TokenPlus:
        case TokenPlusEqual:
            return kind == TypeF64 ? OpAddF64 : OpAddF32;
        case TokenMinus:
        case TokenMinusEqual:
            return kind == TypeF64 ? OpSubF64 : OpSubF32;
        case TokenStar:
        case TokenStarEqual:
            return kind == TypeF64 ? OpMulF64 : OpMulF32;
        case TokenSlash:
        case TokenSlashEqual:
            return kind == TypeF64 ? OpDivF64 : OpDivF32;
        case TokenPercent:
        case TokenPercentEqual:
            return kind == TypeF64 ? OpRemF64 : OpRemF32;
        default:
            return OpHlt;
    }
}

static Opcode get_division_opcode(TypeKind kind)
{
    if (is_signed_integer_type(kind)) {
        return get_width_opcode(kind, OpIdivI64, OpIdivI32, OpIdivI16, OpIdivI8);
    }

    return get_width_opcode(kind, OpIdivU64, OpIdivU32, OpIdivU16, OpIdivU8);
}

static Opcode get_remainder_opcode(TypeKind kind)
{
    if (is_signed_integer_type(kind)) {
        return get_width_opcode(kind, OpRemI64, OpRemI32, OpRemI16, OpRemI8);
    }

    return get_width_opcode(kind, OpRemU64, OpRemU32, OpRemU16, OpRemU8);
}

static Opcode get_right_shift_opcode(TypeKind kind)
{
    if (is_signed_integer_type(kind)) {
        return get_width_opcode(kind, OpAsrI64, OpAsrI32, OpAsrI16, OpAsrI8);
    }

    return get_width_opcode(kind, OpLsrI64, OpLsrI32, OpLsrI16, OpLsrI8);
}

static Opcode get_and_opcode(TypeKind kind)
{
    return kind == TypeBool ? OpAnd : get_width_opcode(kind, OpBandI64, OpBandI32, OpBandI16, OpBandI8);
}

static Opcode get_or_opcode(TypeKind kind)
{
    return kind == TypeBool ? OpOr : get_width_opcode(kind, OpBorI64, OpBorI32, OpBorI16, OpBorI8);
}

Opcode get_integer_opcode(TypeKind kind, IntegerOperation operation)
{
    switch (operation) {
        case IntAdd:
            return get_width_opcode(kind, OpAddI64, OpAddI32, OpAddI16, OpAddI8);
        case IntSub:
            return get_width_opcode(kind, OpSubI64, OpSubI32, OpSubI16, OpSubI8);
        case IntMul:
            return get_width_opcode(kind, OpMulI64, OpMulI32, OpMulI16, OpMulI8);
        case IntDiv:
            return get_division_opcode(kind);
        case IntRem:
            return get_remainder_opcode(kind);
        case IntBand:
            return get_and_opcode(kind);
        case IntBor:
            return get_or_opcode(kind);
        case IntBxor:
            return get_width_opcode(kind, OpBxorI64, OpBxorI32, OpBxorI16, OpBxorI8);
        case IntBnot:
            return get_width_opcode(kind, OpBnotI64, OpBnotI32, OpBnotI16, OpBnotI8);
        case IntLsl:
            return get_width_opcode(kind, OpLslI64, OpLslI32, OpLslI16, OpLslI8);
        case IntLsr:
            return get_right_shift_opcode(kind);
        case IntNeg:
            return get_width_opcode(kind, OpNegI64, OpNegI32, OpNegI16, OpNegI8);
    }

    return OpHlt;
}

Opcode get_memory_load_opcode(Type type)
{
    size_t size = get_type_storage_size(type);

    switch (size) {
        case 1:
            return OpLdm8;
        case 2:
            return OpLdm16;
        case 4:
            return OpLdm32;
        default:
            return OpLdm64;
    }
}

Opcode get_memory_store_opcode(Type type)
{
    size_t size = get_type_storage_size(type);

    switch (size) {
        case 1:
            return OpStm8;
        case 2:
            return OpStm16;
        case 4:
            return OpStm32;
        default:
            return OpStm64;
    }
}

static Opcode get_float_to_integer_opcode(TypeKind source, TypeKind destination)
{
    static const Opcode opcodes[2][4] = {
        {OpF32ToI32, OpF32ToU32, OpF32ToI64, OpF32ToU64},
        {OpF64ToI32, OpF64ToU32, OpF64ToI64, OpF64ToU64}
    };

    int index = 0;

    if (!is_signed_integer_type(destination)) {
        index++;
    }

    if (is_64_bit_integer_type(destination)) {
        index += 2;
    }

    return opcodes[source == TypeF64][index];
}

static Opcode get_integer_to_float_opcode(TypeKind source, TypeKind destination)
{
    static const Opcode signed_opcodes[2][2] = {
        {OpI32ToF32, OpI32ToF64},
        {OpI64ToF32, OpI64ToF64}
    };

    static const Opcode unsigned_opcodes[2][2] = {
        {OpU32ToF32, OpU32ToF64},
        {OpU64ToF32, OpU64ToF64}
    };

    bool wide_source = is_64_bit_integer_type(source);
    bool wide_destination = destination == TypeF64;

    if (is_signed_integer_type(source)) {
        return signed_opcodes[wide_source][wide_destination];
    }

    return unsigned_opcodes[wide_source][wide_destination];
}

Opcode get_numeric_conversion_opcode(TypeKind source, TypeKind destination)
{
    if (is_integer_type(destination)) {
        return get_float_to_integer_opcode(source, destination);
    }

    if (is_integer_type(source)) {
        return get_integer_to_float_opcode(source, destination);
    }

    return OpF64ToF32;
}

static Opcode get_negation_opcode(TypeKind kind)
{
    if (kind == TypeF32) {
        return OpNegF32;
    }

    if (kind == TypeF64) {
        return OpNegF64;
    }

    return get_integer_opcode(kind, IntNeg);
}

Opcode get_prefix_opcode(TokenType operator_type, TypeKind kind)
{
    switch (operator_type) {
        case TokenKeywordNot:
            return OpNot;
        case TokenTilde:
            return get_integer_opcode(kind, IntBnot);
        case TokenMinus:
            return get_negation_opcode(kind);
        default:
            return OpHlt;
    }
}

static Opcode get_f32_three_way_opcode(TokenType operator_type)
{
    if (operator_type == TokenLess || operator_type == TokenLessEqual) {
        return OpCmpgF32;
    }

    return OpCmplF32;
}

static Opcode get_f64_three_way_opcode(TokenType operator_type)
{
    if (operator_type == TokenLess || operator_type == TokenLessEqual) {
        return OpCmpgF64;
    }

    return OpCmplF64;
}

static Opcode get_integer_three_way_opcode(TypeKind kind)
{
    size_t size = get_integer_type_size(kind);
    bool signed_type = is_signed_integer_type(kind);

    if (size == 8) {
        return signed_type ? OpCmpI64 : OpCmpU64;
    }

    return signed_type ? OpCmpI32 : OpCmpU32;
}

Opcode get_three_way_opcode(TypeKind kind, TokenType operator_type)
{
    switch (kind) {
        case TypeF32:
            return get_f32_three_way_opcode(operator_type);
        case TypeF64:
            return get_f64_three_way_opcode(operator_type);
        default:
            return get_integer_three_way_opcode(kind);
    }
}

Opcode get_value_width_opcode(Opcode opcode64, Opcode opcode32)
{
    return sizeof(Value) == 8 ? opcode64 : opcode32;
}

Opcode get_width_opcode(TypeKind kind, Opcode opcode64, Opcode opcode32, Opcode opcode16, Opcode opcode8)
{
    size_t size = get_integer_type_size(kind);

    switch (size) {
        case 8:
            return opcode64;
        case 4:
            return opcode32;
        case 2:
            return opcode16;
        case 1:
            return opcode8;
        default:
            return OpHlt;
    }
}
