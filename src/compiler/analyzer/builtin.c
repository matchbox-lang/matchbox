#include "compiler/analyzer/builtin.h"
#include "builtin/builtin.h"
#include "common/errors.h"
#include "common/tuple_type.h"
#include "common/vector.h"
#include "compiler/analyzer/aggregate_reference.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/index.h"
#include "compiler/analyzer/tuple.h"
#include "compiler/ast/query.h"
#include "compiler/diagnostics.h"
#include "runtime/string_object.h"

static _Noreturn void invalid_builtin_arguments_error(Token token)
{
    fatal_token_error(token, "", "Invalid arguments to builtin ");
}

static void validate_variadic_arguments(Analyzer* analyzer, Vector* args, Token token)
{
    for (size_t i = 0; i < args->count; i++) {
        ASTNode* argument = args->data[i];
        Type value = forward_operand(analyzer, argument, token, (Type){0});
        Type type = get_type_representation(value);
        bool valid = is_printable_type(type.kind);

        if (!valid) {
            semantic_token_error("Invalid value in variadic builtin call ", token);
        }
    }
}

static void analyze_aggregate_copy(Analyzer* analyzer, ASTNode* ast, ASTNode* argument, Token token)
{
    Type type = get_node_data_type(argument);
    size_t leaves = count_type_leaves(type);

    if (has_exclusive_member(type)) {
        semantic_error("Cannot copy a value containing an exclusive reference", token);
    }

    copy_aggregate_references(analyzer, ast, argument, 0, 0, leaves);
}

static void validate_builtin_call(Analyzer* analyzer, ASTNode* ast, const Builtin* builtin, Token token)
{
    size_t count = count_vector(&ast->function_call.args);

    if (builtin->param_count < 0) {
        validate_variadic_arguments(analyzer, &ast->function_call.args, token);

        return;
    }

    if (count != (size_t)builtin->param_count) {
        semantic_token_error("Invalid arguments to function ", token);
    }

    if (is_builtin_aggregate_copy(builtin)) {
        analyze_aggregate_copy(analyzer, ast, ast->function_call.args.data[0], token);
    }

    if (builtin->params[0] == TypeArray) {
        return;
    }

    for (size_t i = 0; i < count; i++) {
        ASTNode* arg = get_vector_at(&ast->function_call.args, i);
        apply_literal_type(arg, (Type){.kind = builtin->params[i]});

        Type argument_type = get_node_data_type(arg);
        Type parameter_type = {.kind = builtin->params[i]};

        if (!can_assign_type(argument_type, parameter_type, RefNone, RefNone)) {
            semantic_token_error("Invalid arguments to function ", token);
        }
    }
}

static Type get_builtin_argument_type(ASTNode* argument)
{
    Type type = get_node_data_type(argument);
    Type type_base = get_type_representation(type);

    if (type_base.kind == TypeUnknown) {
        return (Type){.kind = TypeU64};
    }

    return type;
}

static size_t get_builtin_argument_cost(const Builtin* builtin, const void* args, size_t position)
{
    const Vector* arguments = args;
    ASTNode* argument = arguments->data[position];
    const Type destination = {.kind = builtin->params[position]};

    if (destination.kind == TypeUnknown || destination.kind == TypeArray) {
        const Type type = get_builtin_argument_type(argument);

        return get_builtin_type_cost(builtin, type, position);
    }

    return get_argument_conversion_cost(argument, destination);
}

static const Builtin* find_builtin_overload(ASTNode* ast)
{
    const char* name = ast->function_call.id->chars;
    const Vector* args = &ast->function_call.args;
    bool ambiguous;
    const Builtin* builtin = resolve_builtin_overload(name, args, args->count, get_builtin_argument_cost, &ambiguous);

    if (ambiguous) {
        semantic_token_error("Ambiguous overload for builtin ", ast->function_call.token);
    }

    return builtin;
}

static void validate_builtin_resolution(ASTNode* ast, const Builtin* builtin)
{
    if (builtin) {
        return;
    }

    if (is_registered_builtin(ast->function_call.id->chars)) {
        invalid_builtin_arguments_error(ast->function_call.token);
    }

    symbol_error(" is undefined", ast->function_call.token);
}

void analyze_builtin_call(Analyzer* analyzer, ASTNode* ast)
{
    analyze_expression_nodes(analyzer, &ast->builtin_call.args);

    const Builtin* builtin = ast->builtin_call.builtin;

    if (is_builtin_aggregate_copy(builtin)) {
        analyze_aggregate_copy(analyzer, ast, ast->builtin_call.args.data[0], ast->builtin_call.token);
    }

    if (builtin->param_count >= 0) {
        return;
    }

    Token token = ast->builtin_call.token;

    validate_variadic_arguments(analyzer, &ast->builtin_call.args, token);
}

void analyze_string_constructor(Analyzer* analyzer, ASTNode* ast)
{
    const Builtin* builtin = resolve_builtin("string", NULL, 0);

    validate_constant_builtin(analyzer, builtin, ast->function_call.token);
    validate_builtin_call(analyzer, ast, builtin, ast->function_call.token);
    convert_call_to_builtin_call(ast, builtin, (Type){.kind = builtin->return_type_id});
}

void analyze_string_interpolation(Analyzer* analyzer, ASTNode* ast)
{
    const Builtin* builtin = resolve_builtin("string", NULL, 0);

    convert_string_interpolation_to_builtin_call(ast, builtin);
    analyze_builtin_call(analyzer, ast);
}

static TypeKind get_bitcast_destination(const ASTNode* ast)
{
    const Vector* types = &ast->function_call.type_args;

    if (types->count > 1) {
        semantic_token_error("Expected one destination type for ", ast->function_call.token);
    }

    if (types->count == 1) {
        const Type* destination = types->data[0];

        return destination->kind;
    }

    if (ast->function_call.expected_result.kind == TypeUnknown) {
        semantic_token_error("Cannot infer destination type for ", ast->function_call.token);
    }

    return ast->function_call.expected_result.kind;
}

static TypeKind validate_bitcast(const ASTNode* ast)
{
    Token token = ast->function_call.token;
    TypeKind destination = get_bitcast_destination(ast);
    ASTNode* argument = ast->function_call.args.data[0];
    Type source = get_builtin_argument_type(argument);
    size_t source_size = get_numeric_type_size(source.kind);
    size_t destination_size = get_numeric_type_size(destination);

    if (!source_size || !destination_size) {
        semantic_token_error("Expected integer or floating-point types for ", token);
    }

    if (source_size != destination_size) {
        semantic_token_error("Expected equally sized types for ", token);
    }

    apply_literal_type(argument, source);

    return destination;
}

static Type resolve_builtin_result(Analyzer* analyzer, const Builtin* builtin)
{
    Type result = {.kind = builtin->return_type_id};

    if (!is_builtin_name(builtin, "frexp")) {
        return result;
    }

    TupleType* tuple = create_tuple_type(2);
    tuple->elements[0] = (TupleElement){.type.kind = builtin->params[0], .reference = RefNone};
    tuple->elements[1] = (TupleElement){.type.kind = TypeI32, .reference = RefNone};
    result.tuple = tuple;
    resolve_tuple_type(analyzer, &result);

    return result;
}

void resolve_builtin_call(Analyzer* analyzer, ASTNode* ast)
{
    const Builtin* builtin = find_builtin_overload(ast);

    while (!builtin && forward_arguments(analyzer, ast)) {
        builtin = find_builtin_overload(ast);
    }

    validate_builtin_resolution(ast, builtin);

    bool bitcast = is_builtin_name(builtin, "bitcast");

    if (!bitcast && ast->function_call.type_args.count) {
        semantic_token_error("Type arguments require a generic function: ", ast->function_call.token);
    }

    validate_constant_builtin(analyzer, builtin, ast->function_call.token);

    if (bitcast) {
        TypeKind destination = validate_bitcast(ast);
        convert_call_to_builtin_call(ast, builtin, (Type){.kind = destination});

        return;
    }

    validate_builtin_call(analyzer, ast, builtin, ast->function_call.token);
    Type result = resolve_builtin_result(analyzer, builtin);
    convert_call_to_builtin_call(ast, builtin, result);
}

void validate_constant_builtin(Analyzer* analyzer, const Builtin* builtin, Token token)
{
    if (!analyzer->constant_scope || builtin->constant_evaluable) {
        return;
    }

    fatal_token_error(token, " during constant evaluation", "Cannot call builtin ");
}
