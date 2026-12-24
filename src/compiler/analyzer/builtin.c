#include "compiler/analyzer/builtin.h"
#include "builtin/builtin.h"
#include "common/errors.h"
#include "common/memory.h"
#include "common/vector.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/tuple.h"
#include "compiler/ast/query.h"
#include "compiler/diagnostics.h"
#include "runtime/string_object.h"

static _Noreturn void invalid_builtin_arguments_error(Token token)
{
    fatal_token_error(token, "", "Invalid arguments to builtin ");
}

static void validate_variadic_arguments(Vector* args, Token token)
{
    for (size_t i = 0; i < args->count; i++) {
        ASTNode* argument = args->data[i];
        Type type = get_node_representation(argument);
        bool valid = is_printable_type(type.kind);

        if (!valid) {
            semantic_token_error("Invalid value in variadic builtin call ", token);
        }
    }
}

static void validate_builtin_call(Analyzer* analyzer, ASTNode* ast, const Builtin* builtin, Token token)
{
    size_t count = count_vector(&ast->function_call.args);

    if (builtin->param_count < 0) {
        validate_variadic_arguments(&ast->function_call.args, token);

        return;
    }

    if (count != (size_t)builtin->param_count) {
        semantic_token_error("Invalid arguments to function ", token);
    }

    if (is_builtin_collection_copy(builtin)) {
        analyze_tuple_copy(analyzer, ast, ast->function_call.args.data[0], token);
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

static void convert_builtin_call(ASTNode* ast, const Builtin* builtin)
{
    Vector args = ast->function_call.args;
    Token token = ast->function_call.token;

    free_type_argument_vector(&ast->function_call.type_args);
    free_vector(&ast->function_call.reference_origins);
    free_vector(&ast->function_call.exclusive_argument_origins);
    free_vector(&ast->function_call.shared_argument_origins);
    free_string_object(ast->function_call.id);

    ast->type = ASTBuiltinCall;
    ast->builtin_call.builtin = builtin;
    ast->builtin_call.args = args;
    ast->builtin_call.token = token;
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

static const Builtin* find_builtin_overload(ASTNode* ast)
{
    size_t count = ast->function_call.args.count;
    Type* argument_types = NULL;

    if (count > SIZE_MAX / sizeof(Type)) {
        out_of_memory_error();
    }

    if (count) {
        argument_types = allocate_memory(count * sizeof(Type));
    }

    for (size_t i = 0; i < count; i++) {
        argument_types[i] = get_builtin_argument_type(ast->function_call.args.data[i]);
    }

    bool ambiguous;
    const Builtin* builtin = resolve_builtin_overload(ast->function_call.id->chars, argument_types, count, &ambiguous);

    free_memory(argument_types);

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

    if (is_builtin_name(ast->function_call.id->chars)) {
        invalid_builtin_arguments_error(ast->function_call.token);
    }

    symbol_error(" is undefined", ast->function_call.token);
}

void analyze_builtin_call(Analyzer* analyzer, ASTNode* ast)
{
    analyze_expression_nodes(analyzer, &ast->builtin_call.args);

    const Builtin* builtin = ast->builtin_call.builtin;

    if (is_builtin_collection_copy(builtin)) {
        analyze_tuple_copy(analyzer, ast, ast->builtin_call.args.data[0], ast->builtin_call.token);
    }

    if (builtin->param_count >= 0) {
        return;
    }

    Token token = ast->builtin_call.token;

    validate_variadic_arguments(&ast->builtin_call.args, token);
}

void analyze_string_constructor(Analyzer* analyzer, ASTNode* ast)
{
    const Builtin* builtin = resolve_builtin("string", NULL, 0);

    validate_constant_builtin(analyzer, builtin, ast->function_call.token);
    validate_builtin_call(analyzer, ast, builtin, ast->function_call.token);
    convert_builtin_call(ast, builtin);
}

void analyze_string_interpolation(Analyzer* analyzer, ASTNode* ast)
{
    const Builtin* builtin = resolve_builtin("string", NULL, 0);

    convert_string_interpolation_to_builtin_call(ast, builtin);
    analyze_builtin_call(analyzer, ast);
}

void resolve_builtin_call(Analyzer* analyzer, ASTNode* ast)
{
    const Builtin* builtin = find_builtin_overload(ast);

    validate_builtin_resolution(ast, builtin);
    validate_constant_builtin(analyzer, builtin, ast->function_call.token);
    validate_builtin_call(analyzer, ast, builtin, ast->function_call.token);
    convert_builtin_call(ast, builtin);
}

void validate_constant_builtin(Analyzer* analyzer, const Builtin* builtin, Token token)
{
    if (!analyzer->constant_scope || builtin->constant_evaluable) {
        return;
    }

    fatal_token_error(token, " during constant evaluation", "Cannot call builtin ");
}
