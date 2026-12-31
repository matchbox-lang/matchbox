#include "compiler/analyzer/aggregate_reference.h"
#include "common/array_type.h"
#include "common/memory.h"
#include "common/string_view.h"
#include "compiler/analyzer/reference.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"

typedef struct AggregateReferenceState
{
    ASTNode* node;
    Vector references;
    bool persistent;
} AggregateReferenceState;

static AggregateReferenceState* find_aggregate_reference_state(Analyzer* analyzer, ASTNode* ast)
{
    StringView key = create_string_view((const char*)&ast, sizeof(ast));

    return get_table_at(&analyzer->aggregate_references, key);
}

static Vector* create_aggregate_references(Analyzer* analyzer, ASTNode* ast)
{
    AggregateReferenceState* state = find_aggregate_reference_state(analyzer, ast);

    if (state) {
        return &state->references;
    }

    state = allocate_zeroed_memory(1, sizeof(AggregateReferenceState));
    state->node = ast;
    state->persistent = is_variable_type(ast) || is_function_definition(ast);
    StringView key = create_string_view((const char*)&state->node, sizeof(state->node));

    set_table_at(&analyzer->aggregate_references, key, state);

    return &state->references;
}

static bool aggregate_references_equal(const AggregateReference* left, const AggregateReference* right)
{
    if (left->origin != right->origin || left->reference != right->reference) {
        return false;
    }

    return left->leaf_offset == right->leaf_offset && left->origin_leaf_offset == right->origin_leaf_offset;
}

static bool contains_aggregate_reference(const Vector* references, const AggregateReference* access)
{
    size_t index = 0;

    while (index < references->count && !aggregate_references_equal(references->data[index], access)) {
        index++;
    }

    return index < references->count;
}

static void append_aggregate_reference(Vector* references, AggregateReference access)
{
    if (contains_aggregate_reference(references, &access)) {
        return;
    }

    AggregateReference* copy = allocate_memory(sizeof(AggregateReference));
    *copy = access;

    push_vector_item(references, copy);
}

static void copy_aggregate_reference(Analyzer* analyzer, ASTNode* destination, AggregateReference access, size_t start,
    size_t offset, size_t leaves)
{
    if (!aggregate_reference_in_range(&access, start, leaves)) {
        return;
    }

    access.leaf_offset += offset - start;

    add_aggregate_reference(analyzer, destination, access);
}

static void free_aggregate_reference_state(AggregateReferenceState* state)
{
    free_aggregate_reference_vector(&state->references);
    free_memory(state);
}

static void free_aggregate_reference_bucket(TableItem* item)
{
    while (item) {
        free_aggregate_reference_state(item->value);

        item = item->next;
    }
}

static void discard_transient_aggregate_reference_state(Analyzer* analyzer, TableItem* item)
{
    AggregateReferenceState* state = item->value;

    if (state->persistent) {
        return;
    }

    delete_table_at(&analyzer->aggregate_references, item->key);
    free_aggregate_reference_state(state);
}

static void discard_transient_aggregate_reference_bucket(Analyzer* analyzer, TableItem* item)
{
    while (item) {
        TableItem* next = item->next;

        discard_transient_aggregate_reference_state(analyzer, item);

        item = next;
    }
}

static void release_removed_aggregate_reference(AggregateReference* access, bool active)
{
    if (active) {
        adjust_reference_access_count(access->origin, access->reference, -1);
    }

    free_memory(access);
}

static size_t retain_aggregate_reference(Vector* references, size_t kept, AggregateReference* access, bool remove,
    bool active)
{
    if (remove) {
        release_removed_aggregate_reference(access, active);

        return kept;
    }

    references->data[kept] = access;

    return kept + 1;
}

static void validate_member_access(Analyzer* analyzer, ASTNode* binding, const AggregateReference* access)
{
    Scope* origin_scope = get_scope(access->origin);
    Scope* scope = get_scope(binding);

    if (analyzer->function && scope && is_top_level_scope(scope)) {
        validate_reference_escape(access->origin, binding->binding.token);
    }

    if (origin_scope && scope && origin_scope->level > scope->level) {
        semantic_error("A reference cannot outlive its underlying storage", binding->binding.token);
    }

    validate_reference_binding_access(access->origin, access->reference, binding->binding.token);
}

static void validate_aggregate_access_in_range(Analyzer* analyzer, ASTNode* binding, const AggregateReference* access,
    size_t start, size_t leaves)
{
    if (!aggregate_reference_in_range(access, start, leaves)) {
        return;
    }

    validate_member_access(analyzer, binding, access);
}

static void adjust_aggregate_access_in_range(const AggregateReference* access, size_t start, size_t leaves)
{
    if (!aggregate_reference_in_range(access, start, leaves)) {
        return;
    }

    adjust_reference_access_count(access->origin, access->reference, 1);
}

static void initialize_parameter_member(Analyzer* analyzer, ASTNode* parameter, ValueMember member,
    size_t offset)
{
    size_t position = offset + member.leaf_offset;

    if (member.reference != RefNone) {
        AggregateReference access = {parameter, member.reference, position, position};

        add_aggregate_reference(analyzer, parameter, access);

        return;
    }

    initialize_aggregate_parameter(analyzer, parameter, member.type, position);
}

static bool is_aggregate_return_reference(AggregateReference access)
{
    if (get_reference_type(access.origin) != RefNone) {
        return true;
    }

    Type type = get_node_representation(access.origin);

    return is_aggregate_type(type.kind) && access.origin_leaf_offset != SIZE_MAX;
}

static void validate_aggregate_return_reference(AggregateReference access, Token token)
{
    validate_reference_escape(access.origin, token);

    Scope* scope = get_scope(access.origin);
    bool parameter = is_parameter(access.origin);
    bool reference = is_aggregate_return_reference(access);
    bool global = scope && is_top_level_scope(scope);

    if (!global && !(parameter && reference)) {
        semantic_error("Cannot return a value containing a reference to local storage", token);
    }
}

static ASTNode* find_aggregate_origin_argument(ASTNode* caller, ASTNode* callee, ASTNode* origin)
{
    Vector* params = &callee->function_definition.params;
    size_t index = 0;

    while (index < params->count && params->data[index] != origin) {
        index++;
    }

    if (index == params->count) {
        return NULL;
    }

    return caller->function_call.args.data[index];
}

static void resolve_aggregate_call_reference(Analyzer* analyzer, ASTNode* caller, ASTNode* callee,
    AggregateReference access)
{
    ASTNode* argument = find_aggregate_origin_argument(caller, callee, access.origin);

    if (!argument) {
        add_aggregate_reference(analyzer, caller, access);

        return;
    }

    Type type = get_node_representation(argument);

    if (is_aggregate_type(type.kind) && get_reference_type(argument) == RefNone) {
        copy_aggregate_references(analyzer, caller, argument, access.origin_leaf_offset, access.leaf_offset, 1);

        return;
    }

    Vector* origins = get_reference_origins_from_expression(argument);

    for (size_t i = 0; i < origins->count; i++) {
        access.origin = origins->data[i];

        add_aggregate_reference(analyzer, caller, access);
    }

    if (origins->count) {
        return;
    }

    access.origin = get_argument_reference_origin(argument);

    if (access.origin) {
        add_aggregate_reference(analyzer, caller, access);
    }
}

static void set_aggregate_call_reference_origins(Analyzer* analyzer, ASTNode* caller)
{
    const Vector* references = get_aggregate_references(analyzer, caller);

    if (get_reference_type(caller) == RefNone) {
        return;
    }

    Vector* origins = get_reference_origins(caller);

    for (size_t i = 0; i < references->count; i++) {
        AggregateReference* access = references->data[i];

        add_reference_origin(origins, access->origin);
    }
}

void activate_aggregate_region_access(Analyzer* analyzer, ASTNode* binding, size_t start, size_t leaves)
{
    const Vector* references = get_aggregate_references(analyzer, binding);

    for (size_t i = 0; i < references->count; i++) {
        validate_aggregate_access_in_range(analyzer, binding, references->data[i], start, leaves);
    }

    for (size_t i = 0; i < references->count; i++) {
        adjust_aggregate_access_in_range(references->data[i], start, leaves);
    }
}

void activate_merged_aggregate_access(Analyzer* analyzer, ASTNode* binding)
{
    const Vector* references = get_aggregate_references(analyzer, binding);

    if (!references->count) {
        return;
    }

    activate_aggregate_region_access(analyzer, binding, 0, SIZE_MAX);
    binding->binding.reference_access_active = true;
}

void add_aggregate_reference(Analyzer* analyzer, ASTNode* ast, AggregateReference access)
{
    Vector* references = create_aggregate_references(analyzer, ast);

    append_aggregate_reference(references, access);
}

bool aggregate_reference_in_range(const AggregateReference* access, size_t start, size_t leaves)
{
    return access->leaf_offset >= start && access->leaf_offset - start < leaves;
}

bool aggregate_reference_vector_includes(const Vector* references, const Vector* subset)
{
    size_t index = 0;

    while (index < subset->count && contains_aggregate_reference(references, subset->data[index])) {
        index++;
    }

    return index == subset->count;
}

bool aggregate_reference_vectors_equal(const Vector* left, const Vector* right)
{
    if (left->count != right->count) {
        return false;
    }

    size_t index = 0;

    while (index < left->count && aggregate_references_equal(left->data[index], right->data[index])) {
        index++;
    }

    return index == left->count;
}

void clear_aggregate_references(Analyzer* analyzer, ASTNode* ast)
{
    AggregateReferenceState* state = find_aggregate_reference_state(analyzer, ast);

    if (!state) {
        return;
    }

    StringView key = create_string_view((const char*)&state->node, sizeof(state->node));

    delete_table_at(&analyzer->aggregate_references, key);
    free_aggregate_reference_vector(&state->references);
    free_memory(state);
}

void copy_aggregate_reference_vector(Vector* destination, const Vector* source)
{
    if (destination == source) {
        return;
    }

    free_aggregate_reference_vector(destination);

    for (size_t i = 0; i < source->count; i++) {
        AggregateReference* copy = allocate_memory(sizeof(AggregateReference));
        *copy = *(AggregateReference*)source->data[i];

        push_vector_item(destination, copy);
    }
}

void copy_aggregate_references(Analyzer* analyzer, ASTNode* destination, ASTNode* source, size_t start, size_t offset,
    size_t leaves)
{
    const Vector* references = get_aggregate_references(analyzer, source);

    for (size_t i = 0; i < references->count; i++) {
        AggregateReference access = *(AggregateReference*)references->data[i];

        copy_aggregate_reference(analyzer, destination, access, start, offset, leaves);
    }
}

void copy_array_item_references(Analyzer* analyzer, ASTNode* destination, ASTNode* source, size_t leaves)
{
    if (!leaves) {
        return;
    }

    const Vector* references = get_aggregate_references(analyzer, source);

    for (size_t i = 0; i < references->count; i++) {
        AggregateReference access = *(AggregateReference*)references->data[i];
        access.leaf_offset %= leaves;
        add_aggregate_reference(analyzer, destination, access);
    }
}

void discard_transient_aggregate_references(Analyzer* analyzer)
{
    Table* states = &analyzer->aggregate_references;

    for (size_t i = 0; i < states->capacity; i++) {
        discard_transient_aggregate_reference_bucket(analyzer, states->data[i]);
    }
}

void free_aggregate_reference_states(Analyzer* analyzer)
{
    Table* states = &analyzer->aggregate_references;

    for (size_t i = 0; i < states->capacity; i++) {
        free_aggregate_reference_bucket(states->data[i]);
    }

    free_table(states);
}

void free_aggregate_reference_vector(Vector* references)
{
    free_vector_items(references);
    init_vector(references);
}

const Vector* get_aggregate_references(Analyzer* analyzer, ASTNode* ast)
{
    if (ast->type == ASTIdentifier) {
        ast = ast->identifier.symbol;
    }

    AggregateReferenceState* state = find_aggregate_reference_state(analyzer, ast);

    if (state) {
        return &state->references;
    }

    static const Vector empty;

    return &empty;
}

void initialize_aggregate_parameter(Analyzer* analyzer, ASTNode* parameter, Type type, size_t offset)
{
    type = get_type_representation(type);

    if (!has_reference_members(type)) {
        return;
    }

    bool array = type.kind == TypeArray;
    size_t count = array ? type.array->count : count_value_members(type);

    for (size_t i = 0; i < count; i++) {
        ValueMember member = get_value_member(type, i);
        initialize_parameter_member(analyzer, parameter, member, offset);
    }
}

void merge_aggregate_reference_vectors(Vector* destination, const Vector* source)
{
    for (size_t i = 0; i < source->count; i++) {
        AggregateReference access = *(AggregateReference*)source->data[i];

        append_aggregate_reference(destination, access);
    }
}

void release_aggregate_access(Analyzer* analyzer, ASTNode* binding)
{
    const Vector* references = get_aggregate_references(analyzer, binding);

    for (size_t i = 0; i < references->count; i++) {
        const AggregateReference* access = references->data[i];

        adjust_reference_access_count(access->origin, access->reference, -1);
    }

    binding->binding.reference_access_active = false;
}

void remove_aggregate_references(Analyzer* analyzer, ASTNode* ast, size_t start, size_t leaves)
{
    AggregateReferenceState* state = find_aggregate_reference_state(analyzer, ast);

    if (!state) {
        return;
    }

    Vector* references = &state->references;
    bool active = is_binding_node(ast) && ast->binding.reference_access_active;
    size_t kept = 0;

    for (size_t i = 0; i < references->count; i++) {
        AggregateReference* access = references->data[i];
        bool remove = aggregate_reference_in_range(access, start, leaves);
        kept = retain_aggregate_reference(references, kept, access, remove, active);
    }

    references->count = kept;

    if (active && !kept) {
        ast->binding.reference_access_active = false;
    }
}

void set_aggregate_binding_references(Analyzer* analyzer, ASTNode* binding, ASTNode* expression)
{
    Type type = get_node_representation(binding);
    ReferenceType reference = get_reference_type(binding);
    bool array_access = type.kind == TypeArray && reference != RefNone;

    if (array_access && expression->type == ASTPrefix) {
        expression = expression->prefix.expr;
    }

    const Vector* carried = get_aggregate_references(analyzer, expression);

    if (!is_aggregate_type(type.kind) && (reference == RefNone || !carried->count)) {
        return;
    }

    size_t leaves = type.kind == TypeArraySlice ? SIZE_MAX : count_type_leaves(type);

    clear_aggregate_references(analyzer, binding);
    copy_aggregate_references(analyzer, binding, expression, 0, 0, leaves);
}

void set_aggregate_call_references(Analyzer* analyzer, ASTNode* caller, ASTNode* callee)
{
    const Vector* references = get_aggregate_references(analyzer, callee);

    for (size_t i = 0; i < references->count; i++) {
        AggregateReference access = *(AggregateReference*)references->data[i];

        resolve_aggregate_call_reference(analyzer, caller, callee, access);
    }

    set_aggregate_call_reference_origins(analyzer, caller);
}

void set_aggregate_reference_vector(Analyzer* analyzer, ASTNode* ast, const Vector* source)
{
    if (!source->count) {
        clear_aggregate_references(analyzer, ast);

        return;
    }

    Vector* destination = create_aggregate_references(analyzer, ast);

    copy_aggregate_reference_vector(destination, source);
}

void track_aggregate_return(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* expression = ast->return_statement.expr;
    const Vector* references = get_aggregate_references(analyzer, expression);
    ASTNode* function = analyzer->function;

    for (size_t i = 0; i < references->count; i++) {
        AggregateReference access = *(AggregateReference*)references->data[i];

        validate_aggregate_return_reference(access, ast->return_statement.token);
        add_aggregate_reference(analyzer, function, access);
    }
}
