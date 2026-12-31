#include "compiler/analyzer/global_access.h"
#include "common/vector.h"
#include "compiler/analyzer/aggregate_reference.h"
#include "compiler/analyzer/builtin.h"
#include "compiler/analyzer/function.h"
#include "compiler/analyzer/ownership.h"
#include "compiler/analyzer/reference.h"
#include "compiler/analyzer/variable.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/function_effects.h"
#include "compiler/ast/match.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"

static void validate_node_global_access(Analyzer* analyzer, ASTNode* ast);

static bool is_function_in_path(FunctionPath* path, ASTNode* function)
{
    while (path && path->function != function) {
        path = path->previous;
    }

    return path != NULL;
}

static bool is_call_in_path(FunctionPath* path, ASTNode* function, ASTNode* call)
{
    for (; path; path = path->previous) {
        if (path->function == function && (!path->call || path->call == call)) {
            return true;
        }
    }

    return false;
}

static void add_global_argument_origin(ASTNode* call, ASTNode* origin, ReferenceType type)
{
    Scope* scope = get_scope(origin);

    if (!is_binding_node(origin) || !scope || !is_top_level_scope(scope)) {
        return;
    }

    Vector* origins = &call->function_call.shared_argument_origins;

    if (type == RefExclusive) {
        origins = &call->function_call.exclusive_argument_origins;
    }

    add_reference_origin(origins, origin);
}

static void track_global_argument_access(Analyzer* analyzer, ASTNode* call, ASTNode* argument, ReferenceType type)
{
    const Vector* fields = get_aggregate_references(analyzer, argument);

    for (size_t i = 0; i < fields->count; i++) {
        AggregateReference* field = fields->data[i];

        add_global_argument_origin(call, field->origin, field->reference);
    }

    if (type == RefNone) {
        return;
    }

    Vector* origins = get_reference_origins_from_expression(argument);

    for (size_t i = 0; i < origins->count; i++) {
        add_global_argument_origin(call, origins->data[i], type);
    }

    if (!origins->count) {
        ASTNode* origin = get_argument_reference_origin(argument);

        add_global_argument_origin(call, origin, type);
    }
}

static bool call_conflicts_with_global_access(ASTNode* call, ASTNode* origin, ReferenceType type)
{
    if (!call || type == RefNone) {
        return false;
    }

    if (contains_vector_item(&call->function_call.exclusive_argument_origins, origin)) {
        return true;
    }

    return type == RefExclusive && contains_vector_item(&call->function_call.shared_argument_origins, origin);
}

static void validate_call_global_access(Analyzer* analyzer, ASTNode* origin, ReferenceType type, Token token)
{
    for (FunctionPath* path = analyzer->function_path; path; path = path->previous) {
        if (!call_conflicts_with_global_access(path->call, origin, type)) {
            continue;
        }

        Token binding = origin->binding.token;
        binding.line = token.line;
        binding.column = token.column;

        if (type == RefShared) {
            binding_access_error("Cannot read ", binding, " while it is exclusively referenced");
        }

        binding_access_error("Cannot use ", binding, " directly while it is referenced");
    }
}

static void validate_call_global_origins(Analyzer* analyzer, ASTNode* ast, ReferenceType type, Token token)
{
    Vector* origins = get_reference_origins_from_expression(ast);

    for (size_t i = 0; i < origins->count; i++) {
        validate_call_global_access(analyzer, origins->data[i], type, token);
    }
}

static void validate_global_access_in_nodes(Analyzer* analyzer, Vector* nodes)
{
    size_t count = count_vector(nodes);
    Vector* previous_nodes = analyzer->current_nodes;
    size_t previous_next = analyzer->next_node;

    for (size_t i = 0; i < count; i++) {
        ASTNode* node = get_vector_at(nodes, i);

        analyzer->current_nodes = nodes;
        analyzer->next_node = i + 1;
        validate_node_global_access(analyzer, node);
    }

    analyzer->current_nodes = previous_nodes;
    analyzer->next_node = previous_next;
}

static void validate_function_binding_moves(Analyzer* analyzer, ASTNode* function)
{
    FunctionEffects* effects = function->function_definition.effects;
    if (!effects) {
        return;
    }

    Vector* moves = &effects->moves;

    for (size_t i = 0; i < moves->count; i++) {
        validate_global_binding_access(analyzer, moves->data[i], RefExclusive, function->function_definition.token);
    }

    Vector* changes = &effects->aggregate_moves;

    for (size_t i = 0; i < changes->count; i++) {
        AggregateMoveEffect* change = changes->data[i];

        validate_call_global_access(analyzer, change->symbol, RefExclusive, function->function_definition.token);
    }
}

static void validate_function_binding_initialization(ASTNode* function, ASTNode* symbol, bool recursive)
{
    bool initialized = symbol->binding.binding_state != BindingUninitialized;

    if (symbol->binding.binding_type != BindingMutable && (recursive || initialized)) {
        semantic_error("Function may reinitialize a fixed binding", function->function_definition.token);
    }
}

static void validate_function_binding_initializations(ASTNode* function, bool recursive)
{
    FunctionEffects* effects = function->function_definition.effects;
    if (!effects) {
        return;
    }

    Vector* bindings = &effects->possible_initializations;

    for (size_t i = 0; i < bindings->count; i++) {
        validate_function_binding_initialization(function, bindings->data[i], recursive);
    }
}

static void validate_branch_global_access(Analyzer* analyzer, ASTNode* branch)
{
    if (!branch) {
        return;
    }

    if (branch->type == ASTConditional) {
        validate_node_global_access(analyzer, branch);

        return;
    }

    validate_global_access_in_nodes(analyzer, &branch->compound.statements);
}

static void validate_match_arm_global_access(Analyzer* analyzer, MatchArm* arm)
{
    if (arm->pattern) {
        validate_node_global_access(analyzer, arm->pattern);
    }

    if (arm->guard) {
        validate_node_global_access(analyzer, arm->guard);
    }

    validate_branch_global_access(analyzer, arm->branch);
}

static void validate_match_global_access(Analyzer* analyzer, ASTNode* ast)
{
    if (ast->match.subject) {
        validate_node_global_access(analyzer, ast->match.subject);
    }

    size_t count = count_vector(&ast->match.arms);

    for (size_t i = 0; i < count; i++) {
        MatchArm* arm = get_vector_at(&ast->match.arms, i);

        validate_match_arm_global_access(analyzer, arm);
    }
}

static void validate_prefix_global_access(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* origin = get_reference_origin_from_expression(ast);
    ReferenceType type = get_reference_type(ast);

    if (type != RefNone) {
        validate_constant_reference(analyzer, origin, ast->prefix.operator);
    }

    validate_global_binding_access(analyzer, origin, type, ast->prefix.operator);
    validate_node_global_access(analyzer, ast->prefix.expr);
}

static void validate_global_aggregate_projection(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* owner = get_root_binding(ast->index.target);
    Type type = get_node_representation(ast->index.target);
    Scope* scope = get_scope(owner);
    bool global = owner && is_top_level_scope(scope);

    if (!global || !is_aggregate_type(type.kind)) {
        return;
    }

    bool tuple_projection = analyzer->aggregate_projection && is_inline_aggregate(ast->index.type_id.kind);

    if (!tuple_projection) {
        validate_aggregate_projection(ast);
    }
}

static void validate_index_global_access(Analyzer* analyzer, ASTNode* ast)
{
    validate_global_aggregate_projection(analyzer, ast);

    bool previous = analyzer->aggregate_projection;
    ASTNode* source = ast->index.target;

    analyzer->aggregate_projection = source->type == ASTIdentifier || source->type == ASTIndex;
    validate_node_global_access(analyzer, source);
    analyzer->aggregate_projection = false;
    validate_node_global_access(analyzer, ast->index.index);
    analyzer->aggregate_projection = previous;

    if (ast->type != ASTIndexAssignment) {
        validate_call_global_origins(analyzer, ast, RefShared, ast->index.token);
        return;
    }

    validate_call_global_origins(analyzer, source, RefExclusive, ast->index.token);

    if (ast->index.operator.type != TokenEqual) {
        validate_call_global_origins(analyzer, ast, RefExclusive, ast->index.token);
    }

    ASTNode* owner = ast->index.target;

    while (owner->type == ASTIndex) {
        owner = owner->index.target;
    }

    if (owner->type == ASTIdentifier) {
        ASTNode* origin = get_reference_origin_or_self(owner->identifier.symbol);

        validate_global_binding_access(analyzer, origin, RefExclusive, ast->index.token);
    }

    validate_node_global_access(analyzer, ast->index.value);
}

static void validate_slice_global_access(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* expression = ast->slice.expr;
    ASTNode* origin = get_reference_origin(ast);
    ReferenceType reference = get_reference_type(expression);

    validate_constant_reference(analyzer, origin, ast->slice.token);

    if (reference == RefNone) {
        validate_global_binding_access(analyzer, origin, ast->slice.reference_type, ast->slice.token);
        validate_call_global_origins(analyzer, ast, ast->slice.reference_type, ast->slice.token);
    }

    validate_node_global_access(analyzer, expression);
    validate_node_global_access(analyzer, ast->slice.start);
    validate_node_global_access(analyzer, ast->slice.end);
}

static void validate_whole_aggregate_global_access(Analyzer* analyzer, ASTNode* origin, Token token)
{
    Scope* scope = get_scope(origin);
    Type type = get_node_representation(origin);

    bool whole = !analyzer->aggregate_projection && is_aggregate_type(type.kind);

    if (!whole || !is_top_level_scope(scope)) {
        return;
    }

    Vector* moves = get_missing_leaves(origin);
    bool available = is_initialized(origin) && !is_moved(origin) && !moves->count;

    if (!available) {
        semantic_error("Function requires a fully initialized and available aggregate", token);
    }
}

static void validate_variable_global_access(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* origin = get_reference_origin_or_self(ast->identifier.symbol);

    validate_whole_aggregate_global_access(analyzer, origin, ast->identifier.token);
    validate_call_global_origins(analyzer, ast, RefShared, ast->identifier.token);
    validate_global_binding_access(analyzer, origin, RefShared, ast->identifier.token);
}

static void validate_initializer_global_access(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* expression = ast->binding.expr;
    bool previous = analyzer->aggregate_projection;
    bool projection = expression->type == ASTIdentifier || expression->type == ASTIndex;

    analyzer->aggregate_projection = ast->binding.destructure_count && projection;
    validate_node_global_access(analyzer, expression);
    validate_global_destructuring_source(analyzer, ast);
    analyzer->aggregate_projection = previous;
}

static void validate_node_global_access(Analyzer* analyzer, ASTNode* ast)
{
    if (!ast) {
        return;
    }

    switch (ast->type) {
        case ASTCompound:
            validate_global_access_in_nodes(analyzer, &ast->compound.statements);
            break;
        case ASTSlice:
            validate_slice_global_access(analyzer, ast);
            break;
        case ASTArray:
            validate_global_access_in_nodes(analyzer, &ast->array.elements);
            break;
        case ASTTuple:
            validate_global_access_in_nodes(analyzer, &ast->tuple.elements);
            break;
        case ASTIndex:
        case ASTIndexAssignment:
            validate_index_global_access(analyzer, ast);
            break;
        case ASTAssignment: {
            ASTNode* origin = get_reference_origin_or_self(ast->assignment.symbol);
            validate_call_global_origins(analyzer, ast->assignment.symbol, RefExclusive, ast->assignment.token);
            validate_global_binding_access(analyzer, origin, RefExclusive, ast->assignment.token);
            validate_node_global_access(analyzer, ast->assignment.expr);
            break;
        }
        case ASTBinary:
            validate_node_global_access(analyzer, ast->binary.left_expr);
            validate_node_global_access(analyzer, ast->binary.right_expr);
            break;
        case ASTBuiltinCall:
            validate_constant_builtin(analyzer, ast->builtin_call.builtin, ast->builtin_call.token);
            validate_global_access_in_nodes(analyzer, &ast->builtin_call.args);
            break;
        case ASTFor:
            validate_node_global_access(analyzer, ast->for_statement.array);
            validate_node_global_access(analyzer, ast->for_statement.end);
            validate_branch_global_access(analyzer, ast->for_statement.body);
            break;
        case ASTWhile:
            validate_node_global_access(analyzer, ast->while_statement.condition);
            validate_branch_global_access(analyzer, ast->while_statement.body);
            break;
        case ASTConditional:
            validate_node_global_access(analyzer, ast->conditional.condition);
            validate_branch_global_access(analyzer, ast->conditional.then_branch);
            validate_branch_global_access(analyzer, ast->conditional.else_branch);
            break;
        case ASTMatch:
            validate_match_global_access(analyzer, ast);
            break;
        case ASTEnumValue:
        case ASTConstructorCall:
            validate_node_global_access(analyzer, ast->constructor_call.expr);
            break;
        case ASTFunctionCall:
            validate_call_argument_access(analyzer, ast, ast->function_call.symbol, ast->function_call.token);
            validate_global_access_in_nodes(analyzer, &ast->function_call.args);
            validate_function_global_access(analyzer, ast, false);
            break;
        case ASTPrefix:
            validate_prefix_global_access(analyzer, ast);
            break;
        case ASTReturn:
            validate_node_global_access(analyzer, ast->return_statement.expr);
            break;
        case ASTIdentifier:
            validate_variable_global_access(analyzer, ast);
            break;
        case ASTBinding:
            validate_initializer_global_access(analyzer, ast);
            break;
        default:
            break;
    }
}

void track_global_argument_accesses(Analyzer* analyzer, ASTNode* call)
{
    call->function_call.shared_argument_origins.count = 0;
    call->function_call.exclusive_argument_origins.count = 0;
    Vector* params = &call->function_call.symbol->function_definition.params;
    Vector* arguments = &call->function_call.args;

    for (size_t i = 0; i < arguments->count; i++) {
        ASTNode* parameter = get_call_parameter(params, i);
        ReferenceType type = get_parameter_argument_reference(parameter);

        track_global_argument_access(analyzer, call, arguments->data[i], type);
    }
}

void validate_function_global_access(Analyzer* analyzer, ASTNode* call, bool apply_effects)
{
    ASTNode* function = call->function_call.symbol;

    if (analyzer->constant_scope && is_function_in_path(analyzer->constant_functions, function)) {
        semantic_token_error("Cannot evaluate incomplete function ", function->function_definition.token);
    }

    bool recursive = is_function_in_path(analyzer->function_path, function);

    validate_function_binding_initializations(function, recursive);

    if (recursive && is_call_in_path(analyzer->function_path, function, call)) {
        return;
    }

    FunctionPath path = {function, analyzer->function_path, call};
    analyzer->function_path = &path;

    validate_function_binding_moves(analyzer, function);
    validate_global_access_in_nodes(analyzer, &function->function_definition.body->compound.statements);

    if (apply_effects && !recursive) {
        apply_function_ownership_effects(analyzer, function);
    }

    analyzer->function_path = path.previous;
}

void validate_global_binding_access(Analyzer* analyzer, ASTNode* origin, ReferenceType type, Token token)
{
    validate_constant_mutation(origin, type, token);

    if (!origin || !is_top_level_scope(get_scope(origin))) {
        return;
    }

    validate_constant_binding(analyzer, origin, token);
    validate_call_global_access(analyzer, origin, type, token);

    Type value_type = get_node_data_type(origin);
    bool moved = is_moved(origin);

    if (is_owned_type(value_type) && moved) {
        semantic_error("Function cannot access a moved binding", token);
    }

    if (type == RefShared && has_exclusive_access(origin)) {
        binding_access_error("Function requires shared access to binding ", token, " while exclusive access is active");
    }

    if (type == RefExclusive
        && (has_exclusive_access(origin) || *get_shared_access_count(origin))) {
        binding_access_error("Function requires exclusive access to binding ", token, " while another access is active");
    }
}
