#include "compiler/analyzer/expression.h"
#include "common/array_type.h"
#include "compiler/analyzer/aggregate_reference.h"
#include "compiler/analyzer/array.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/enum.h"
#include "compiler/analyzer/function.h"
#include "compiler/analyzer/index.h"
#include "compiler/analyzer/reference.h"
#include "compiler/analyzer/tuple.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/literal.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/lexer/token.h"
#include "compiler/diagnostics.h"

static _Noreturn void binary_type_error(Token token, Type left, Type right)
{
    const char* left_name = get_data_type_name(left);
    const char* right_name = get_data_type_name(right);

    Type left_base = get_type_representation(left);
    Type right_base = get_type_representation(right);

    if (left_base.kind == TypeEnum || right_base.kind == TypeEnum) {
        fatal_source_error(token.line, token.column, "Incompatible types %s and %s", left_name, right_name);
    }

    fatal_source_error(token.line, token.column, "No lossless common numeric type for %s and %s", left_name, right_name);
}

static void apply_binary_float_literal_types(ASTNode* left, ASTNode* right)
{
    Type left_type = get_node_data_type(left);
    Type left_type_base = get_type_representation(left_type);
    Type right_type = get_node_data_type(right);
    Type right_type_base = get_type_representation(right_type);

    if (!is_float_type(left_type_base.kind) || !is_float_type(right_type_base.kind)) {
        return;
    }

    TypeKind kind = get_common_numeric_type(left_type_base.kind, right_type_base.kind);
    Type type = {.kind = kind};

    if (!get_float_literal(left)) {
        type = left_type;
    }

    if (!get_float_literal(right)) {
        type = right_type;
    }

    apply_literal_type(left, type);
    apply_literal_type(right, type);
}

static void apply_exact_float_type(ASTNode* expression, ASTNode* literal, Type type)
{
    if (literal && integer_literal_fits_float(literal->integer_literal.value, type)) {
        apply_integer_literal_type(expression, type);
    }
}

static void apply_binary_integer_literal_types(ASTNode* left, ASTNode* right)
{
    Type left_type = get_node_data_type(left);
    Type left_type_base = get_type_representation(left_type);
    Type right_type = get_node_data_type(right);
    Type right_type_base = get_type_representation(right_type);
    bool negative;
    ASTNode* left_literal = get_integer_literal(left, &negative);
    ASTNode* right_literal = get_integer_literal(right, &negative);

    if (is_float_type(left_type.kind) && is_integer_type(right_type.kind)) {
        apply_exact_float_type(right, right_literal, left_type);

        return;
    }

    if (is_float_type(right_type.kind) && is_integer_type(left_type.kind)) {
        apply_exact_float_type(left, left_literal, right_type);

        return;
    }

    bool same_signedness = is_signed_integer_type(left_type_base.kind) == is_signed_integer_type(right_type_base.kind);
    bool widen_left = same_signedness && can_implicitly_widen_integer(left_type_base.kind, right_type_base.kind);

    if (left_literal && right_literal && widen_left) {
        apply_integer_literal_type(left, right_type);

        left_type = right_type;
        left_type_base = right_type_base;
    }

    if (is_integer_type(left_type_base.kind)) {
        apply_integer_literal_type(right, left_type);

        right_type = get_node_data_type(right);
        right_type_base = right_literal ? left_type_base : right_type_base;
    }

    if (is_integer_type(right_type_base.kind)) {
        apply_integer_literal_type(left, right_type);
    }
}

static Type analyze_text_binary_types(TokenType operator_type, Type left_type, Type right_type, Type* operand_type)
{
    bool left_string = left_type.kind == TypeString || left_type.kind == TypeStringSlice;
    bool right_string = right_type.kind == TypeString || right_type.kind == TypeStringSlice;
    bool left_text = left_type.kind == TypeChar || left_string;
    bool right_text = right_type.kind == TypeChar || right_string;

    if (operator_type == TokenPlus && left_text && right_text) {
        *operand_type = (Type){.kind = TypeString};

        return *operand_type;
    }

    if (left_string && right_string
        && (operator_type == TokenEqualEqual || operator_type == TokenNotEqual)) {
        *operand_type = left_type.kind == TypeStringSlice ? left_type : right_type;

        return (Type){.kind = TypeBool};
    }

    return (Type){.kind = TypeUnknown};
}

static Type resolve_binary_operand_type(Type left_type, Type right_type)
{
    if (types_equal(left_type, right_type)) {
        return left_type;
    }

    TypeKind kind = get_common_numeric_type(left_type.kind, right_type.kind);

    return (Type){.kind = kind};
}

static const char* get_binary_error(Token operator, Type left_type, Type right_type, bool float_operands)
{
    TokenType operator_type = operator.type;
    bool left_string = left_type.kind == TypeString || left_type.kind == TypeStringSlice;
    bool right_string = right_type.kind == TypeString || right_type.kind == TypeStringSlice;

    if (left_string || right_string) {
        return "Invalid operator for string operands";
    }

    if (left_type.kind == TypeBool && !is_logical_token(operator_type) && !is_equality_token(operator_type)) {
        return "Invalid operator for bool operands";
    }

    if (left_type.kind == TypeChar && !is_character_comparison_token(operator_type)) {
        return "Invalid operator for char operands";
    }

    if (is_logical_token(operator_type) && left_type.kind != TypeBool) {
        return "Logical operators require bool operands";
    }

    if (is_comparison_token(operator_type) && !is_integer_type(left_type.kind)
        && !float_operands && left_type.kind != TypeChar) {
        return "Comparison operators require compatible operand types";
    }

    if (operator_type == TokenPower && left_type.kind != TypeI32) {
        return "Invalid operands for binary operator";
    }

    if (float_operands && !is_term_token(operator_type)
        && !is_factor_token(operator_type) && !is_comparison_token(operator_type)
        && !is_equality_token(operator_type)) {
        return "Invalid operands for binary operator";
    }

    return NULL;
}

static Type resolve_binary_result_type(TokenType operator_type, Type operand_type)
{
    if (operator_type == TokenSpaceship) {
        return (Type){.kind = TypeI32};
    }

    if (is_bool_operator_token(operator_type)) {
        return (Type){.kind = TypeBool};
    }

    return operand_type;
}

static void analyze_binary_types(ASTNode* ast, Type left_type, Type right_type)
{
    ast->binary.type_id = analyze_binary_operand_types(
        ast->binary.operator, left_type, right_type, &ast->binary.operand_type);
}

static void infer_negated_integer_literal_type(ASTNode* ast)
{
    bool negative;
    ASTNode* literal = get_integer_literal(ast, &negative);

    if (!literal || !negative) {
        return;
    }

    if (literal->integer_literal.type_id.kind != TypeUnknown) {
        return;
    }

    apply_integer_literal_type(ast, (Type){.kind = TypeI64});
}

static void analyze_constant_expression(Analyzer* analyzer, ASTNode* ast, Type expected, ReferenceType reference)
{
    Scope* previous = analyzer->constant_scope;
    FunctionPath* previous_functions = analyzer->constant_functions;
    analyzer->constant_scope = analyzer->current_scope;
    analyzer->constant_functions = analyzer->function_path;

    if (expected.kind == TypeUnknown) {
        analyze_node(analyzer, ast->prefix.expr);
    } else {
        analyze_compound_operand(analyzer, ast->prefix.expr, expected, reference);
    }

    analyzer->constant_scope = previous;
    analyzer->constant_functions = previous_functions;

    if (get_reference_type(ast->prefix.expr) != RefNone || get_node_representation(ast).kind == TypeVoid) {
        semantic_error("Constant expression must produce a value", ast->prefix.operator);
    }
}

static void apply_scalar_binary_literal_types(ASTNode* ast, Type left_type, Type right_type)
{
    if (left_type.kind == TypeNominal) {
        apply_literal_type(ast->binary.right_expr, left_type);
    }

    if (right_type.kind == TypeNominal) {
        apply_literal_type(ast->binary.left_expr, right_type);
    }

    TokenType operator_type = ast->binary.operator.type;
    bool comparison = is_comparison_token(operator_type) || is_equality_token(operator_type);

    if (comparison) {
        apply_binary_float_literal_types(ast->binary.left_expr, ast->binary.right_expr);
    }

    apply_binary_integer_literal_types(ast->binary.left_expr, ast->binary.right_expr);
}

static void track_array_operator_read(ASTNode* operand)
{
    if (is_identifier(operand)) {
        track_non_escaping_member_read(operand->identifier.symbol);
    }
}

static bool needs_binary_forwarding(Token operator, Type left, Type right)
{
    Type a = get_type_representation(left);
    Type b = get_type_representation(right);
    bool left_field = a.kind == TypeTuple && a.tuple->transparent;
    bool right_field = b.kind == TypeTuple && b.tuple->transparent;

    return (left_field || right_field) && !supports_binary(operator, left, right);
}

void analyze_binary(Analyzer* analyzer, ASTNode* ast)
{
    analyze_node(analyzer, ast->binary.left_expr);

    Type left_type = get_node_data_type(ast->binary.left_expr);
    Type left_type_base = get_type_representation(left_type);
    Type expected = left_type_base.kind == TypeEnum ? left_type : (Type){0};

    analyze_node_as(analyzer, ast->binary.right_expr, expected, RefNone);

    Type right_type = get_node_data_type(ast->binary.right_expr);
    Token operator = ast->binary.operator;

    while (needs_binary_forwarding(operator, left_type, right_type)) {
        forward_field(analyzer, ast->binary.left_expr, operator);
        forward_field(analyzer, ast->binary.right_expr, operator);
        left_type = get_node_data_type(ast->binary.left_expr);
        right_type = get_node_data_type(ast->binary.right_expr);
    }

    left_type_base = get_type_representation(left_type);
    Type right_type_base = get_type_representation(right_type);

    bool aggregate = is_aggregate_type(left_type_base.kind) || is_aggregate_type(right_type_base.kind);

    if (aggregate) {
        track_array_operator_read(ast->binary.left_expr);
        track_array_operator_read(ast->binary.right_expr);

        ast->binary.type_id = analyze_value_binary_types(
            analyzer, ast->binary.operator, left_type, right_type, &ast->binary.operand_type);

        return;
    }

    apply_scalar_binary_literal_types(ast, left_type, right_type);

    left_type = get_node_data_type(ast->binary.left_expr);
    right_type = get_node_data_type(ast->binary.right_expr);

    analyze_binary_types(ast, left_type, right_type);
}

Type analyze_binary_operand_types(Token operator, Type left_type, Type right_type, Type* operand_type)
{
    Type right_type_base = get_type_representation(right_type);
    Type left_type_base = get_type_representation(left_type);

    if (left_type_base.kind == TypeTuple || right_type_base.kind == TypeTuple) {
        semantic_error("Invalid operator for tuple operands", operator);
    }

    bool nominal = left_type.kind == TypeNominal || right_type.kind == TypeNominal;

    if (nominal && !types_equal(left_type, right_type)) {
        binary_type_error(operator, left_type, right_type);
    }

    Type text_type = analyze_text_binary_types(operator.type, left_type_base, right_type_base, operand_type);

    if (text_type.kind != TypeUnknown) {
        return text_type;
    }

    *operand_type = resolve_binary_operand_type(left_type, right_type);

    if (operand_type->kind == TypeUnknown) {
        binary_type_error(operator, left_type, right_type);
    }

    Type operand_base = get_type_representation(*operand_type);
    bool float_operands = is_float_type(operand_base.kind);

    const char* error = get_binary_error(operator, left_type_base, right_type_base, float_operands);

    if (error) {
        fatal_source_error(operator.line, operator.column, "%s", error);
    }

    return resolve_binary_result_type(operator.type, *operand_type);
}

void analyze_compound_operand(Analyzer* analyzer, ASTNode* ast, Type expected, ReferenceType reference)
{
    bool constant = ast->type == ASTPrefix && ast->prefix.operator.type == TokenKeywordConst;

    if (constant && expected.kind != TypeUnknown) {
        clear_aggregate_references(analyzer, ast);
        analyze_constant_expression(analyzer, ast, expected, reference);

        return;
    }

    Type base = get_type_representation(expected);
    bool array_literal = ast->type == ASTArray && !ast->array.fill;

    if (base.kind == TypeArray && array_literal) {
        apply_declared_type(ast, expected, reference);
        analyze_array_compound_operand(analyzer, ast);

        return;
    }

    if (base.kind == TypeTuple && is_tuple_literal(ast)) {
        apply_declared_type(ast, expected, reference);
        analyze_tuple_compound_operand(analyzer, ast);

        return;
    }

    analyze_node_as(analyzer, ast, expected, reference);
}

void analyze_prefix(Analyzer* analyzer, ASTNode* ast, Type expected)
{
    if (ast->prefix.operator.type == TokenKeywordConst) {
        analyze_constant_expression(analyzer, ast, expected, RefNone);

        return;
    }

    if (get_reference_type(ast) != RefNone) {
        analyze_reference(analyzer, ast);

        return;
    }

    infer_negated_integer_literal_type(ast);
    analyze_node(analyzer, ast->prefix.expr);

    Type type = get_node_data_type(ast->prefix.expr);
    Token operator = ast->prefix.operator;
    const char* error = get_prefix_error(operator, type);

    while (error && forward_field(analyzer, ast->prefix.expr, operator)) {
        type = get_node_data_type(ast->prefix.expr);
        error = get_prefix_error(operator, type);
    }

    if (error) {
        fatal_source_error(operator.line, operator.column, "%s", error);
    }

    track_array_operator_read(ast->prefix.expr);
}

Type analyze_value_binary_types(Analyzer* analyzer, Token operator, Type left, Type right, Type* operand_type)
{
    Type left_base = get_type_representation(left);
    Type right_base = get_type_representation(right);
    bool left_nominal = left.kind == TypeNominal && is_aggregate_type(left_base.kind);
    bool right_nominal = right.kind == TypeNominal && is_aggregate_type(right_base.kind);
    bool nominal = left_nominal || right_nominal;

    if (nominal && !types_equal(left, right)) {
        binary_type_error(operator, left, right);
    }

    Type result;

    if (is_array_type(left_base.kind) || is_array_type(right_base.kind)) {
        result = analyze_array_binary_types(analyzer, operator, left, right, operand_type);
    } else if (left_base.kind == TypeEnum) {
        result = analyze_enum_binary(analyzer, operator, left_base, operand_type);
    } else if (left_base.kind == TypeTuple || right_base.kind == TypeTuple) {
        result = analyze_tuple_binary(analyzer, operator, left, right, operand_type);
    } else {
        result = analyze_binary_operand_types(operator, left, right, operand_type);
    }

    if (types_equal(result, left_base)) {
        result = left;
    }

    return result;
}

const char* get_prefix_error(Token operator, Type type)
{
    Type type_base = get_type_representation(type);

    if (is_array_type(type_base.kind) && has_reference_members(type_base)) {
        return "Array prefix operators require value elements";
    }

    if (is_array_type(type_base.kind)) {
        type = get_array_leaf_type(type);
        type_base = get_type_representation(type);
    }

    if (type_base.kind == TypeTuple) {
        return get_tuple_prefix_error(operator, type_base);
    }

    if (operator.type == TokenKeywordNot && type_base.kind != TypeBool) {
        return "Logical not requires a bool operand";
    }

    if (operator.type == TokenTilde && !is_integer_type(type_base.kind)) {
        return "Bitwise complement requires an integer operand";
    }

    if (type_base.kind == TypeString) {
        return "Invalid prefix operator for string operands";
    }

    if (type_base.kind == TypeChar) {
        return "Invalid prefix operator for char operands";
    }

    bool numeric = is_signed_integer_type(type_base.kind) || is_float_type(type_base.kind);

    if (operator.type == TokenMinus && !numeric) {
        return "Negation requires a signed numeric operand";
    }

    return NULL;
}

bool supports_binary(Token operator, Type left, Type right)
{
    bool nominal = left.kind == TypeNominal || right.kind == TypeNominal;

    if (nominal && !types_equal(left, right)) {
        return false;
    }

    left = get_type_representation(left);
    right = get_type_representation(right);

    if (left.kind == TypeTuple || right.kind == TypeTuple) {
        return supports_tuple_binary(operator, left, right);
    }

    Type operand;
    Type text = analyze_text_binary_types(operator.type, left, right, &operand);

    if (text.kind != TypeUnknown) {
        return true;
    }

    operand = resolve_binary_operand_type(left, right);
    bool floating = is_float_type(operand.kind);

    return operand.kind != TypeUnknown && !get_binary_error(operator, left, right, floating);
}
