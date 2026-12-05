#include "compiler/ast/query.h"
#include "builtin/builtin.h"
#include "common/array_type.h"
#include "common/tuple_type.h"
#include "common/vector.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/reference.h"

static Type get_builtin_return_type(const ASTNode* ast)
{
    TypeKind kind = ast->builtin_call.builtin->return_type_id;

    if (kind == TypeArray) {
        return get_node_data_type(ast->builtin_call.args.data[0]);
    }

    return (Type){.kind = kind};
}

static Type get_prefix_data_type(const ASTNode* ast)
{
    if (ast->prefix.type_id.kind != TypeUnknown) {
        return ast->prefix.type_id;
    }

    return get_node_data_type(ast->prefix.expr);
}

ASTNode* get_call_parameter(Vector* parameters, size_t position)
{
    ASTNode* parameter = get_vector_at(parameters, position);

    if (parameter || !parameters->count) {
        return parameter;
    }

    parameter = parameters->data[parameters->count - 1];

    return parameter->parameter.variadic ? parameter : NULL;
}

ASTNode* get_index_constant_expression(ASTNode* ast)
{
    if (!ast) {
        return NULL;
    }

    if (ast->type == ASTPrefix && ast->prefix.operator.type == TokenKeywordConst) {
        return ast;
    }

    if (ast->type != ASTVariable) {
        return NULL;
    }

    ASTNode* symbol = ast->variable.symbol;

    if (!is_variable_definition(symbol)) {
        return NULL;
    }

    if (symbol->variable_definition.binding_type == BindingMutable || symbol->variable_definition.address_taken
        || symbol->variable_definition.reference_type != RefNone) {
        return NULL;
    }

    return get_index_constant_expression(symbol->variable_definition.expr);
}

Type get_node_data_type(const ASTNode* ast)
{
    if (!ast) {
        return (Type){.kind = TypeVoid};
    }

    switch (ast->type) {
        case ASTArray:
            return ast->array.type_id;
        case ASTTuple:
            return ast->tuple.type_id;
        case ASTTypeAlias:
            return ast->type_alias.type_id;
        case ASTSlice:
            return ast->slice.type_id;
        case ASTIndex:
            return ast->index.type_id;
        case ASTConversion:
            return ast->conversion.type_id;
        case ASTBinary:
            return ast->binary.type_id;
        case ASTConditional:
            return ast->conditional.type_id;
        case ASTBoolean:
            return ast->boolean_literal.type_id;
        case ASTBuiltinCall:
            return get_builtin_return_type(ast);
        case ASTCharacter:
            return ast->character_literal.type_id;
        case ASTFloat:
            return ast->float_literal.type_id;
        case ASTFunctionCall:
            return get_node_data_type(ast->function_call.symbol);
        case ASTFunctionDefinition:
            return ast->function_definition.return_type_id;
        case ASTParameter:
            return ast->parameter.type_id;
        case ASTVariable:
            return get_node_data_type(ast->variable.symbol);
        case ASTVariableDefinition:
            return ast->variable_definition.type_id;
        case ASTPrefix:
            return get_prefix_data_type(ast);
        case ASTInteger:
            return ast->integer_literal.type_id;
        case ASTMatch:
            return ast->match.type_id;
        case ASTString:
            return ast->string_literal.type_id;
        default:
            return (Type){.kind = TypeVoid};
    }
}

Type get_node_representation(const ASTNode* ast)
{
    Type type = get_node_data_type(ast);

    return get_type_representation(type);
}

size_t get_node_slot_count(const ASTNode* ast)
{
    Type type = get_node_representation(ast);

    if (get_reference_type(ast) != RefNone && !is_slice_type(type.kind)) {
        return 1;
    }

    return get_value_slot_count(type);
}

size_t get_ownership_binding_offset(const ASTNode* ast)
{
    if (ast->type != ASTIndex && ast->type != ASTIndexAssignment) {
        return 0;
    }

    Type type = get_node_data_type(ast->index.array);
    Type type_base = get_type_representation(type);
    if (type_base.kind != TypeTuple) {
        return 0;
    }

    size_t offset = get_ownership_binding_offset(ast->index.array);
    size_t element = type_base.tuple->elements[ast->index.position].offset;

    return offset + element;
}

ASTNode* get_root_binding(const ASTNode* ast)
{
    if (ast->type == ASTIndex) {
        return get_root_binding(ast->index.array);
    }

    if (ast->type == ASTVariable) {
        return ast->variable.symbol;
    }

    return NULL;
}

Scope* get_scope(const ASTNode* ast)
{
    if (!ast) {
        return NULL;
    }

    switch (ast->type) {
        case ASTAssignment:
            return ast->assignment.scope;
        case ASTCompound:
            return ast->compound.scope;
        case ASTFunctionCall:
            return ast->function_call.scope;
        case ASTFunctionDefinition:
            return ast->function_definition.scope;
        case ASTParameter:
            return ast->parameter.scope;
        case ASTVariable:
            return ast->variable.scope;
        case ASTVariableDefinition:
            return ast->variable_definition.scope;
        default:
            return NULL;
    }
}
