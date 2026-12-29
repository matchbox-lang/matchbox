#include "compiler/analyzer/function.h"
#include "common/nominal_type.h"
#include "common/slice.h"
#include "common/tuple_type.h"
#include "common/vector.h"
#include "compiler/analyzer/aggregate_reference.h"
#include "compiler/analyzer/builtin.h"
#include "compiler/analyzer/constructor.h"
#include "compiler/analyzer/control_flow.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/enum.h"
#include "compiler/analyzer/generic.h"
#include "compiler/analyzer/global_access.h"
#include "compiler/analyzer/index.h"
#include "compiler/analyzer/ownership.h"
#include "compiler/analyzer/reference.h"
#include "compiler/analyzer/slice.h"
#include "compiler/analyzer/tuple.h"
#include "compiler/analyzer/type.h"
#include "compiler/analyzer/type_declaration.h"
#include "compiler/analyzer/variable.h"
#include "compiler/ast/control_flow.h"
#include "compiler/ast/function_effects.h"
#include "compiler/ast/generic.h"
#include "compiler/ast/literal.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"
#include "runtime/string_object.h"

static _Noreturn void no_matching_overload_error(Token token, Token* uninferred)
{
    if (!uninferred) {
        semantic_token_error("No compatible overload for function ", token);
    }

    fatal_source_error(token.line, token.column, "Cannot infer type parameter %.*s for function %.*s",
        (int)uninferred->length, uninferred->chars, (int)token.length, token.chars);
}

static _Noreturn void return_outside_function_error(Token token)
{
    fatal_source_error(token.line, token.column, "Return statement is only valid inside a function");
}

static void analyze_parameter_default(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* value = ast->parameter.default_value;

    if (!value) {
        return;
    }

    if (ast->parameter.reference_type != RefNone) {
        semantic_token_error("Reference parameter cannot have a default: ", ast->parameter.token);
    }

    Scope* previous_scope = analyzer->current_scope;
    analyzer->current_scope = previous_scope->parent;
    analyze_node_as(analyzer, value, ast->parameter.type_id, RefNone);
    analyzer->current_scope = previous_scope;

    Type source = get_node_data_type(value);
    Type destination = ast->parameter.type_id;
    bool compatible = can_assign_type(source, destination, RefNone, RefNone);

    if (!compatible) {
        semantic_token_error("Default value type does not match parameter ", ast->parameter.token);
    }
}

static void resolve_variadic_parameter(Analyzer* analyzer, ASTNode* ast)
{
    if (!ast->parameter.variadic) {
        return;
    }

    Type element = ast->parameter.type_id;
    Type element_base = get_type_representation(element);
    ReferenceType reference = ast->parameter.reference_type;

    if (ast->parameter.default_value || element_base.kind == TypeVoid || reference == RefExclusive
        || (reference != RefNone && !is_slice_type(element_base.kind))) {
        semantic_token_error("Invalid variadic element type or default: ", ast->parameter.token);
    }

    ast->parameter.type_id = get_slice_type(&analyzer->array_types, element);
    ast->parameter.reference_type = RefShared;
}

static void apply_argument_literal_type(ASTNode* argument, Type type)
{
    if (argument->type == ASTArray || argument->type == ASTTuple) {
        return;
    }

    apply_literal_type(argument, type);
}

static _Noreturn void variable_parameter_binding_error(Token name, Token call)
{
    fatal_source_error(call.line, call.column, "Variable parameter %.*s requires a variable binding",
        (int)name.length, name.chars);
}

static void validate_variable_argument_origin(ASTNode* origin, Type target, Token name, Token token)
{
    if (is_binding_node(origin) && origin->binding.binding_type != BindingMutable) {
        Token binding = origin->binding.token;
        binding.line = token.line;
        binding.column = token.column;

        semantic_token_error("Cannot reassign fixed binding ", binding);
    }

    if (!is_binding_node(origin) && !is_variable_parameter(origin)) {
        semantic_token_error("Variable parameter requires a rebindable binding in call to ", token);
    }

    Type origin_type = get_node_data_type(origin);
    origin_type = get_reference_target_type(origin_type);

    if (!types_equal(origin_type, target)) {
        variable_parameter_binding_error(name, token);
    }
}

static void validate_variable_argument(ASTNode* argument, Token name, Token token)
{
    if (is_identifier(argument) && is_variable_reference(argument->identifier.symbol)) {
        return;
    }

    Vector* origins = get_reference_origins_from_expression(argument);

    if (!origins->count) {
        semantic_token_error("Variable parameter requires a reference to a rebindable binding in call to ", token);
    }

    Type target = get_node_data_type(argument);
    target = get_reference_target_type(target);

    for (size_t i = 0; i < origins->count; i++) {
        validate_variable_argument_origin(origins->data[i], target, name, token);
    }
}

static void validate_function_argument(ASTNode* argument, ASTNode* parameter, Token token)
{
    Type type = get_parameter_argument_type(parameter);

    apply_argument_literal_type(argument, type);

    bool compatible_reference = parameter_accepts_argument_reference(parameter, argument);
    bool compatible_value = parameter_accepts_argument_type(parameter, argument);

    if (parameter->parameter.variable && !compatible_reference) {
        variable_parameter_binding_error(parameter->parameter.token, token);
    }

    if (!compatible_value || !compatible_reference) {
        semantic_token_error("Invalid arguments to function ", token);
    }

    if (parameter->parameter.variable) {
        validate_variable_argument(argument, parameter->parameter.token, token);
    }
}

static void validate_function_call(ASTNode* caller, ASTNode* callee, Token token)
{
    size_t count = count_vector(&caller->function_call.args);

    if (!function_accepts_argument_count(callee, count)) {
        semantic_token_error("Invalid arguments to function ", token);
    }

    for (size_t i = 0; i < count; i++) {
        ASTNode* arg = get_vector_at(&caller->function_call.args, i);
        ASTNode* param = get_call_parameter(&callee->function_definition.params, i);

        validate_function_argument(arg, param, token);
    }
}

static void finish_call_argument(Analyzer* analyzer, ASTNode* argument, ASTNode* parameter)
{
    Type type = get_parameter_argument_type(parameter);
    ReferenceType reference = get_parameter_argument_reference(parameter);
    ReferenceType argument_reference = get_reference_type(argument);
    bool owned_array = is_owned_type(type) && reference == RefNone;

    if (owned_array && argument_reference != RefNone) {
        semantic_error("Cannot transfer array ownership through a reference", parameter->parameter.token);
    }

    if (reference == RefNone && !parameter->parameter.variadic) {
        consume_direct_binding_value(analyzer, argument);
    }
}

static void analyze_call_argument(Analyzer* analyzer, ASTNode* argument, ASTNode* parameter)
{
    if (!parameter) {
        analyze_node(analyzer, argument);

        return;
    }

    Type parameter_type = get_parameter_argument_type(parameter);
    Type parameter_type_base = get_type_representation(parameter_type);
    ReferenceType parameter_reference = get_parameter_argument_reference(parameter);
    ReferenceType reference = is_slice_type(parameter_type_base.kind) ? parameter_reference : RefNone;

    analyze_node_as(analyzer, argument, parameter_type, reference);
    forward_operand(analyzer, argument, parameter->parameter.token, parameter_type);
    finish_call_argument(analyzer, argument, parameter);
}

static size_t get_argument_reference_cost(ASTNode* argument, ASTNode* parameter)
{
    ReferenceType argument_reference = get_reference_type(argument);
    ReferenceType parameter_reference = get_parameter_argument_reference(parameter);
    bool compatible = parameter_accepts_argument_reference(parameter, argument);

    if (!compatible) {
        return SIZE_MAX;
    }

    return argument_reference != parameter_reference;
}

static size_t get_overload_value_cost(ASTNode* argument, ASTNode* parameter, size_t reference_cost)
{
    Type source = get_node_data_type(argument);
    Type type = get_parameter_argument_type(parameter);
    Type type_base = get_type_representation(type);

    if (types_equal(source, type)) {
        return reference_cost;
    }

    if (is_slice_type(type_base.kind) && can_slice_type(source, type)) {
        return 1 + reference_cost;
    }

    ReferenceType argument_reference = get_reference_type(argument);
    ReferenceType parameter_reference = get_parameter_argument_reference(parameter);
    bool literal = is_numeric_literal(argument);

    if (argument_reference != RefNone || (parameter_reference != RefNone && !literal)) {
        return SIZE_MAX;
    }

    return get_argument_conversion_cost(argument, type);
}

static size_t get_overload_argument_cost(ASTNode* argument, ASTNode* parameter)
{
    size_t reference_cost = get_argument_reference_cost(argument, parameter);

    if (reference_cost == SIZE_MAX) {
        return SIZE_MAX;
    }

    return get_overload_value_cost(argument, parameter, reference_cost);
}

static size_t get_overload_cost(ASTNode* caller, ASTNode* callee)
{
    size_t count = caller->function_call.args.count;
    Vector* params = &callee->function_definition.params;

    if (!function_accepts_argument_count(callee, count)) {
        return SIZE_MAX;
    }

    size_t cost = 0;

    for (size_t i = 0; i < count && cost != SIZE_MAX; i++) {
        ASTNode* parameter = get_call_parameter(params, i);
        const size_t argument_cost = get_overload_argument_cost(caller->function_call.args.data[i], parameter);
        cost = add_overload_argument_cost(cost, argument_cost, count);
    }

    return cost;
}

static bool in_declaring_file(Analyzer* analyzer, ASTNode* function)
{
    Scope* scope = function->function_definition.scope;

    if (is_generic_function(function)) {
        scope = function->function_definition.generics->declaration_scope;
    }

    const Scope* owner = get_file_scope(scope);
    const Scope* current = get_file_scope(analyzer->current_scope);

    return owner->function_scope == current->function_scope;
}

static int compare_overload_priority(const ASTNode* candidate, const ASTNode* best)
{
    bool variadic = has_variadic_parameter(&candidate->function_definition.params);
    bool best_variadic = has_variadic_parameter(&best->function_definition.params);

    if (variadic != best_variadic) {
        return variadic ? -1 : 1;
    }

    bool generic = is_function_specialization(candidate);
    bool best_generic = is_function_specialization(best);

    return best_generic - generic;
}

static ASTNode* consider_function_overload(Analyzer* analyzer, ASTNode* caller, ASTNode* candidate, ASTNode* best,
    size_t* best_cost, bool* ambiguous, Token** uninferred)
{
    if (candidate->function_definition.is_private && !in_declaring_file(analyzer, candidate)) {
        return best;
    }

    candidate = prepare_generic_candidate(analyzer, caller, candidate, uninferred);

    if (!candidate) {
        return best;
    }

    size_t cost = get_overload_cost(caller, candidate);

    if (cost == SIZE_MAX || cost > *best_cost) {
        discard_generic_candidate(candidate);

        return best;
    }

    int priority = cost == *best_cost ? compare_overload_priority(candidate, best) : 1;

    if (priority < 0) {
        discard_generic_candidate(candidate);

        return best;
    }

    *ambiguous = priority == 0;
    *best_cost = cost;

    discard_generic_candidate(best);

    return candidate;
}

static ASTNode* resolve_function_overload(Analyzer* analyzer, ASTNode* caller, ASTNode* symbol)
{
    ASTNode* best = NULL;
    size_t best_cost = SIZE_MAX;
    bool ambiguous = false;
    Token* uninferred = NULL;

    for (ASTNode* candidate = symbol; candidate; candidate = candidate->function_definition.next_overload) {
        best = consider_function_overload(analyzer, caller, candidate, best, &best_cost, &ambiguous, &uninferred);
    }

    if (!best && forward_arguments(analyzer, caller)) {
        return resolve_function_overload(analyzer, caller, symbol);
    }

    if (!best) {
        no_matching_overload_error(caller->function_call.token, uninferred);
    }

    if (ambiguous) {
        semantic_token_error("Ambiguous overload for function ", caller->function_call.token);
    }

    return best;
}

static void apply_overload_argument(Analyzer* analyzer, ASTNode* argument, ASTNode* parameter)
{
    Type type = get_parameter_argument_type(parameter);
    Type type_base = get_type_representation(type);
    ReferenceType reference = get_parameter_argument_reference(parameter);
    Type source = get_node_data_type(argument);

    if (is_slice_type(type_base.kind) && !types_equal(source, type)) {
        apply_declared_type(argument, type, reference);
        analyze_slice_argument(analyzer, argument);
    }

    apply_analyzed_argument_type(argument, type);
    finish_call_argument(analyzer, argument, parameter);
}

static void prepare_call_argument(Analyzer* analyzer, ASTNode* argument, ASTNode* parameter, bool overloaded)
{
    if (overloaded) {
        apply_overload_argument(analyzer, argument, parameter);

        return;
    }

    analyze_call_argument(analyzer, argument, parameter);
}

static Type get_function_return_value_type(ASTNode* body)
{
    ASTNode* result = find_node_return(body);

    if (!result) {
        return (Type){.kind = TypeVoid};
    }

    return get_node_data_type(result->return_statement.expr);
}

static void validate_function_return_value_type(ASTNode* ast, Type type)
{
    Type return_type = ast->function_definition.return_type_id;
    ReferenceType reference = ast->function_definition.return_reference_type;
    bool compatible = can_assign_type(type, return_type, RefNone, reference);

    if (!compatible) {
        semantic_token_error("Invalid return type for function ", ast->function_definition.token);
    }
}

static void merge_function_return_value_type(ASTNode* function, Type type)
{
    Type type_base = get_type_representation(type);

    Type previous = function->function_definition.return_type_id;
    Type previous_base = get_type_representation(previous);

    if (function->function_definition.has_explicit_return_type) {
        validate_function_return_value_type(function, type);

        return;
    }

    if (types_equal(previous, type)) {
        return;
    }

    if (previous_base.kind == TypeUnknown) {
        function->function_definition.return_type_id = type;

        return;
    }

    TypeKind common = get_common_numeric_type(previous_base.kind, type_base.kind);

    if (common != TypeUnknown && previous.kind != TypeNominal && type.kind != TypeNominal) {
        function->function_definition.return_type_id = (Type){.kind = common};

        return;
    }

    validate_function_return_value_type(function, type);
}

static bool merge_function_return(ASTNode* ast, void* context)
{
    ASTNode* function = context;
    Type type = get_node_data_type(ast->return_statement.expr);

    merge_function_return_value_type(function, type);

    return true;
}

static void prepare_function_return_value_type(ASTNode* ast)
{
    Type type = get_function_return_value_type(ast->function_definition.body);

    if (ast->function_definition.has_explicit_return_type) {
        validate_function_return_value_type(ast, type);

        return;
    }

    if (is_function_specialization(ast) && ast->function_definition.return_type_id.kind != TypeUnknown) {
        return;
    }

    ast->function_definition.return_type_id = type;
}

static void resolve_function_return_value_type(ASTNode* ast)
{
    prepare_function_return_value_type(ast);
    visit_node_returns(ast->function_definition.body, merge_function_return, ast);

    if (ast->function_definition.return_type_id.kind == TypeUnknown) {
        semantic_token_error("Cannot infer recursive return type for function ", ast->function_definition.token);
    }
}

static void validate_parameter_order(ASTNode* parameter, bool* has_default)
{
    if (parameter->parameter.default_value) {
        *has_default = true;

        return;
    }

    if (*has_default && !parameter->parameter.variadic) {
        semantic_token_error("Required parameter cannot follow a default parameter: ", parameter->parameter.token);
    }
}

static void analyze_parameters(Analyzer* analyzer, Vector* parameters)
{
    bool has_default = false;

    for (size_t i = 0; i < parameters->count; i++) {
        ASTNode* parameter = parameters->data[i];

        validate_parameter_order(parameter, &has_default);
        analyze_node(analyzer, parameter);
    }
}

static void validate_overload_signature(ASTNode* ast, ASTNode* previous)
{
    ASTNode* candidate = previous;

    while (candidate && !function_signatures_equal(ast, candidate)) {
        candidate = candidate->function_definition.next_overload;
    }

    if (candidate) {
        redefinition_error("Function", ast->function_definition.token);
    }
}

static void validate_function_declaration(Analyzer* analyzer, ASTNode* ast)
{
    StringView id = get_string_view(ast->function_definition.id);
    ASTNode* previous = get_local_symbol(analyzer->current_scope, id);

    if (previous && previous->type != ASTFunctionDefinition) {
        redefinition_error("Function", ast->function_definition.token);
    }
}

static void enter_function_scope(Analyzer* analyzer, ASTNode* ast)
{
    Scope* scope = create_scope(analyzer->current_scope);
    scope->function_scope = scope;

    ast->function_definition.scope = scope;
    ast->function_definition.body->compound.scope = scope;

    analyzer->current_scope = scope;
    analyzer->function = ast;
    analyzer->loop_path = NULL;
}

static void prepare_function_parameters(Analyzer* analyzer, ASTNode* ast)
{
    StringView id = get_string_view(ast->function_definition.id);
    ASTNode* symbol = ast;

    if (is_function_specialization(ast)) {
        symbol = ast->function_definition.generics->template;
    }

    set_local_symbol(analyzer->current_scope, id, symbol);
    analyze_parameters(analyzer, &ast->function_definition.params);

    if (is_function_specialization(ast)) {
        return;
    }

    register_function_overload(analyzer->current_scope->parent, ast);
}

static void analyze_function_body(Analyzer* analyzer, ASTNode* ast)
{
    FunctionPath path = {ast, analyzer->function_path, NULL};
    analyzer->function_path = &path;

    analyze_expression_nodes(analyzer, &ast->function_definition.body->compound.statements);

    analyzer->function_path = path.previous;
}

static void analyze_scoped_function(Analyzer* analyzer, ASTNode* ast)
{
    Scope* parent = analyzer->current_scope;
    ASTNode* previous_function = analyzer->function;
    LoopPath* previous_loop = analyzer->loop_path;

    enter_function_scope(analyzer, ast);
    prepare_function_parameters(analyzer, ast);
    analyze_function_body(analyzer, ast);

    analyzer->current_scope = parent;
    analyzer->function = previous_function;
    analyzer->loop_path = previous_loop;
}

static void analyze_function_specialization(Analyzer* analyzer, ASTNode* ast)
{
    if (!is_function_specialization(ast) || ast->function_definition.scope) {
        return;
    }

    Scope* previous = analyzer->current_scope;
    Scope* constant_scope = analyzer->constant_scope;
    FunctionPath* constant_functions = analyzer->constant_functions;
    Vector states;

    capture_ownership_states(analyzer, &states, previous);

    ASTNode* template = ast->function_definition.generics->template;

    if (!ast->function_definition.generics->cached) {
        push_vector_item(&template->function_definition.generics->specializations->compound.statements, ast);

        ast->function_definition.generics->cached = true;
    }

    analyzer->constant_scope = NULL;
    analyzer->constant_functions = NULL;
    analyzer->current_scope = template->function_definition.generics->declaration_scope;

    analyze_function(analyzer, ast);

    ast->function_definition.generics->analyzed = true;

    apply_ownership_states(analyzer, &states);
    free_ownership_states(&states);

    analyzer->current_scope = previous;
    analyzer->constant_scope = constant_scope;
    analyzer->constant_functions = constant_functions;
}

static bool requires_overload_resolution(ASTNode* caller, ASTNode* symbol)
{
    if (symbol->function_definition.next_overload || is_generic_function(symbol)) {
        return true;
    }

    return caller->function_call.type_args.count != 0;
}

static ASTNode* analyze_call_arguments(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* symbol = find_symbol(analyzer, ast->function_call.token);

    if (!symbol || symbol->type != ASTFunctionDefinition) {
        analyze_expression_nodes(analyzer, &ast->function_call.args);

        return symbol;
    }

    bool overloaded = requires_overload_resolution(ast, symbol);

    if (overloaded) {
        analyze_expression_nodes(analyzer, &ast->function_call.args);
        symbol = resolve_function_overload(analyzer, ast, symbol);
        analyze_function_specialization(analyzer, symbol);
    }

    for (size_t i = 0; i < ast->function_call.args.count; i++) {
        ASTNode* parameter = get_call_parameter(&symbol->function_definition.params, i);
        ASTNode* argument = ast->function_call.args.data[i];

        prepare_call_argument(analyzer, argument, parameter, overloaded);
    }

    return symbol;
}

static void resolve_call_type_arguments(Analyzer* analyzer, ASTNode* ast)
{
    Vector* types = &ast->function_call.type_args;

    for (size_t i = 0; i < types->count; i++) {
        resolve_type(analyzer, types->data[i]);
    }
}

static Type resolve_constructor_type(Analyzer* analyzer, ASTNode* ast, bool* arguments_analyzed)
{
    Type destination = {.kind = get_token_data_type(ast->function_call.token.type)};
    bool numeric = is_integer_type(destination.kind) || is_float_type(destination.kind);

    if (numeric || destination.kind == TypeChar) {
        return destination;
    }

    return resolve_named_constructor_type(analyzer, ast, arguments_analyzed);
}

static void analyze_aggregate_constructor_argument(Analyzer* analyzer, ASTNode* argument, Type destination,
    Type base, bool single_field)
{
    if (single_field) {
        TupleElement element = base.tuple->elements[0];

        analyze_node_as(analyzer, argument, element.type, element.reference);

        return;
    }

    Type expected = base.kind == TypeArray ? destination : (Type){0};

    analyze_node_as(analyzer, argument, expected, RefNone);
}

static void complete_aggregate_constructor_call(Analyzer* analyzer, ASTNode* ast, ASTNode* argument, Type source,
    Type destination)
{
    size_t leaves = count_type_leaves(source);
    Type base = get_type_representation(destination);

    if (base.kind == TypeTuple) {
        consume_direct_binding_value(analyzer, argument);
    } else {
        consume_owned_value(analyzer, argument);
    }

    copy_aggregate_references(analyzer, ast, argument, 0, 0, leaves);
    analyze_type_constructor(analyzer, ast, destination);
}

static bool analyze_aggregate_constructor_call(Analyzer* analyzer, ASTNode* ast, Type destination,
    bool arguments_analyzed)
{
    Type destination_base = get_type_representation(destination);

    bool single_field = destination_base.kind == TypeTuple && destination_base.tuple->count == 1;

    if (!is_aggregate_type(destination_base.kind) || ast->function_call.args.count != 1) {
        return false;
    }

    ASTNode* argument = ast->function_call.args.data[0];

    if (!arguments_analyzed) {
        analyze_aggregate_constructor_argument(analyzer, argument, destination, destination_base, single_field);
    }

    Type source = get_node_data_type(argument);
    Type source_base = get_type_representation(source);
    bool nominal_conversion = source.kind == TypeNominal || destination.kind == TypeNominal;
    bool same_kind = source_base.kind == destination_base.kind;

    bool conversion = nominal_conversion && same_kind;
    bool same_base = types_equal(source_base, destination_base);

    if (single_field && !same_base) {
        convert_tuple_initializer(ast, destination);
        analyze_tuple_arguments(analyzer, ast, false);

        return true;
    }

    if (!conversion) {
        return false;
    }

    complete_aggregate_constructor_call(analyzer, ast, argument, source, destination);

    return true;
}

static void prepare_nominal_slice_constructor_argument(Analyzer* analyzer, ASTNode* ast, Type destination)
{
    Type type = get_type_representation(destination);
    bool nominal_slice = destination.kind == TypeNominal && is_slice_type(type.kind);

    if (!nominal_slice || ast->function_call.args.count != 1) {
        return;
    }

    ASTNode* argument = ast->function_call.args.data[0];
    Type source = get_node_representation(argument);

    if (!is_array_type(source.kind)) {
        return;
    }

    apply_declared_type(argument, destination, destination.nominal->reference);
    analyze_slice_argument(analyzer, argument);
}

static void analyze_value_constructor(Analyzer* analyzer, ASTNode* ast, Type destination, bool arguments_analyzed)
{
    if (!arguments_analyzed) {
        infer_constructor_literal(ast, destination);
        analyze_expression_nodes(analyzer, &ast->function_call.args);
    }

    if (destination.kind == TypeString) {
        analyze_string_constructor(analyzer, ast);
        return;
    }

    prepare_nominal_slice_constructor_argument(analyzer, ast, destination);
    analyze_type_constructor(analyzer, ast, destination);
}

static void analyze_tuple_constructor(Analyzer* analyzer, ASTNode* ast, Type destination, bool arguments_analyzed)
{
    bool arguments_moved = ast->function_call.args.count > 1;

    convert_tuple_initializer(ast, destination);

    if (arguments_analyzed) {
        analyze_tuple_arguments(analyzer, ast, arguments_moved);
        return;
    }

    analyze_tuple(analyzer, ast);
}

static bool try_analyze_constructor_call(Analyzer* analyzer, ASTNode* ast)
{
    bool arguments_analyzed = false;
    Type destination = resolve_constructor_type(analyzer, ast, &arguments_analyzed);
    Type destination_base = get_type_representation(destination);

    if (destination_base.kind == TypeUnknown) {
        return false;
    }

    if (destination_base.kind == TypeEnum) {
        semantic_error("Use a variant to construct an enum", ast->function_call.token);
    }

    if (analyze_aggregate_constructor_call(analyzer, ast, destination, arguments_analyzed)) {
        return true;
    }

    if (destination_base.kind == TypeTuple) {
        analyze_tuple_constructor(analyzer, ast, destination, arguments_analyzed);
        return true;
    }

    analyze_value_constructor(analyzer, ast, destination, arguments_analyzed);

    return true;
}

static void analyze_parenthesized_initializer(Analyzer* analyzer, ASTNode* ast)
{
    resolve_type(analyzer, &ast->function_call.constructor_type);

    Type destination = ast->function_call.constructor_type;
    Type base = get_type_representation(destination);

    if (base.kind == TypeTuple) {
        convert_tuple_initializer(ast, destination);
        analyze_tuple(analyzer, ast);
        return;
    }

    if (is_array_type(base.kind)) {
        semantic_error("Parenthesized initializer requires a scalar or tuple type", ast->function_call.token);
    }

    analyze_value_constructor(analyzer, ast, destination, false);
}

static void analyze_resolved_function_call(Analyzer* analyzer, ASTNode* ast, ASTNode* symbol)
{
    if (!is_function_definition(symbol)) {
        symbol_error(" is undefined", ast->function_call.token);
    }

    ast->function_call.scope = analyzer->current_scope;
    ast->function_call.symbol = symbol;

    validate_function_call(ast, symbol, ast->function_call.token);
    validate_call_argument_access(analyzer, ast, symbol, ast->function_call.token);
    validate_argument_accesses(analyzer, ast, symbol);
    track_global_argument_accesses(analyzer, ast);
    validate_function_global_access(analyzer, ast, true);
    set_call_reference_origins(analyzer, ast, symbol);
}

static bool can_return_reference_origin(ASTNode* origin)
{
    if (!origin) {
        return false;
    }

    if (is_top_level_scope(get_scope(origin))) {
        return true;
    }

    return is_parameter(origin) && !origin->parameter.variadic && get_reference_type(origin) != RefNone;
}

static ReferenceType get_expected_return_reference_type(Analyzer* analyzer)
{
    if (!analyzer->function) {
        return RefNone;
    }

    return analyzer->function->function_definition.return_reference_type;
}

static void validate_return_scope(Analyzer* analyzer, ASTNode* ast)
{
    if (analyzer->current_scope->level < 2) {
        return_outside_function_error(ast->return_statement.token);
    }
}

static ReferenceType validate_return_reference_type(Analyzer* analyzer, ASTNode* ast)
{
    ReferenceType expected = get_expected_return_reference_type(analyzer);

    if (get_reference_type(ast->return_statement.expr) != expected) {
        semantic_token_error("Invalid reference return from function ", ast->return_statement.token);
    }

    return expected;
}

static void track_return_origin(Analyzer* analyzer, ASTNode* ast, ASTNode* origin)
{
    if (origin) {
        origin = get_reference_origin_or_self(origin);
    }

    if (!can_return_reference_origin(origin)) {
        semantic_token_error("Reference to local binding cannot escape function ", ast->return_statement.token);
    }

    ASTNode* function = analyzer->function;
    ASTNode* previous = function->function_definition.return_reference_origin;

    if (previous && previous != origin) {
        semantic_token_error("Reference returns must share one lifetime in function ", ast->return_statement.token);
    }

    function->function_definition.return_reference_origin = origin;
}

static void track_return_reference_origin(Analyzer* analyzer, ASTNode* ast)
{
    Vector* origins = get_reference_origins_from_expression(ast->return_statement.expr);
    size_t count = count_vector(origins);

    Type type = get_node_representation(ast->return_statement.expr);

    if (!count && type.kind == TypeStringSlice && get_reference_type(ast->return_statement.expr) == RefShared) {
        return;
    }

    if (!count) {
        ASTNode* origin = get_reference_origin_from_expression(ast->return_statement.expr);
        track_return_origin(analyzer, ast, origin);

        return;
    }

    for (size_t i = 0; i < count; i++) {
        track_return_origin(analyzer, ast, get_vector_at(origins, i));
    }
}

static void resolve_specialized_return_type(ASTNode* function, ASTNode* expression)
{
    if (!is_function_specialization(function)) {
        return;
    }

    Type type = get_node_data_type(expression);

    merge_function_return_value_type(function, type);
}

static void consume_returned_aggregate_reference(Analyzer* analyzer, ASTNode* expression)
{
    if (expression->type == ASTIndex && get_reference_type(expression) == RefExclusive) {
        consume_aggregate_element(analyzer, expression);
    }
}

void analyze_function(Analyzer* analyzer, ASTNode* ast)
{
    resolve_function_signature(analyzer, ast);

    if (is_generic_function(ast)) {
        register_generic_function(analyzer, ast);

        return;
    }

    Vector ownership_states;

    validate_function_declaration(analyzer, ast);
    capture_ownership_states(analyzer, &ownership_states, analyzer->current_scope);
    analyze_scoped_function(analyzer, ast);
    resolve_function_return_value_type(ast);
    record_function_binding_moves(analyzer, ast, &ownership_states);
}

void analyze_function_call(Analyzer* analyzer, ASTNode* ast)
{
    if (ast->function_call.token.type == TokenLparen) {
        analyze_parenthesized_initializer(analyzer, ast);
        return;
    }

    resolve_call_type_arguments(analyzer, ast);

    if (resolve_variant_call(analyzer, ast)) {
        return;
    }

    bool constructor = try_analyze_constructor_call(analyzer, ast);

    if (constructor) {
        return;
    }

    ASTNode* symbol = analyze_call_arguments(analyzer, ast);

    if (!symbol) {
        resolve_builtin_call(analyzer, ast);

        return;
    }

    analyze_resolved_function_call(analyzer, ast, symbol);
}

void analyze_parameter(Analyzer* analyzer, ASTNode* ast)
{
    StringView id = get_string_view(ast->parameter.id);

    if (get_local_symbol(analyzer->current_scope, id)) {
        redefinition_error("Parameter", ast->parameter.token);
    }

    ast->parameter.scope = analyzer->current_scope;

    analyze_parameter_default(analyzer, ast);

    if (get_reference_type(ast) != RefNone) {
        Vector* origins = get_reference_origins(ast);
        add_reference_origin(origins, ast);
    }

    Type type = get_node_data_type(ast);

    initialize_aggregate_parameter(analyzer, ast, type, 0);
    set_local_symbol(analyzer->current_scope, id, ast);
}

void analyze_return(Analyzer* analyzer, ASTNode* ast)
{
    validate_return_scope(analyzer, ast);

    ASTNode* function = analyzer->function;
    Type expected = {0};

    if (function->function_definition.has_explicit_return_type) {
        expected = function->function_definition.return_type_id;
    }

    ReferenceType reference = function->function_definition.return_reference_type;

    analyze_node_as(analyzer, ast->return_statement.expr, expected, reference);

    if (expected.kind != TypeUnknown) {
        forward_operand(analyzer, ast->return_statement.expr, ast->return_statement.token, expected);
    }

    consume_returned_aggregate_reference(analyzer, ast->return_statement.expr);
    resolve_specialized_return_type(function, ast->return_statement.expr);
    record_function_string_return(function, ast->return_statement.expr);
    consume_direct_binding_value(analyzer, ast->return_statement.expr);
    record_return_initializations(analyzer);

    track_aggregate_return(analyzer, ast);

    if (validate_return_reference_type(analyzer, ast) == RefNone) {
        return;
    }

    Token token = ast->return_statement.token;
    Vector* origins = get_reference_origins_from_expression(ast->return_statement.expr);

    for (size_t i = 0; i < origins->count; i++) {
        validate_reference_escape(origins->data[i], token);
    }

    const Vector* references = get_aggregate_references(analyzer, ast->return_statement.expr);

    if (references->count) {
        return;
    }

    track_return_reference_origin(analyzer, ast);
}

void analyze_test_block(Analyzer* analyzer, ASTNode* ast)
{
    if (!is_top_level_scope(analyzer->current_scope)) {
        semantic_error("Test blocks are only allowed at file scope", ast->test_block.token);
    }

    analyze_function(analyzer, ast->test_block.function);
}

void register_function_overload(Scope* scope, ASTNode* ast)
{
    StringView id = get_string_view(ast->function_definition.id);
    ASTNode* previous = get_local_symbol(scope, id);

    if (previous && previous->type != ASTFunctionDefinition) {
        redefinition_error("Function", ast->function_definition.token);
    }

    validate_overload_signature(ast, previous);
    ast->function_definition.next_overload = previous;

    replace_local_symbol(scope, id, ast);
}

static void resolve_parameter_type(Analyzer* analyzer, ASTNode* parameter)
{
    resolve_named_type(analyzer, &parameter->parameter.type_id, &parameter->parameter.reference_type);
    resolve_type(analyzer, &parameter->parameter.type_id);

    if (parameter->parameter.variable && parameter->parameter.reference_type != RefExclusive) {
        semantic_token_error("Variable parameter requires an exclusive reference: ", parameter->parameter.token);
    }

    Type base = get_node_representation(parameter);

    if (parameter->parameter.variable && is_slice_type(base.kind)) {
        semantic_token_error("Variable parameter cannot rebind a slice: ", parameter->parameter.token);
    }

    resolve_variadic_parameter(analyzer, parameter);

    Type type = get_node_data_type(parameter);

    if (type.kind == TypeVoid) {
        semantic_token_error("Invalid parameter type for ", parameter->parameter.token);
    }
}

void resolve_function_signature(Analyzer* analyzer, ASTNode* ast)
{
    if (ast->function_definition.signature_resolved) {
        return;
    }

    resolve_named_type(analyzer, &ast->function_definition.return_type_id,
        &ast->function_definition.return_reference_type);
    resolve_type(analyzer, &ast->function_definition.return_type_id);

    Vector* params = &ast->function_definition.params;

    for (size_t i = 0; i < params->count; i++) {
        ASTNode* parameter = params->data[i];

        resolve_parameter_type(analyzer, parameter);
    }

    ast->function_definition.signature_resolved = true;
}
