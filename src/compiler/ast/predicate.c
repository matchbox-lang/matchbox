#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"

bool is_binding_node(const ASTNode* ast)
{
    return ast && ast->type == ASTBinding;
}

bool is_constant_index(const ASTNode* ast)
{
    return is_index(ast) && ast->index.constant;
}

bool is_expression_statement(const ASTNode* ast)
{
    if (!ast) {
        return false;
    }

    switch (ast->type) {
        case ASTArray:
        case ASTTuple:
        case ASTSlice:
        case ASTIndex:
        case ASTBinary:
        case ASTBoolean:
        case ASTBuiltinCall:
        case ASTBuiltinConstant:
        case ASTCharacter:
        case ASTConditional:
        case ASTEnumValue:
        case ASTConstructorCall:
        case ASTFloat:
        case ASTFunctionCall:
        case ASTInteger:
        case ASTMatch:
        case ASTPrefix:
        case ASTString:
        case ASTIdentifier:
            return true;
        default:
            return false;
    }
}

bool is_function_call(const ASTNode* ast)
{
    return ast && ast->type == ASTFunctionCall;
}

bool is_function_definition(const ASTNode* ast)
{
    return ast && ast->type == ASTFunctionDefinition;
}

bool is_identifier(const ASTNode* ast)
{
    return ast && ast->type == ASTIdentifier;
}

bool is_index(const ASTNode* ast)
{
    return ast && (ast->type == ASTIndex || ast->type == ASTIndexAssignment);
}

bool is_inline_array_index(const ASTNode* ast)
{
    if (!ast || ast->type != ASTIndex) {
        return false;
    }

    Type source = get_node_representation(ast->index.target);
    Type result = get_node_representation(ast);
    bool array = is_contiguous_type(source.kind) && is_array_type(result.kind);

    return array && get_reference_type(ast) == RefNone;
}

bool is_none(const ASTNode* ast)
{
    return ast && ast->type == ASTNone;
}

bool is_parameter(const ASTNode* ast)
{
    return ast && ast->type == ASTParameter;
}

bool is_prefix(const ASTNode* ast)
{
    return ast && ast->type == ASTPrefix;
}

bool is_prefix_operand(const ASTNode* ast)
{
    if (!ast) {
        return false;
    }

    switch (ast->type) {
        case ASTAssignment:
            return true;
        case ASTPrefix:
        case ASTSlice:
            return false;
        default:
            return is_expression_statement(ast);
    }
}

bool is_tuple_literal(const ASTNode* ast)
{
    return ast->type == ASTTuple && !ast->tuple.initializer;
}

bool is_tuple_value(const ASTNode* ast)
{
    if (!ast) {
        return false;
    }

    Type type = get_node_representation(ast);

    return type.kind == TypeTuple && get_reference_type(ast) == RefNone;
}

bool is_type_declaration(const ASTNode* ast)
{
    return ast && (ast->type == ASTTypeDeclaration || ast->type == ASTEnumDeclaration);
}

bool is_variable_parameter(const ASTNode* ast)
{
    return is_parameter(ast) && ast->parameter.variable;
}

bool is_variable_reference(const ASTNode* ast)
{
    if (is_variable_parameter(ast)) {
        return true;
    }

    if (!is_binding_node(ast) || !ast->binding.references_payload) {
        return false;
    }

    return ast->binding.binding_type == BindingMutable;
}

bool is_variable_type(const ASTNode* ast)
{
    return ast && (ast->type == ASTParameter || ast->type == ASTBinding);
}
