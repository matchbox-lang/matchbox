#include "compiler/ast/query.h"
#include "common/array_type.h"
#include "common/tuple_type.h"
#include "common/vector.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/predicate.h"

static Type get_builtin_return_type(const ASTNode* ast)
{
    Type result = ast->builtin_call.result;

    if (result.kind == TypeArray) {
        return get_node_data_type(ast->builtin_call.args.data[0]);
    }

    return result;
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

    if (ast->type != ASTIdentifier) {
        return NULL;
    }

    ASTNode* symbol = ast->identifier.symbol;

    if (!is_binding_node(symbol)) {
        return NULL;
    }

    if (symbol->binding.binding_type == BindingMutable || symbol->binding.address_taken
        || symbol->binding.reference_type != RefNone) {
        return NULL;
    }

    return get_index_constant_expression(symbol->binding.expr);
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
        case ASTEnumDeclaration:
        case ASTTypeDeclaration:
            return ast->type_declaration.type_id;
        case ASTSlice:
            return ast->slice.type_id;
        case ASTIndex:
            return ast->index.type_id;
        case ASTEnumValue:
        case ASTConstructorCall:
            return ast->constructor_call.type_id;
        case ASTBinary:
            return ast->binary.type_id;
        case ASTConditional:
            return ast->conditional.type_id;
        case ASTBoolean:
            return ast->boolean_literal.type_id;
        case ASTBuiltinCall:
            return get_builtin_return_type(ast);
        case ASTBuiltinConstant:
            return get_node_data_type(ast->builtin_constant.literal);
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
        case ASTIdentifier:
            return get_node_data_type(ast->identifier.symbol);
        case ASTBinding:
            return ast->binding.type_id;
        case ASTPrefix:
            return get_prefix_data_type(ast);
        case ASTInteger:
            return ast->integer_literal.type_id;
        case ASTMatch:
            return ast->match.type_id;
        case ASTString:
            return ast->string_literal.type_id;
        case ASTStringInterpolation:
            return (Type){.kind = TypeString};
        default:
            return (Type){.kind = TypeVoid};
    }
}

Type get_node_representation(const ASTNode* ast)
{
    Type type = get_node_data_type(ast);

    return get_type_representation(type);
}

size_t get_ownership_binding_offset(const ASTNode* ast)
{
    if (ast->type != ASTIndex && ast->type != ASTIndexAssignment) {
        return 0;
    }

    Type type = get_node_data_type(ast->index.target);
    Type type_base = get_type_representation(type);
    size_t offset = get_ownership_binding_offset(ast->index.target);

    if (type_base.kind == TypeArray && has_reference_members(type_base)) {
        ValueMember element = get_array_element(type_base.array, ast->index.position);

        return offset + element.leaf_offset;
    }

    if (type_base.kind != TypeTuple) {
        return offset;
    }

    return offset + type_base.tuple->elements[ast->index.position].leaf_offset;
}

ASTNode* get_root_binding(const ASTNode* ast)
{
    if (ast->type == ASTIndex) {
        return get_root_binding(ast->index.target);
    }

    if (ast->type == ASTIdentifier) {
        return ast->identifier.symbol;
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
        case ASTIdentifier:
            return ast->identifier.scope;
        case ASTBinding:
            return ast->binding.scope;
        default:
            return NULL;
    }
}

ASTNode* get_tuple_element_expression(const ASTNode* ast, size_t index)
{
    ASTNode* value = ast->tuple.elements.data[index];

    if (value) {
        return value;
    }

    Type type = get_node_representation(ast);

    return type.tuple->elements[index].default_value;
}
