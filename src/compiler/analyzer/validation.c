#include "compiler/analyzer/validation.h"
#include "compiler/ast/match.h"
#include "compiler/ast/query.h"
#include "compiler/cleanup.h"
#include "compiler/constant.h"
#include "compiler/diagnostics.h"

static void validate_node(const ASTNode* ast, bool check_zero);

static void validate_nodes(const Vector* nodes, size_t start, bool check_zero)
{
    for (size_t i = start; i < nodes->count; i++) {
        const ASTNode* node = nodes->data[i];

        validate_node(node, check_zero);
    }
}

static void validate_zero_divisor(const ASTNode* divisor, Token operator, Type type, bool check_zero)
{
    Type type_base = get_type_representation(type);

    bool division = operator.type == TokenSlash || operator.type == TokenSlashEqual;
    bool remainder = operator.type == TokenPercent || operator.type == TokenPercentEqual;

    if (!check_zero || !is_integer_type(type_base.kind) || (!division && !remainder)) {
        return;
    }

    ConstantValue value = {0};
    bool constant = evaluate_constant(divisor, &value);

    if (!constant || value.integer != 0) {
        return;
    }

    fatal_source_error(operator.line, operator.column, "Division by zero");
}

static bool should_check_right_divisor(const ASTNode* ast, bool check_zero)
{
    if (!check_zero) {
        return false;
    }

    if (!is_logical_token(ast->binary.operator.type)) {
        return true;
    }

    ConstantValue left = {0};
    bool constant = evaluate_constant(ast->binary.left_expr, &left);

    if (!constant) {
        return false;
    }

    return (left.integer != 0) == (ast->binary.operator.type == TokenKeywordAnd);
}

static void validate_binary(const ASTNode* ast, bool check_zero)
{
    validate_node(ast->binary.left_expr, check_zero);

    bool check_right = should_check_right_divisor(ast, check_zero);

    validate_node(ast->binary.right_expr, check_right);
    validate_zero_divisor(ast->binary.right_expr, ast->binary.operator, ast->binary.operand_type, check_zero);
}

static void validate_constructor_call(const ASTNode* ast, bool check_zero)
{
    validate_node(ast->constructor_call.expr, check_zero);

    ConstantValue value = {0};
    bool constant = evaluate_constant(ast, &value);
    Type source = get_node_data_type(ast->constructor_call.expr);
    Type source_base = get_type_representation(source);

    Type destination = get_node_representation(ast);
    bool character_source = source_base.kind == TypeU8 || source_base.kind == TypeChar;

    if (constant || destination.kind != TypeChar || character_source) {
        return;
    }

    Token token = ast->constructor_call.token;

    fatal_source_error(token.line, token.column, "The char constructor requires a constant integer or a u8 argument");
}

static void validate_assignment(const ASTNode* ast, bool check_zero)
{
    validate_node(ast->assignment.expr, check_zero);

    Type type = get_node_data_type(ast->assignment.symbol);

    validate_zero_divisor(ast->assignment.expr, ast->assignment.operator, type, check_zero);
}

static void validate_conditional(const ASTNode* ast, bool check_zero)
{
    validate_node(ast->conditional.condition, check_zero);
    validate_node(ast->conditional.then_branch, check_zero);
    validate_node(ast->conditional.else_branch, check_zero);
}

static void validate_match_arm(const MatchArm* arm, bool check_zero)
{
    validate_node(arm->pattern, check_zero);
    validate_node(arm->guard, check_zero);
    validate_node(arm->branch, check_zero);
}

static void validate_match(const ASTNode* ast, bool check_zero)
{
    validate_node(ast->match.subject, check_zero);

    for (size_t i = 0; i < ast->match.arms.count; i++) {
        const MatchArm* arm = ast->match.arms.data[i];

        validate_match_arm(arm, check_zero);
    }
}

static void validate_index(const ASTNode* ast, bool check_zero)
{
    validate_node(ast->index.target, check_zero);
    validate_node(ast->index.index, check_zero);
    validate_node(ast->index.value, check_zero);
    validate_zero_divisor(ast->index.value, ast->index.operator, ast->index.type_id, check_zero);
}

static void validate_node(const ASTNode* ast, bool check_zero)
{
    if (!ast) {
        return;
    }

    switch (ast->type) {
        case ASTSlice:
            validate_node(ast->slice.expr, check_zero);
            validate_node(ast->slice.start, check_zero);
            validate_node(ast->slice.end, check_zero);
            validate_string_slice_constant(ast);
            break;
        case ASTArray:
            validate_nodes(&ast->array.elements, 0, check_zero);
            break;
        case ASTTuple:
            validate_nodes(&ast->tuple.elements, 0, check_zero);
            break;
        case ASTIndex:
        case ASTIndexAssignment:
            validate_index(ast, check_zero);
            break;
        case ASTAssignment:
            validate_assignment(ast, check_zero);
            break;
        case ASTBinary:
            validate_binary(ast, check_zero);
            break;
        case ASTBuiltinCall:
            validate_nodes(&ast->builtin_call.args, 0, check_zero);
            break;
        case ASTCompound:
            validate_nodes(&ast->compound.statements, 0, check_zero);
            break;
        case ASTConditional:
            validate_conditional(ast, check_zero);
            break;
        case ASTEnumValue:
            validate_node(ast->constructor_call.expr, check_zero);
            break;
        case ASTConstructorCall:
            validate_constructor_call(ast, check_zero);
            break;
        case ASTFunctionCall:
            validate_nodes(&ast->function_call.args, 0, check_zero);
            break;
        case ASTTestBlock:
            validate_node(ast->test_block.function, check_zero);
            break;
        case ASTFunctionDefinition: {
            ASTNode* body = get_function_analysis_body(ast);

            validate_nodes(&ast->function_definition.params, 0, check_zero);
            validate_node(body, check_zero);

            break;
        }
        case ASTMatch:
            validate_match(ast, check_zero);
            break;
        case ASTParameter:
            validate_node(ast->parameter.default_value, check_zero);
            break;
        case ASTPrefix:
            validate_node(ast->prefix.expr, check_zero);
            break;
        case ASTReturn:
            validate_node(ast->return_statement.expr, check_zero);
            break;
        case ASTBinding:
            validate_node(ast->binding.expr, check_zero);
            break;
        case ASTFor:
            validate_node(ast->for_statement.array, check_zero);
            validate_node(ast->for_statement.end, check_zero);
            validate_node(ast->for_statement.body, check_zero);
            break;
        case ASTWhile:
            validate_node(ast->while_statement.condition, check_zero);
            validate_node(ast->while_statement.body, check_zero);
            break;
        default:
            break;
    }
}

void validate_constant_expression(const ASTNode* ast)
{
    validate_node(ast, true);
}

void validate_constant_expressions(const ASTNode* ast, size_t start)
{
    validate_nodes(&ast->compound.statements, start, true);
}

void validate_reference_replacement(Type type, Token token, bool releases_allocation)
{
    CleanupType cleanup = get_cleanup_type(type);

    if (cleanup == CleanupNone || (cleanup == CleanupAllocation && releases_allocation)) {
        return;
    }

    semantic_error("Cannot replace a value requiring cleanup through a reference", token);
}
