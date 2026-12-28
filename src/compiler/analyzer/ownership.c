#include "compiler/analyzer/ownership.h"
#include "common/array_type.h"
#include "common/math.h"
#include "common/memory.h"
#include "common/table.h"
#include "common/tuple_type.h"
#include "common/vector.h"
#include "compiler/analyzer/aggregate_reference.h"
#include "compiler/analyzer/control_flow.h"
#include "compiler/analyzer/lifetime.h"
#include "compiler/analyzer/reference.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/function_effects.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"

void analyze_ownership_branch(
    Analyzer* analyzer, Vector* states, ASTNode* branch, Type expected_type, Type* type, bool moves_result)
{
    apply_ownership_states(analyzer, states);
    release_references_dead_on_branch(analyzer, states, branch, NULL);
    *type = analyze_else_branch(analyzer, branch, expected_type, moves_result);
    update_ownership_states(analyzer, states);
}

static void apply_function_possible_initializations(ASTNode* function)
{
    FunctionEffects* effects = function->function_definition.effects;
    if (!effects) {
        return;
    }

    Vector* bindings = &effects->possible_initializations;

    for (size_t i = 0; i < bindings->count; i++) {
        ASTNode* symbol = bindings->data[i];
        symbol->binding.binding_state = MAX(symbol->binding.binding_state, BindingPossiblyInitialized);
    }
}

static void apply_function_binding_initializations(ASTNode* function)
{
    FunctionEffects* effects = function->function_definition.effects;
    if (!effects) {
        return;
    }

    Vector* bindings = &effects->initializations;

    apply_function_possible_initializations(function);

    for (size_t i = 0; i < bindings->count; i++) {
        initialize_variable(bindings->data[i]);
    }
}

static bool apply_aggregate_move_effect(Analyzer* analyzer, ASTNode* symbol, const AggregateMoveEffect* move)
{
    if (move->symbol != symbol) {
        return false;
    }

    if (move->restores) {
        mark_leaves_present(symbol, move->leaf_offset, 1);

        return true;
    }

    remove_aggregate_references(analyzer, symbol, move->leaf_offset, 1);
    mark_leaves_missing(symbol, move->leaf_offset, 1);

    return true;
}

static bool apply_aggregate_move_effects(Analyzer* analyzer, ASTNode* symbol, const FunctionEffects* effects)
{
    bool partial = false;

    for (size_t i = 0; i < effects->aggregate_moves.count; i++) {
        bool applied = apply_aggregate_move_effect(analyzer, symbol, effects->aggregate_moves.data[i]);
        partial = partial || applied;
    }

    return partial;
}

static void consume_binding_move_effect(Analyzer* analyzer, ASTNode* symbol)
{
    bool active = is_binding_node(symbol) && symbol->binding.reference_access_active;

    if (active) {
        release_reference_access(analyzer, symbol);
    }

    set_moved_state(symbol, true);
}

static void apply_binding_move_effects(Analyzer* analyzer, ASTNode* symbol, const FunctionEffects* effects)
{
    bool partial = apply_aggregate_move_effects(analyzer, symbol, effects);

    if (!partial) {
        consume_binding_move_effect(analyzer, symbol);

        return;
    }

    Vector* moves = get_missing_leaves(symbol);

    if (!moves->count) {
        initialize_variable(symbol);
    }
}

static void apply_function_binding_moves(Analyzer* analyzer, ASTNode* function)
{
    FunctionEffects* effects = function->function_definition.effects;
    if (!effects) {
        return;
    }

    Vector* moves = &effects->moves;

    for (size_t i = 0; i < moves->count; i++) {
        apply_binding_move_effects(analyzer, moves->data[i], effects);
    }
}

static void apply_aggregate_reference_effect(Analyzer* analyzer, const AggregateReferenceEffect* effect)
{
    if (!effect->changes_references) {
        return;
    }

    ASTNode* symbol = effect->symbol;

    if (symbol->binding.reference_access_active) {
        release_reference_access(analyzer, symbol);
    }

    set_aggregate_reference_vector(analyzer, symbol, &effect->references);
    activate_merged_aggregate_access(analyzer, symbol);
}

static void apply_function_aggregate_references(Analyzer* analyzer, ASTNode* function)
{
    FunctionEffects* effects = function->function_definition.effects;

    if (!effects) {
        return;
    }

    for (size_t i = 0; i < effects->aggregate_references.count; i++) {
        apply_aggregate_reference_effect(analyzer, effects->aggregate_references.data[i]);
    }
}

void apply_function_ownership_effects(Analyzer* analyzer, ASTNode* function)
{
    apply_function_binding_moves(analyzer, function);
    apply_function_binding_initializations(function);
    apply_function_aggregate_references(analyzer, function);
}

static void apply_ownership_state(Analyzer* analyzer, OwnershipState* state)
{
    ASTNode* symbol = state->symbol;

    set_aggregate_reference_vector(analyzer, symbol, &state->aggregate_references);

    Vector* moves = get_missing_leaves(symbol);

    copy_missing_leaves(moves, &state->missing_leaves);
    *get_shared_access_count(symbol) = state->shared_access_count;
    *get_exclusive_access_count(symbol) = state->exclusive_access_count;
    set_moved_state(symbol, state->moved);

    if (!is_binding_node(symbol)) {
        return;
    }

    Vector* origins = get_reference_origins(symbol);

    copy_reference_origins(origins, &state->reference_origins);
    symbol->binding.binding_state = state->binding_state;
    symbol->binding.reference_access_active = state->reference_access_active;
}

void apply_ownership_states(Analyzer* analyzer, Vector* states)
{
    for (size_t i = 0; i < count_vector(states); i++) {
        apply_ownership_state(analyzer, get_vector_at(states, i));
    }
}

static void update_ownership_state(Analyzer* analyzer, OwnershipState* state)
{
    ASTNode* symbol = state->symbol;
    const Vector* symbol_aggregate_references = get_aggregate_references(analyzer, symbol);
    Vector* origins = get_reference_origins(symbol);

    copy_reference_origins(&state->reference_origins, origins);
    copy_aggregate_reference_vector(&state->aggregate_references, symbol_aggregate_references);

    Vector* moves = get_missing_leaves(symbol);

    copy_missing_leaves(&state->missing_leaves, moves);

    state->shared_access_count = *get_shared_access_count(symbol);
    state->exclusive_access_count = *get_exclusive_access_count(symbol);
    state->binding_state = get_binding_state(symbol);
    state->moved = is_moved(symbol);
    state->reference_access_active = is_binding_node(symbol)
        && symbol->binding.reference_access_active;
}

static void capture_symbol_ownership(Analyzer* analyzer, Vector* states, ASTNode* symbol)
{
    if (!is_variable_type(symbol)) {
        return;
    }

    OwnershipState* state = allocate_memory(sizeof(OwnershipState));
    state->symbol = symbol;

    init_vector(&state->reference_origins);
    init_vector(&state->aggregate_references);
    init_vector(&state->missing_leaves);
    update_ownership_state(analyzer, state);
    push_vector_item(states, state);
}

static void capture_scope_ownership(Analyzer* analyzer, Vector* states, Scope* scope)
{
    for (size_t i = 0; i < scope->symbols.capacity; i++) {
        TableItem* item = scope->symbols.data[i];

        while (item) {
            capture_symbol_ownership(analyzer, states, item->value);
            item = item->next;
        }
    }
}

void capture_ownership_states(Analyzer* analyzer, Vector* states, Scope* scope)
{
    init_vector(states);

    while (scope) {
        capture_scope_ownership(analyzer, states, scope);
        scope = scope->parent;
    }

    for (ASTNode* file = analyzer->files; file; file = file->use.previous_file) {
        capture_scope_ownership(analyzer, states, file->use.file->compound.scope);
    }
}

static void consume_aggregate_region(Analyzer* analyzer, ASTNode* owner, size_t offset, size_t leaves, Token token)
{
    bool has_reference_access = *get_shared_access_count(owner) || has_exclusive_access(owner);

    if (has_reference_access) {
        semantic_error("Cannot move an element while its owner has active references", token);
    }

    remove_aggregate_references(analyzer, owner, offset, leaves);
    mark_leaves_missing(owner, offset, leaves);
}

static size_t count_index_leaves(ASTNode* ast)
{
    Type type = ast->index.type_id;
    type = get_type_representation(type);

    if (get_reference_type(ast) != RefNone) {
        return 1;
    }

    return count_type_leaves(type);
}

static bool is_owned_projection(ASTNode* ast)
{
    if (get_reference_type(ast) != RefNone) {
        return false;
    }

    if (ast->type != ASTIndex) {
        return true;
    }

    Type type = get_node_data_type(ast->index.target);
    Type type_base = get_type_representation(type);

    if (!ast->index.constant || type_base.kind != TypeTuple) {
        return false;
    }

    return is_owned_projection(ast->index.target);
}

static bool can_consume_aggregate_element(ASTNode* ast, ASTNode* owner)
{
    Type source = get_node_representation(ast->index.target);

    if (source.kind != TypeTuple || !owner || !ast->index.constant) {
        return false;
    }

    return is_owned_projection(ast->index.target);
}

void consume_aggregate_element(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* owner = get_root_binding(ast->index.target);
    Type owner_type = get_node_representation(owner);
    bool destructured_array = owner && is_binding_node(owner) && get_reference_type(owner) == RefNone;

    destructured_array = destructured_array && owner->binding.destructure_count;
    destructured_array = destructured_array && is_array_type(owner_type.kind);

    if (destructured_array) {
        ast->index.moves_value = true;

        return;
    }

    if (!can_consume_aggregate_element(ast, owner)) {
        semantic_error("Cannot move an individual array element", ast->index.token);
    }

    validate_aggregate_projection(ast);

    size_t offset = get_ownership_binding_offset(ast);
    size_t leaves = count_index_leaves(ast);

    ast->index.moves_value = true;

    consume_aggregate_region(analyzer, owner, offset, leaves, ast->index.token);
}

static bool is_aggregate_value(ASTNode* ast)
{
    if (!ast || get_reference_type(ast) != RefNone) {
        return false;
    }

    Type type = get_node_representation(ast);

    return type.kind == TypeTuple || is_array_type(type.kind);
}

static void validate_destructured_field(ASTNode* expression, size_t index, Token token)
{
    ASTNode* owner = get_root_binding(expression);
    Type type = get_node_representation(expression);
    TupleElement element = type.tuple->elements[index];
    size_t offset = get_ownership_binding_offset(expression);
    size_t leaves = count_tuple_element_leaves(element);
    Vector* moves = get_missing_leaves(owner);
    bool unavailable = missing_leaves_overlap(moves, offset + element.leaf_offset, leaves);

    if (unavailable) {
        semantic_error("Tuple field is uninitialized or moved", token);
    }
}

static void consume_destructured_field(Analyzer* analyzer, ASTNode* binding, ASTNode* expression, size_t index)
{
    ASTNode* target = analyzer->current_nodes->data[analyzer->next_node + index];

    if (is_none(target)) {
        return;
    }

    ASTNode* owner = get_root_binding(expression);
    Type type = get_node_data_type(expression);
    Type type_base = get_type_representation(type);
    TupleElement element = type_base.tuple->elements[index];
    size_t offset = get_ownership_binding_offset(expression);
    size_t position = element.leaf_offset;
    size_t leaves = count_type_leaves(element.type);
    Token token = binding->binding.token;

    if (element.reference != RefNone) {
        leaves = count_tuple_element_leaves(element);
    }

    validate_destructured_field(expression, index, token);

    bool owned = element.reference == RefNone && is_owned_type(element.type);

    if (owned || element.reference == RefExclusive) {
        consume_aggregate_region(analyzer, owner, offset + position, leaves, token);
    }
}

static void consume_array_destructuring_source(Analyzer* analyzer, ASTNode* expression, Type type)
{
    Type element = get_type_representation(type.array->element_type);

    if (is_identifier(expression) && is_inline_aggregate(element.kind)) {
        track_non_escaping_member_read(expression->identifier.symbol);
    }

    consume_transferred_value(analyzer, expression);
}

bool consume_destructuring_source(Analyzer* analyzer, ASTNode* binding, ASTNode* expression)
{
    if (!binding->binding.destructure_count || !is_aggregate_value(expression)) {
        return false;
    }

    Type type = get_node_representation(expression);
    size_t count = binding->binding.destructure_count;
    size_t actual_count = type.kind == TypeTuple ? type.tuple->count : type.array->count;

    if (count != actual_count) {
        semantic_error("Destructuring element count does not match", binding->binding.token);
    }

    set_reference_origins_from_expression(analyzer, binding, expression);

    if (is_array_type(type.kind)) {
        consume_array_destructuring_source(analyzer, expression, type);

        return true;
    }

    ASTNode* owner = get_root_binding(expression);

    if (!owner || !is_owned_projection(expression)) {
        consume_owned_value(analyzer, expression);

        return true;
    }

    for (size_t i = 0; i < count; i++) {
        consume_destructured_field(analyzer, binding, expression, i);
    }

    return true;
}

static bool should_release_owned_reference_access(ASTNode* symbol, const Vector* references)
{
    if (!references->count || !is_binding_node(symbol)) {
        return false;
    }

    return symbol->binding.reference_access_active;
}

static void consume_owned_variable(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* symbol = ast->identifier.symbol;
    const Vector* symbol_aggregate_references = get_aggregate_references(analyzer, symbol);
    bool moved = is_moved(symbol);
    bool exclusive = has_exclusive_access(symbol);
    size_t shared = *get_shared_access_count(symbol);

    if (moved || exclusive || shared) {
        semantic_error("Cannot move an unavailable binding", ast->identifier.token);
    }

    Type type = get_node_representation(symbol);

    if (is_inline_aggregate(type.kind)) {
        size_t leaves = count_type_leaves(type);

        mark_leaves_missing(symbol, 0, leaves);
    } else {
        set_moved_state(symbol, true);
    }

    if (should_release_owned_reference_access(symbol, symbol_aggregate_references)) {
        release_reference_access(analyzer, symbol);
    }
}

static void move_owned_value(Analyzer* analyzer, ASTNode* ast)
{
    if (ast->type == ASTIndex) {
        consume_aggregate_element(analyzer, ast);
    }

    if (ast->type == ASTIdentifier) {
        consume_owned_variable(analyzer, ast);
    }
}

static void consume_value(Analyzer* analyzer, ASTNode* ast, bool escapes)
{
    Type type = get_node_data_type(ast);
    ReferenceType reference = get_reference_type(ast);

    if (reference != RefNone) {
        return;
    }

    if (escapes) {
        record_escaping_allocation(analyzer, ast);
    }

    if (is_owned_type(type)) {
        move_owned_value(analyzer, ast);
    }
}

void consume_direct_binding_value(Analyzer* analyzer, ASTNode* ast)
{
    Type type = get_node_representation(ast);
    bool transfers_tuple = ast->type == ASTIdentifier || ast->type == ASTIndex || ast->type == ASTConstructorCall;
    bool escapes = is_inline_aggregate(type.kind) && !transfers_tuple;

    consume_value(analyzer, ast, escapes);
}

void consume_enum_payload(Analyzer* analyzer, ASTNode* subject, ASTNode* binding)
{
    Type type = get_node_representation(binding);
    ReferenceType reference = get_reference_type(binding);
    bool move_only = has_string_values(type) || is_owned_type(type);
    bool transfers = reference == RefExclusive || (reference == RefNone && move_only);

    if (!transfers) {
        return;
    }

    if (get_reference_type(subject) != RefNone) {
        semantic_error("Cannot move a payload through an enum reference", binding->binding.token);
    }

    record_escaping_allocation(analyzer, subject);
    move_owned_value(analyzer, subject);
}

void consume_owned_value(Analyzer* analyzer, ASTNode* ast)
{
    consume_value(analyzer, ast, true);
}

void consume_transferred_value(Analyzer* analyzer, ASTNode* ast)
{
    Type type = get_node_representation(ast);

    consume_value(analyzer, ast, is_inline_aggregate(type.kind));
}

static void init_ownership_state_copy(OwnershipState* destination, OwnershipState* source)
{
    *destination = *source;

    init_vector(&destination->reference_origins);
    init_vector(&destination->aggregate_references);
    init_vector(&destination->missing_leaves);
    copy_missing_leaves(&destination->missing_leaves, &source->missing_leaves);
    copy_aggregate_reference_vector(&destination->aggregate_references, &source->aggregate_references);
    copy_reference_origins(&destination->reference_origins, &source->reference_origins);
}

void copy_ownership_states(Vector* destination, Vector* source)
{
    init_vector(destination);

    for (size_t i = 0; i < count_vector(source); i++) {
        OwnershipState* source_state = get_vector_at(source, i);
        OwnershipState* destination_state = allocate_memory(sizeof(OwnershipState));

        init_ownership_state_copy(destination_state, source_state);
        push_vector_item(destination, destination_state);
    }
}

void free_ownership_states(Vector* states)
{
    for (size_t i = 0; i < count_vector(states); i++) {
        OwnershipState* state = get_vector_at(states, i);
        free_vector(&state->reference_origins);
        free_aggregate_reference_vector(&state->aggregate_references);
        free_vector(&state->missing_leaves);
        free_memory(state);
    }

    free_vector(states);
}

void merge_ownership_outcome(Analyzer* analyzer, Vector* merged_states, Vector* states, bool* initialized)
{
    if (!*initialized) {
        copy_ownership_states(merged_states, states);
        *initialized = true;

        return;
    }

    merge_ownership_states(analyzer, merged_states, states);
    update_ownership_states(analyzer, merged_states);
}

static BindingState merge_binding_states(BindingState left, BindingState right)
{
    return left == right ? left : BindingPossiblyInitialized;
}

static void merge_ownership_state(Analyzer* analyzer, OwnershipState* then_state, OwnershipState* else_state)
{
    OwnershipState merged;

    init_ownership_state_copy(&merged, then_state);
    merge_reference_origins(&merged.reference_origins, &else_state->reference_origins);
    merge_aggregate_reference_vectors(&merged.aggregate_references, &else_state->aggregate_references);
    merge_missing_leaves(&merged.missing_leaves, &else_state->missing_leaves);

    merged.binding_state = merge_binding_states(then_state->binding_state, else_state->binding_state);
    merged.moved = then_state->moved || else_state->moved;
    merged.reference_access_active = then_state->reference_access_active || else_state->reference_access_active;

    apply_ownership_state(analyzer, &merged);
    free_vector(&merged.reference_origins);
    free_aggregate_reference_vector(&merged.aggregate_references);
    free_vector(&merged.missing_leaves);
}

static void adjust_binding_access_counts(ReferenceType reference, const Vector* origins,
    const Vector* aggregate_references, int change)
{
    if (reference != RefNone || !aggregate_references->count) {
        adjust_reference_origin_counts(origins, reference, change);

        return;
    }

    for (size_t i = 0; i < aggregate_references->count; i++) {
        const AggregateReference* access = aggregate_references->data[i];

        adjust_reference_access_count(access->origin, access->reference, change);
    }
}

static void reconcile_binding_access_counts(Analyzer* analyzer, const OwnershipState* then_state)
{
    ASTNode* symbol = then_state->symbol;

    if (!is_binding_node(symbol)) {
        return;
    }

    ReferenceType reference = get_reference_type(symbol);

    if (then_state->reference_access_active) {
        adjust_binding_access_counts(reference, &then_state->reference_origins, &then_state->aggregate_references, -1);
    }

    if (!symbol->binding.reference_access_active) {
        return;
    }

    Vector* origins = get_reference_origins(symbol);
    const Vector* references = get_aggregate_references(analyzer, symbol);

    adjust_binding_access_counts(reference, origins, references, 1);
}

void merge_ownership_states(Analyzer* analyzer, Vector* then_states, Vector* else_states)
{
    size_t count = count_vector(then_states);

    for (size_t i = 0; i < count; i++) {
        OwnershipState* then_state = get_vector_at(then_states, i);
        OwnershipState* else_state = get_vector_at(else_states, i);

        merge_ownership_state(analyzer, then_state, else_state);
    }

    for (size_t i = 0; i < count; i++) {
        OwnershipState* then_state = get_vector_at(then_states, i);

        reconcile_binding_access_counts(analyzer, then_state);
    }
}

static bool is_tracked_global_binding(ASTNode* symbol)
{
    Scope* scope = get_scope(symbol);
    Type type = get_node_representation(symbol);
    bool persistent = is_binding_node(symbol) && symbol->binding.is_static;
    bool tracked = persistent || is_aggregate_type(type.kind);

    return is_top_level_scope(scope) && tracked && get_reference_type(symbol) == RefNone;
}

static bool requires_return_initialization(OwnershipState* state)
{
    if (state->binding_state == BindingInitialized) {
        return false;
    }

    return is_tracked_global_binding(state->symbol);
}

static void record_uninitialized_binding_return(ASTNode* function, OwnershipState* state)
{
    ASTNode* symbol = state->symbol;

    if (!requires_return_initialization(state)) {
        return;
    }

    FunctionEffects* effects = function->function_definition.effects;
    if (!effects) {
        effects = create_function_effects(function);
    }

    push_vector_item(&effects->uninitialized_returns, symbol);
}

static void record_aggregate_return_moves(ASTNode* function, OwnershipState* state)
{
    ASTNode* symbol = state->symbol;
    Type type = get_node_representation(symbol);
    Vector* moves = &state->missing_leaves;

    if (!is_inline_aggregate(type.kind) || !is_tracked_global_binding(symbol) || !moves->count) {
        return;
    }

    if (!function->function_definition.effects) {
        create_function_effects(function);
    }

    for (size_t i = 0; i < moves->count; i++) {
        size_t offset = (uintptr_t)moves->data[i] - 1;

        add_function_aggregate_move(function, symbol, offset, false);
    }
}

static void record_aggregate_reference_effect(ASTNode* function, ASTNode* symbol, const Vector* references)
{
    Type type = get_node_representation(symbol);

    if (!is_inline_aggregate(type.kind) || !is_tracked_global_binding(symbol)) {
        return;
    }

    AggregateReferenceEffect* effect = get_aggregate_reference_effect(function, symbol);

    merge_aggregate_reference_vectors(&effect->references, references);
}

static void record_return_ownership(ASTNode* function, OwnershipState* state)
{
    record_uninitialized_binding_return(function, state);
    record_aggregate_return_moves(function, state);

    if (state->aggregate_references.count) {
        record_aggregate_reference_effect(function, state->symbol, &state->aggregate_references);
    }
}

static void record_aggregate_slot_move(ASTNode* function, OwnershipState* state, void* move)
{
    size_t offset = (uintptr_t)move - 1;
    bool existing = missing_leaves_overlap(&state->missing_leaves, offset, 1);

    if (!existing) {
        add_function_aggregate_move(function, state->symbol, offset, false);
    }
}

static void record_aggregate_slot_restoration(ASTNode* function, OwnershipState* state, void* move)
{
    size_t offset = (uintptr_t)move - 1;
    Vector* moves = get_missing_leaves(state->symbol);
    bool moved = missing_leaves_overlap(moves, offset, 1);

    if (!moved) {
        add_function_aggregate_move(function, state->symbol, offset, true);
    }
}

static void record_aggregate_move_effects(ASTNode* function, OwnershipState* state)
{
    if (is_moved(state->symbol)) {
        return;
    }

    Vector* moves = get_missing_leaves(state->symbol);

    for (size_t i = 0; i < moves->count; i++) {
        record_aggregate_slot_move(function, state, moves->data[i]);
    }

    for (size_t i = 0; i < state->missing_leaves.count; i++) {
        record_aggregate_slot_restoration(function, state, state->missing_leaves.data[i]);
    }
}

static void record_binding_move_effect(ASTNode* function, OwnershipState* state)
{
    Vector* moves = get_missing_leaves(state->symbol);
    bool unchanged = missing_leaves_include(&state->missing_leaves, moves);
    bool restored = !missing_leaves_include(moves, &state->missing_leaves);
    bool moved = is_moved(state->symbol) || !unchanged || restored;

    if (!moved || state->moved) {
        return;
    }

    FunctionEffects* effects = function->function_definition.effects;
    if (!effects) {
        effects = create_function_effects(function);
    }

    push_vector_item(&effects->moves, state->symbol);
    record_aggregate_move_effects(function, state);
}

static void record_function_binding_initialization(ASTNode* function, OwnershipState* state)
{
    ASTNode* symbol = state->symbol;
    bool initialized = is_initialized(symbol);
    bool possible = symbol->binding.binding_state != BindingUninitialized;
    bool uninitialized_return = false;

    FunctionEffects* effects = function->function_definition.effects;
    if (effects) {
        uninitialized_return = contains_vector_item(&effects->uninitialized_returns, symbol);
    }

    bool initializes = state->binding_state != BindingInitialized && initialized && !uninitialized_return;
    bool possibly_initializes = state->binding_state == BindingUninitialized && possible;
    symbol->binding.binding_state = state->binding_state;

    if (!initializes && !possibly_initializes) {
        return;
    }

    if (!effects) {
        effects = create_function_effects(function);
    }

    if (initializes) {
        push_vector_item(&effects->initializations, symbol);
    }

    if (possibly_initializes) {
        push_vector_item(&effects->possible_initializations, symbol);
    }
}

static void record_function_binding_move(ASTNode* function, OwnershipState* state)
{
    ASTNode* symbol = state->symbol;

    if (!is_tracked_global_binding(symbol)) {
        return;
    }

    record_binding_move_effect(function, state);
    set_moved_state(symbol, state->moved);

    Vector* moves = get_missing_leaves(symbol);

    copy_missing_leaves(moves, &state->missing_leaves);
    record_function_binding_initialization(function, state);
}

static void record_function_aggregate_references(Analyzer* analyzer, ASTNode* function, OwnershipState* state)
{
    ASTNode* symbol = state->symbol;
    Type type = get_node_representation(symbol);

    if (!is_inline_aggregate(type.kind) || !is_tracked_global_binding(symbol)) {
        return;
    }

    const Vector* references = get_aggregate_references(analyzer, symbol);
    bool unchanged = aggregate_reference_vectors_equal(references, &state->aggregate_references);
    FunctionEffects* effects = function->function_definition.effects;
    bool has_returns = effects && effects->aggregate_references.count;

    if (unchanged && !has_returns) {
        return;
    }

    AggregateReferenceEffect* effect = get_aggregate_reference_effect(function, symbol);

    merge_aggregate_reference_vectors(&effect->references, references);

    effect->changes_references = !aggregate_reference_vectors_equal(&effect->references, &state->aggregate_references);
}

static void merge_aggregate_return_moves(ASTNode* function)
{
    FunctionEffects* effects = function->function_definition.effects;

    if (!effects) {
        return;
    }

    for (size_t i = 0; i < effects->aggregate_moves.count; i++) {
        AggregateMoveEffect* move = effects->aggregate_moves.data[i];

        mark_leaves_missing(move->symbol, move->leaf_offset, 1);
    }

    free_vector_items(&effects->aggregate_moves);
    init_vector(&effects->aggregate_moves);
}

void record_function_binding_moves(Analyzer* analyzer, ASTNode* function, Vector* states)
{
    merge_aggregate_return_moves(function);

    for (size_t i = 0; i < states->count; i++) {
        record_function_aggregate_references(analyzer, function, states->data[i]);
        record_function_binding_move(function, states->data[i]);
    }

    apply_ownership_states(analyzer, states);
    free_ownership_states(states);
}

void record_return_initializations(Analyzer* analyzer)
{
    Vector states;
    capture_ownership_states(analyzer, &states, analyzer->current_scope);

    for (size_t i = 0; i < states.count; i++) {
        record_return_ownership(analyzer->function, states.data[i]);
    }

    free_ownership_states(&states);
}

static void release_reference_dead_on_branch(Analyzer* analyzer, ASTNode* symbol, ASTNode* branch, ASTNode* binding)
{
    if (!is_binding_node(symbol) || !symbol->binding.reference_access_active) {
        return;
    }

    if (analyzer->repl_mode && is_top_level_scope(symbol->binding.scope)) {
        return;
    }

    StringObject* id = symbol->binding.id;

    if (branch_uses_reference(branch, id, binding) || continuation_uses_reference(analyzer, id)) {
        return;
    }

    release_reference_access(analyzer, symbol);
}

void release_references_dead_on_branch(Analyzer* analyzer, Vector* states, ASTNode* branch, ASTNode* binding)
{
    size_t count = count_vector(states);

    for (size_t i = 0; i < count; i++) {
        OwnershipState* state = get_vector_at(states, i);

        release_reference_dead_on_branch(analyzer, state->symbol, branch, binding);
    }
}

void record_escaping_allocation(Analyzer* analyzer, ASTNode* ast)
{
    while (ast && ast->type == ASTConstructorCall) {
        ast = ast->constructor_call.expr;
    }

    if (!ast) {
        return;
    }

    Type type = get_node_representation(ast);
    bool tuple = is_inline_aggregate(type.kind) && is_owned_type(type);
    bool pointer = is_identifier(ast) && (type.kind == TypeArray || type.kind == TypeString);

    if (!tuple && !pointer) {
        return;
    }

    ASTNode* binding = get_root_binding(ast);

    if (!binding || contains_vector_item(&analyzer->escaping_allocations, binding)) {
        return;
    }

    push_vector_item(&analyzer->escaping_allocations, binding);
}

void restore_aggregate_element(ASTNode* ast)
{
    Type source = get_node_representation(ast->index.target);

    if (source.kind != TypeTuple || ast->index.operator.type != TokenEqual) {
        return;
    }

    ASTNode* owner = get_root_binding(ast->index.target);

    if (!is_owned_projection(ast->index.target)) {
        return;
    }

    Vector* moves = get_missing_leaves(owner);

    if (!moves->count) {
        return;
    }

    size_t offset = get_ownership_binding_offset(ast);
    size_t leaves = count_index_leaves(ast);

    mark_leaves_present(owner, offset, leaves);

    if (!moves->count) {
        initialize_variable(owner);
    }
}

void update_ownership_states(Analyzer* analyzer, Vector* states)
{
    for (size_t i = 0; i < count_vector(states); i++) {
        OwnershipState* state = get_vector_at(states, i);

        update_ownership_state(analyzer, state);
    }
}

void validate_aggregate_projection(ASTNode* ast)
{
    ASTNode* owner = get_root_binding(ast->index.target);

    if (!owner || !is_owned_projection(ast->index.target)) {
        return;
    }

    Vector* moves = get_missing_leaves(owner);
    bool restoring = ast->type == ASTIndexAssignment && ast->index.operator.type == TokenEqual;

    if (!moves->count || restoring) {
        return;
    }

    size_t offset = get_ownership_binding_offset(ast);
    size_t leaves = count_index_leaves(ast);

    bool moved = missing_leaves_overlap(moves, offset, leaves);

    if (moved) {
        semantic_error("Tuple field is uninitialized or moved", ast->index.token);
    }
}

static void validate_selected_destructured_field(Analyzer* analyzer, ASTNode* binding, size_t index)
{
    ASTNode* target = analyzer->current_nodes->data[analyzer->next_node + index];

    if (is_none(target)) {
        return;
    }

    validate_destructured_field(binding->binding.expr, index, binding->binding.token);
}

void validate_global_destructuring_source(Analyzer* analyzer, ASTNode* binding)
{
    ASTNode* expression = binding->binding.expr;
    ASTNode* owner = get_root_binding(expression);
    Type type = get_node_representation(expression);

    Scope* scope = get_scope(owner);

    bool global = scope && is_top_level_scope(scope);

    if (!global || !is_inline_aggregate(type.kind) || !is_owned_projection(expression)) {
        return;
    }

    for (size_t i = 0; i < binding->binding.destructure_count; i++) {
        validate_selected_destructured_field(analyzer, binding, i);
    }
}

static bool requires_loop_initialization_check(OwnershipState* entry)
{
    ASTNode* symbol = entry->symbol;

    if (!is_binding_node(symbol)) {
        return false;
    }

    return symbol->binding.binding_type != BindingMutable && entry->binding_state == BindingUninitialized;
}

static void validate_loop_initialization(OwnershipState* entry, Token token)
{
    ASTNode* symbol = entry->symbol;

    if (!requires_loop_initialization_check(entry)) {
        return;
    }

    if (symbol->binding.binding_state != BindingUninitialized) {
        semantic_error("Cannot initialize fixed outer binding across iterations", token);
    }
}

static void validate_loop_reference_origins(OwnershipState* entry, Token token)
{
    Vector* origins = get_reference_origins(entry->symbol);
    size_t count = count_vector(origins);

    for (size_t i = 0; i < count; i++) {
        ASTNode* origin = get_vector_at(origins, i);
        bool existing = contains_vector_item(&entry->reference_origins, origin);

        if (!existing) {
            semantic_error("Cannot change origin of an outer reference", token);
        }
    }
}

static void validate_loop_aggregate_moves(OwnershipState* entry, Token token)
{
    Vector* moves = get_missing_leaves(entry->symbol);
    bool unchanged = missing_leaves_include(&entry->missing_leaves, moves);

    if (!unchanged) {
        semantic_error("Cannot move an outer aggregate member across iterations", token);
    }
}

static void validate_loop_aggregate_reference_origins(Analyzer* analyzer, const OwnershipState* entry, Token token)
{
    const Vector* references = get_aggregate_references(analyzer, entry->symbol);

    bool unchanged = aggregate_reference_vector_includes(&entry->aggregate_references, references);

    if (!unchanged) {
        semantic_error("Cannot change origin of an outer aggregate reference", token);
    }
}

void validate_loop_ownership(Analyzer* analyzer, Vector* entry_states, Token token)
{
    size_t count = count_vector(entry_states);

    for (size_t i = 0; i < count; i++) {
        OwnershipState* entry = get_vector_at(entry_states, i);
        ASTNode* symbol = entry->symbol;
        bool moved = is_moved(symbol);

        if (moved && !entry->moved) {
            semantic_error("Cannot move outer reference across iterations", token);
        }

        validate_loop_aggregate_moves(entry, token);
        validate_loop_reference_origins(entry, token);
        validate_loop_aggregate_reference_origins(analyzer, entry, token);
        validate_loop_initialization(entry, token);
    }
}
