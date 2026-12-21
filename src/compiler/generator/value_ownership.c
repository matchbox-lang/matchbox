#include "compiler/generator/value_ownership.h"
#include "builtin/builtin.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/generator/array.h"
#include "compiler/generator/conversion.h"
#include "compiler/generator/function.h"
#include "compiler/generator/memory.h"
#include "compiler/generator/storage_layout.h"
#include "compiler/generator/tuple.h"
#include "compiler/generator/variable.h"

Operand compile_owned_expression(Compiler* compiler, ASTNode* ast, Type type)
{
    Operand value = compile_converted_expression(compiler, ast, type, false);

    if (!is_array_type(type.kind) || !is_identifier(ast)) {
        return own_value(compiler, value, type);
    }

    ASTNode* binding = ast->identifier.symbol;

    if (!has_binding_allocation(&compiler->layout, binding)) {
        return own_value(compiler, value, type);
    }

    return move_binding_allocation(compiler, binding, value);
}

void discard_value(Compiler* compiler, Operand value)
{
    if (value.allocation) {
        emit_free(compiler, value.reg);
    }

    release_operand(compiler, value);
}

void emit_binding_cleanup(Compiler* compiler, ASTNode* binding)
{
    int reg = get_register_position(&compiler->layout, binding);
    Type type = get_node_representation(binding);

    OwnedMembers members = get_binding_owned_members(&compiler->layout, binding);

    if (type.kind == TypeTuple) {
        OwnedMembers tuple_members = members == OwnedMembersNone ? OwnedMembersArrays : members;

        emit_tuple_cleanup(compiler, type, reg, tuple_members);

        return;
    }

    if (is_array_type(type.kind) && members != OwnedMembersNone) {
        emit_array_members_cleanup(compiler, type, reg, members);
    }

    emit_free(compiler, reg);
}

bool is_allocation_value(Type type)
{
    type = get_type_representation(type);

    return type.kind == TypeString || type.kind == TypeArray;
}

Operand own_value(Compiler* compiler, Operand value, Type type)
{
    if (value.allocation || !is_allocation_value(type)) {
        return value;
    }

    type = get_type_representation(type);

    const Builtin* copy = resolve_builtin("copy", &type, 1);

    if (is_array_type(type.kind)) {
        return emit_array_copy(compiler, copy, type, value, false);
    }

    return emit_builtin_operands(compiler, copy, &type, &value, 1, false);
}

void record_binding_allocation(Compiler* compiler, ASTNode* binding, bool allocation)
{
    bool escapes = contains_vector_item(&compiler->analyzer.escaping_allocations, binding);

    set_binding_allocation(&compiler->layout, binding, allocation && !escapes);
}
