#include "compiler/generator/enum.h"
#include "compiler/ast/query.h"
#include "compiler/generator/aggregate.h"
#include "compiler/generator/constant.h"
#include "compiler/generator/emitter.h"
#include "compiler/generator/expression.h"
#include "compiler/generator/type_layout.h"
#include "compiler/generator/variable.h"

void clear_enum_storage(Compiler* compiler, const EnumType* enumeration, ASTNode* binding, size_t offset)
{
    size_t slots = 1;

    if (enumeration->count == 1) {
        slots = get_value_slot_count(enumeration->variants[0].payload.type);
    }

    for (size_t i = 0; i < slots; i++) {
        clear_storage_slot(compiler, binding, offset + i);
    }
}

static Operand allocate_enum(Compiler* compiler, Type type, size_t tag)
{
    size_t slots = get_value_slot_count(type);
    size_t initial = type.enumeration->count > 1 ? tag + 1 : 0;
    Operand first = compile_usize_literal(compiler, initial);

    for (size_t i = 1; i < slots; i++) {
        emit_ldi(compiler, 0);
    }

    return make_typed_operand(first.reg, true, type);
}

Operand compile_enum_value(Compiler* compiler, ASTNode* ast)
{
    Type type = get_node_representation(ast);
    size_t tag = ast->constructor_call.variant;
    Operand result = allocate_enum(compiler, type, tag);
    ASTNode* payload = ast->constructor_call.expr;
    bool owned = !payload || compile_member(compiler, type, result, tag, payload);
    bool owns_arrays = owned && is_owned_type(type);

    result.owned_members = owns_arrays ? OwnedMembersArrays : OwnedMembersNone;

    return result;
}

static void emit_payload_equality(Compiler* compiler, Type owner, Operand result,
    Operand left, Operand right, size_t index)
{
    Type type = owner.enumeration->variants[index].payload.type;

    if (type.kind == TypeVoid) {
        return;
    }

    size_t skip = skip_inactive_variant(compiler, owner, left, index, result.reg);
    size_t offset = enum_payload_offset(owner.enumeration);
    Operand a = make_typed_operand(left.reg + offset, false, type);
    Operand b = make_typed_operand(right.reg + offset, false, type);
    BinaryOperation operation = {TokenEqualEqual, type, type, type, {.kind = TypeBool}};
    Operand equal = emit_element_binary(compiler, &operation, a, b);

    emit_operand_mov(compiler, result.reg, equal);
    release_operand(compiler, equal);

    if (skip != SIZE_MAX) {
        patch_jump(compiler, skip);
    }
}

void emit_enum_equality(Compiler* compiler, Type owner, Operand result, Operand left, Operand right)
{
    const EnumType* enumeration = owner.enumeration;

    if (enumeration->count > 1) {
        emit_instruction(compiler, OpEq, result.reg, left.reg, right.reg);
    }

    for (size_t i = 0; i < enumeration->count; i++) {
        emit_payload_equality(compiler, owner, result, left, right, i);
    }
}

size_t skip_inactive_variant(Compiler* compiler, Type type, Operand source, size_t index, int equal)
{
    if (type.kind != TypeEnum || type.enumeration->count == 1) {
        return SIZE_MAX;
    }

    Operand tag = compile_usize_literal(compiler, index + 1);
    
    emit_instruction(compiler, OpEq, tag.reg, source.reg, tag.reg);

    if (equal >= 0) {
        emit_instruction(compiler, OpBandI32, tag.reg, tag.reg, equal);
    }

    release_operand(compiler, tag);

    return emit_jump(compiler, OpBz, tag.reg);
}
