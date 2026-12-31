#include "compiler/analyzer/reference.h"
#include "common/slice.h"
#include "common/vector.h"
#include "compiler/analyzer/aggregate.h"
#include "compiler/analyzer/aggregate_reference.h"
#include "compiler/analyzer/global_access.h"
#include "compiler/analyzer/index.h"
#include "compiler/analyzer/ownership.h"
#include "compiler/analyzer/variable.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"
#include "runtime/string_object.h"

static void validate_reference_lifetime(Analyzer* analyzer, ASTNode* destination, ASTNode* origin)
{
    Type type = get_node_representation(destination);
    Scope* scope = get_scope(destination);

    if (!is_binding_node(destination) || !scope || !origin) {
        return;
    }

    if (analyzer->function && is_top_level_scope(scope)) {
        validate_reference_escape(origin, destination->binding.token);
    }

    origin = get_reference_origin_or_self(origin);
    Scope* storage = get_scope(origin);

    if (!storage || storage->level <= scope->level) {
        return;
    }

    if (is_slice_type(type.kind)) {
        semantic_error("Slice cannot outlive its underlying storage", destination->binding.token);
    }

    semantic_error("Reference cannot outlive its underlying storage", destination->binding.token);
}

static ASTNode* find_reference_symbol(Analyzer* analyzer, ASTNode* variable)
{
    ASTNode* symbol = find_symbol(analyzer, variable->identifier.token);

    if (!symbol || !is_variable_type(symbol)) {
        symbol_error(" is undefined", variable->identifier.token);
    }

    if (!is_initialized(symbol)) {
        symbol_error(" is uninitialized", variable->identifier.token);
    }

    Vector* moves = get_missing_leaves(symbol);

    if (is_moved(symbol) || moves->count) {
        symbol_error(" is moved", variable->identifier.token);
    }

    return symbol;
}

static void validate_reference_access(ASTNode* ast, ASTNode* symbol, Token token)
{
    ReferenceType requested = get_reference_type(ast);
    ReferenceType existing = get_reference_type(symbol);

    validate_constant_mutation(symbol, requested, token);

    if (existing != RefNone) {
        semantic_error("Cannot create a reference to another reference", ast->prefix.operator);
    }

    validate_reference_binding_access(symbol, requested, token);
}

static ASTNode* analyze_reference_target(Analyzer* analyzer, ASTNode* expression, Token token)
{
    if (is_identifier(expression)) {
        ASTNode* symbol = find_reference_symbol(analyzer, expression);
        expression->identifier.scope = analyzer->current_scope;
        expression->identifier.symbol = symbol;

        track_variable_read(symbol);

        return symbol;
    }

    if (expression->type != ASTIndex) {
        semantic_error("References require a binding", token);
    }

    analyze_node(analyzer, expression);

    ASTNode* target = expression;

    while (target->type == ASTIndex && get_reference_type(target) == RefNone) {
        target = target->index.target;
    }

    if (target->type == ASTIndex) {
        semantic_error("Cannot create a reference to another reference", token);
    }

    if (!is_identifier(target)) {
        semantic_error("References require a binding", token);
    }

    Type type = get_node_representation(expression);

    if (is_contiguous_type(type.kind)) {
        semantic_error("Reference to an indexed array or slice requires a slice expression", token);
    }

    return target->identifier.symbol;
}

static void resolve_string_reference_type(Analyzer* analyzer, ASTNode* ast)
{
    Type type = get_node_data_type(ast);
    Type type_base = get_type_representation(type);

    if (type_base.kind != TypeString) {
        return;
    }

    type = get_string_slice_type(&analyzer->array_types);
    type_base = get_type_representation(type);

    convert_string_reference_to_slice(ast, type);
}

static bool reference_argument_requires_binding(ReferenceType type)
{
    return type == RefExclusive;
}

static ReferenceType get_argument_reference_type(ASTNode* argument, ASTNode* parameter)
{
    ReferenceType type = get_reference_type(argument);

    if (type != RefNone) {
        return type;
    }

    ReferenceType parameter_type = get_parameter_argument_reference(parameter);
    Type value_type = get_node_data_type(argument);

    if (parameter_type == RefNone && has_exclusive_member(value_type)) {
        return RefExclusive;
    }

    return parameter_type;
}

static bool aggregate_reference_conflicts(const AggregateReference* access, ASTNode* origin, ReferenceType reference)
{
    bool exclusive = reference == RefExclusive || access->reference == RefExclusive;

    return access->origin == origin && exclusive;
}

static bool aggregate_argument_conflicts(Analyzer* analyzer, ASTNode* origin, ReferenceType reference,
    ASTNode* argument)
{
    const Vector* references = get_aggregate_references(analyzer, argument);
    size_t index = 0;

    while (index < references->count && !aggregate_reference_conflicts(references->data[index], origin, reference)) {
        index++;
    }

    return index < references->count;
}

static bool reference_access_conflicts(Analyzer* analyzer, ASTNode* left_origin, ReferenceType left_type,
    ASTNode* right, ASTNode* right_parameter)
{
    if (aggregate_argument_conflicts(analyzer, left_origin, left_type, right)) {
        return true;
    }

    ReferenceType right_type = get_argument_reference_type(right, right_parameter);

    if (left_type != RefExclusive && right_type != RefExclusive) {
        return false;
    }

    Vector* right_origins = get_reference_origins_from_expression(right);
    if (contains_vector_item(right_origins, left_origin)) {
        return true;
    }

    ASTNode* right_origin = get_argument_reference_origin(right);

    return left_origin == right_origin;
}

static void validate_argument_origin_access(Analyzer* analyzer, Vector* arguments, Vector* parameters,
    size_t position, ASTNode* left_origin, ReferenceType left_type, Token token)
{
    size_t count = count_vector(arguments);

    for (size_t i = position + 1; i < count; i++) {
        ASTNode* right = get_vector_at(arguments, i);
        ASTNode* right_parameter = get_call_parameter(parameters, i);

        if (!reference_access_conflicts(analyzer, left_origin, left_type, right, right_parameter)) {
            continue;
        }

        semantic_token_error("Conflicting reference access in call ", token);
    }
}

static void validate_aggregate_argument_access(Analyzer* analyzer, Vector* arguments, Vector* parameters,
    size_t position, Token token)
{
    ASTNode* argument = get_vector_at(arguments, position);
    const Vector* references = get_aggregate_references(analyzer, argument);

    for (size_t i = 0; i < references->count; i++) {
        AggregateReference* access = references->data[i];

        validate_argument_origin_access(analyzer, arguments, parameters, position, access->origin,
            access->reference, token);
    }
}

static void validate_argument_access(Analyzer* analyzer, Vector* arguments, Vector* parameters,
    size_t position, Token token)
{
    ASTNode* left = get_vector_at(arguments, position);
    ASTNode* left_parameter = get_call_parameter(parameters, position);
    ReferenceType left_type = get_argument_reference_type(left, left_parameter);

    validate_aggregate_argument_access(analyzer, arguments, parameters, position, token);

    if (left_type == RefNone) {
        return;
    }

    Vector* origins = get_reference_origins_from_expression(left);
    size_t count = count_vector(origins);

    for (size_t i = 0; i < count; i++) {
        ASTNode* origin = get_vector_at(origins, i);
        validate_argument_origin_access(analyzer, arguments, parameters, position, origin, left_type, token);
    }

    if (count) {
        return;
    }

    ASTNode* origin = get_argument_reference_origin(left);
    if (origin) {
        validate_argument_origin_access(analyzer, arguments, parameters, position, origin, left_type, token);
    }
}

static void consume_returned_argument(Analyzer* analyzer, ASTNode* caller, ASTNode* argument)
{
    if (get_reference_type(caller) == RefExclusive) {
        consume_exclusive_reference(analyzer, argument);
    }
}

static void consume_reference_variable(Analyzer* analyzer, ASTNode* expression)
{
    ASTNode* symbol = expression->identifier.symbol;
    bool active = is_binding_node(symbol) && symbol->binding.reference_access_active;

    if (active) {
        release_reference_access(analyzer, symbol);
    }

    set_moved_state(symbol, true);
}

void adjust_reference_access_count(ASTNode* origin, ReferenceType reference, int change)
{
    size_t* count = get_exclusive_access_count(origin);

    if (reference == RefShared) {
        count = get_shared_access_count(origin);
    }

    *count += change;
}

void adjust_reference_origin_counts(const Vector* origins, ReferenceType reference, int change)
{
    size_t count = count_vector(origins);

    for (size_t i = 0; i < count; i++) {
        ASTNode* origin = get_vector_at(origins, i);
        adjust_reference_access_count(origin, reference, change);
    }
}

static void apply_nominal_reference_type(ASTNode* ast, Type expected, Token token)
{
    if (expected.kind != TypeNominal) {
        return;
    }

    Type actual = get_node_data_type(ast);

    Type target = get_reference_target_type(expected);

    if (!types_equal(actual, target)) {
        semantic_token_error("Nominal reference target does not match ", token);
    }

    ast->prefix.type_id = expected;
}

void analyze_reference(Analyzer* analyzer, ASTNode* ast)
{
    Type expected = ast->prefix.type_id;
    ast->prefix.type_id = (Type){.kind = TypeUnknown};

    ASTNode* expression = ast->prefix.expr;
    Token token = is_identifier(expression) ? expression->identifier.token : ast->prefix.operator;
    ASTNode* symbol = analyze_reference_target(analyzer, expression, token);
    ReferenceType requested = get_reference_type(ast);

    if (requested == RefExclusive) {
        validate_writable_projection(expression);
    }

    validate_constant_binding(analyzer, symbol, token);
    validate_constant_reference(analyzer, symbol, token);
    validate_reference_access(ast, symbol, token);
    mark_address_taken(symbol);

    Type type = get_node_representation(expression);

    if (requested == RefExclusive && is_inline_aggregate(type.kind)) {
        record_escaping_allocation(analyzer, expression);
    }

    Vector* origins = get_reference_origins(ast);

    add_reference_origin(origins, symbol);
    resolve_string_reference_type(analyzer, ast);

    apply_nominal_reference_type(ast, expected, token);
}

void consume_exclusive_reference(Analyzer* analyzer, ASTNode* expression)
{
    if (get_reference_type(expression) != RefExclusive) {
        return;
    }

    if (expression->type == ASTSlice) {
        consume_exclusive_reference(analyzer, expression->slice.expr);

        return;
    }

    if (is_identifier(expression)) {
        consume_reference_variable(analyzer, expression);

        return;
    }

    if (expression->type == ASTIndex) {
        consume_aggregate_element(analyzer, expression);
    }
}

void establish_reference_access(Analyzer* analyzer, ASTNode* binding, ASTNode* expression)
{
    const Vector* carried = get_aggregate_references(analyzer, binding);

    if (carried->count && get_reference_type(binding) == RefNone) {
        validate_aggregate_references(analyzer, expression, binding->binding.token);
        activate_merged_aggregate_access(analyzer, binding);

        return;
    }

    if (get_reference_type(binding) == RefExclusive) {
        consume_exclusive_reference(analyzer, expression);
    }

    Vector* origins = get_reference_origins(binding);
    adjust_reference_origin_counts(origins, binding->binding.reference_type, 1);

    binding->binding.reference_access_active = true;
}

bool has_value_references(Analyzer* analyzer, ASTNode* ast)
{
    ReferenceType reference = get_reference_type(ast);
    const Vector* references = get_aggregate_references(analyzer, ast);

    return reference != RefNone || references->count;
}

void release_inactive_reference_access(Analyzer* analyzer, Vector* references)
{
    size_t count = count_vector(references);

    for (size_t i = 0; i < count; i++) {
        ASTNode* ast = get_vector_at(references, i);

        if (ast->binding.reference_access_active) {
            release_reference_access(analyzer, ast);
        }
    }
}

void release_reference_access(Analyzer* analyzer, ASTNode* reference)
{
    const Vector* carried = get_aggregate_references(analyzer, reference);

    if (carried->count && get_reference_type(reference) == RefNone) {
        release_aggregate_access(analyzer, reference);

        return;
    }

    Vector* origins = get_reference_origins(reference);
    adjust_reference_origin_counts(origins, reference->binding.reference_type, -1);

    reference->binding.reference_access_active = false;
}

void set_call_reference_origins(Analyzer* analyzer, ASTNode* caller, ASTNode* callee)
{
    set_aggregate_call_references(analyzer, caller, callee);

    ASTNode* returned = callee->function_definition.return_reference_origin;

    if (!returned || !is_parameter(returned)) {
        Vector* origins = get_reference_origins(caller);
        add_reference_origin(origins, returned);

        return;
    }

    size_t count = count_vector(&callee->function_definition.params);

    for (size_t i = 0; i < count; i++) {
        if (get_call_parameter(&callee->function_definition.params, i) != returned) {
            continue;
        }

        ASTNode* argument = get_vector_at(&caller->function_call.args, i);
        set_reference_origins_from_expression(analyzer, caller, argument);
        consume_returned_argument(analyzer, caller, argument);

        return;
    }
}

void set_reference_origins_from_expression(Analyzer* analyzer, ASTNode* destination, ASTNode* expression)
{
    Vector* destination_origins = get_reference_origins(destination);
    Vector* origins = get_reference_origins_from_expression(expression);

    copy_reference_origins(destination_origins, origins);
    set_aggregate_binding_references(analyzer, destination, expression);

    for (size_t i = 0; i < origins->count; i++) {
        validate_reference_lifetime(analyzer, destination, origins->data[i]);
    }
}

void update_reference_binding(Analyzer* analyzer, ASTNode* ast, ASTNode* symbol, bool initializes_binding)
{
    Type type = get_node_data_type(symbol);
    Type type_base = get_type_representation(type);
    bool tracks_access = get_reference_type(symbol) != RefNone || is_aggregate_type(type_base.kind);

    if (ast->assignment.operator.type != TokenEqual || !tracks_access) {
        return;
    }

    set_reference_origins_from_expression(analyzer, symbol, ast->assignment.expr);
    establish_reference_access(analyzer, symbol, ast->assignment.expr);

    ast->assignment.initializes_binding = initializes_binding;
}

void validate_argument_accesses(Analyzer* analyzer, ASTNode* caller, ASTNode* callee)
{
    Vector* arguments = &caller->function_call.args;
    Vector* parameters = &callee->function_definition.params;
    size_t count = count_vector(arguments);

    for (size_t i = 0; i < count; i++) {
        validate_argument_access(analyzer, arguments, parameters, i, caller->function_call.token);
    }
}

void validate_call_argument_access(Analyzer* analyzer, ASTNode* caller, ASTNode* callee, Token token)
{
    size_t count = count_vector(&caller->function_call.args);

    for (size_t i = 0; i < count; i++) {
        ASTNode* param = get_call_parameter(&callee->function_definition.params, i);
        ReferenceType type = get_parameter_argument_reference(param);

        if (type == RefNone) {
            continue;
        }

        ASTNode* arg = get_vector_at(&caller->function_call.args, i);

        if (get_reference_type(arg) != RefNone) {
            continue;
        }

        ASTNode* origin = get_argument_reference_origin(arg);

        if (!origin && reference_argument_requires_binding(type)) {
            semantic_token_error("Reference access requires a binding for ", token);
        }

        validate_global_binding_access(analyzer, origin, type, token);
        validate_constant_reference(analyzer, origin, token);
        mark_address_taken(origin);
    }
}

void validate_reference_binding_access(ASTNode* symbol, ReferenceType requested, Token token)
{
    Token binding;

    if (is_parameter(symbol)) {
        binding = symbol->parameter.token;
    } else {
        binding = symbol->binding.token;
    }

    binding.line = token.line;
    binding.column = token.column;

    if (requested == RefShared && has_exclusive_access(symbol)) {
        binding_access_error("Cannot share binding ", binding, " while exclusive access is active");
    }

    if (requested == RefExclusive && (has_exclusive_access(symbol) || *get_shared_access_count(symbol))) {
        binding_access_error("Cannot take exclusive access to binding ", binding, " while another access is active");
    }
}

void validate_reference_escape(ASTNode* origin, Token token)
{
    if (!is_reassignable_global_reference(origin)) {
        return;
    }

    Token binding = origin->binding.token;
    binding.line = token.line;
    binding.column = token.column;

    binding_access_error("Reference from reassignable global ", binding, " cannot escape a function");
}
