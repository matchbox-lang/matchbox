#include "compiler/analyzer/global_access.h"
#include "common/array_type.h"
#include "common/tuple_type.h"
#include "common/vector.h"
#include "compiler/analyzer/builtin.h"
#include "compiler/analyzer/function.h"
#include "compiler/analyzer/ownership.h"
#include "compiler/analyzer/reference.h"
#include "compiler/analyzer/tuple.h"
#include "compiler/analyzer/variable.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/function_effects.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"

static void validate_node_global_access(Analyzer* analyzer, ASTNode* ast);

static bool is_function_in_path(FunctionPath* path, ASTNode* function)
{
    if (!path || path->function == function) {
        return path != NULL;
    }

    return is_function_in_path(path->previous, function);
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
}

static void validate_function_binding_initialization(ASTNode* function, ASTNode* symbol, bool recursive)
{
    bool initialized = symbol->variable_definition.binding_state != BindingUninitialized;

    if (symbol->variable_definition.binding_type != BindingMutable && (recursive || initialized)) {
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
    ASTNode* owner = get_root_binding(ast->index.array);
    Type type = get_node_representation(ast->index.array);
    Scope* scope = get_scope(owner);

    if (!owner || type.kind != TypeTuple || !is_top_level_scope(scope)) {
        return;
    }

    bool tuple_projection = analyzer->aggregate_projection && ast->index.type_id.kind == TypeTuple;

    if (!tuple_projection) {
        validate_aggregate_projection(ast);
    }
}

static void validate_index_global_access(Analyzer* analyzer, ASTNode* ast)
{
    validate_global_aggregate_projection(analyzer, ast);

    bool previous = analyzer->aggregate_projection;
    ASTNode* source = ast->index.array;

    analyzer->aggregate_projection = source->type == ASTVariable || source->type == ASTIndex;
    validate_node_global_access(analyzer, source);
    analyzer->aggregate_projection = false;
    validate_node_global_access(analyzer, ast->index.index);
    analyzer->aggregate_projection = previous;

    if (ast->type != ASTIndexAssignment) {
        return;
    }

    ASTNode* owner = ast->index.array;

    while (owner->type == ASTIndex) {
        owner = owner->index.array;
    }

    if (owner->type == ASTVariable) {
        ASTNode* origin = get_reference_origin_or_self(owner->variable.symbol);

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
    }

    validate_node_global_access(analyzer, expression);
    validate_node_global_access(analyzer, ast->slice.start);
    validate_node_global_access(analyzer, ast->slice.end);
}

static void validate_whole_tuple_global_access(Analyzer* analyzer, ASTNode* origin, Token token)
{
    Scope* scope = get_scope(origin);
    Type type = get_node_representation(origin);

    if (!is_top_level_scope(scope) || type.kind != TypeTuple || analyzer->aggregate_projection) {
        return;
    }

    Vector* moves = get_tuple_moves(origin);
    bool available = is_initialized(origin) && !is_moved(origin) && !moves->count;

    if (!available) {
        semantic_error("Function requires a fully initialized and available tuple", token);
    }
}

static void validate_variable_global_access(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* origin = get_reference_origin_or_self(ast->variable.symbol);

    validate_whole_tuple_global_access(analyzer, origin, ast->variable.token);
    validate_global_binding_access(analyzer, origin, RefShared, ast->variable.token);
}

static void validate_initializer_global_access(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* expression = ast->variable_definition.expr;
    bool previous = analyzer->aggregate_projection;
    bool projection = expression->type == ASTVariable || expression->type == ASTIndex;

    analyzer->aggregate_projection = ast->variable_definition.destructure_count && projection;
    validate_node_global_access(analyzer, expression);
    validate_destructuring_source(analyzer, ast);
    analyzer->aggregate_projection = previous;
}

static void validate_node_global_access(Analyzer* analyzer, ASTNode* ast)
{
    if (!ast) {
        return;
    }

    switch (ast->type) {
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
        case ASTConversion:
            validate_node_global_access(analyzer, ast->conversion.expr);
            break;
        case ASTFunctionCall:
            validate_call_argument_access(analyzer, ast, ast->function_call.symbol, ast->function_call.token);
            validate_global_access_in_nodes(analyzer, &ast->function_call.args);
            validate_function_global_access(analyzer, ast->function_call.symbol, false);
            break;
        case ASTPrefix:
            validate_prefix_global_access(analyzer, ast);
            break;
        case ASTReturn:
            validate_node_global_access(analyzer, ast->return_statement.expr);
            break;
        case ASTVariable:
            validate_variable_global_access(analyzer, ast);
            break;
        case ASTVariableDefinition:
            validate_initializer_global_access(analyzer, ast);
            break;
        default:
            break;
    }
}

bool contains_binding(const Vector* bindings, const ASTNode* symbol)
{
    size_t position = 0;

    while (position < bindings->count && bindings->data[position] != symbol) {
        position++;
    }

    return position < bindings->count;
}

void validate_function_global_access(Analyzer* analyzer, ASTNode* function, bool apply_effects)
{
    if (analyzer->constant_scope && is_function_in_path(analyzer->constant_functions, function)) {
        semantic_token_error("Cannot evaluate incomplete function ", function->function_definition.token);
    }

    bool recursive = is_function_in_path(analyzer->function_path, function);

    validate_function_binding_initializations(function, recursive);

    if (recursive) {
        return;
    }

    FunctionPath path = {function, analyzer->function_path};
    analyzer->function_path = &path;

    validate_function_binding_moves(analyzer, function);
    validate_global_access_in_nodes(analyzer, &function->function_definition.body->compound.statements);

    if (apply_effects) {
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
