#include "compiler/analyzer/tuple_reference.h"
#include "common/memory.h"
#include "common/string_view.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/reference.h"

typedef struct TupleReferenceState
{
    ASTNode* node;
    Vector references;
    bool persistent;
} TupleReferenceState;

static TupleReferenceState* find_tuple_reference_state(Analyzer* analyzer, ASTNode* ast)
{
    StringView key = create_string_view((const char*)&ast, sizeof(ast));

    return get_table_at(&analyzer->tuple_references, key);
}

static Vector* create_tuple_references(Analyzer* analyzer, ASTNode* ast)
{
    TupleReferenceState* state = find_tuple_reference_state(analyzer, ast);

    if (state) {
        return &state->references;
    }

    state = allocate_zeroed_memory(1, sizeof(TupleReferenceState));
    state->node = ast;
    state->persistent = is_variable_type(ast) || is_function_definition(ast);
    StringView key = create_string_view((const char*)&state->node, sizeof(state->node));

    set_table_at(&analyzer->tuple_references, key, state);

    return &state->references;
}

static bool tuple_references_equal(const TupleReference* left, const TupleReference* right)
{
    if (left->origin != right->origin || left->reference != right->reference) {
        return false;
    }

    return left->leaf_offset == right->leaf_offset && left->origin_leaf_offset == right->origin_leaf_offset;
}

static void append_tuple_reference(Vector* references, TupleReference access)
{
    size_t index = 0;

    while (index < references->count && !tuple_references_equal(references->data[index], &access)) {
        index++;
    }

    if (index < references->count) {
        return;
    }

    TupleReference* copy = allocate_memory(sizeof(TupleReference));
    *copy = access;

    push_vector_item(references, copy);
}

static void retain_tuple_reference(Analyzer* analyzer, ASTNode* ast, TupleReference access,
    size_t start, size_t leaves)
{
    if (access.leaf_offset >= start && access.leaf_offset - start < leaves) {
        return;
    }

    add_tuple_reference(analyzer, ast, access);
}

static void copy_tuple_reference(Analyzer* analyzer, ASTNode* destination, TupleReference access, size_t start,
    size_t offset, size_t leaves)
{
    if (access.leaf_offset < start || access.leaf_offset - start >= leaves) {
        return;
    }

    access.leaf_offset += offset - start;

    add_tuple_reference(analyzer, destination, access);
}

static void free_tuple_reference_state(TupleReferenceState* state)
{
    free_tuple_reference_vector(&state->references);
    free_memory(state);
}

static void free_tuple_reference_bucket(TableItem* item)
{
    while (item) {
        free_tuple_reference_state(item->value);

        item = item->next;
    }
}

static void discard_transient_tuple_reference_state(Analyzer* analyzer, TableItem* item)
{
    TupleReferenceState* state = item->value;

    if (state->persistent) {
        return;
    }

    delete_table_at(&analyzer->tuple_references, item->key);
    free_tuple_reference_state(state);
}

static void discard_transient_tuple_reference_bucket(Analyzer* analyzer, TableItem* item)
{
    while (item) {
        TableItem* next = item->next;

        discard_transient_tuple_reference_state(analyzer, item);

        item = next;
    }
}

void add_tuple_reference(Analyzer* analyzer, ASTNode* ast, TupleReference access)
{
    Vector* references = create_tuple_references(analyzer, ast);

    append_tuple_reference(references, access);
}

void clear_tuple_references(Analyzer* analyzer, ASTNode* ast)
{
    TupleReferenceState* state = find_tuple_reference_state(analyzer, ast);

    if (!state) {
        return;
    }

    StringView key = create_string_view((const char*)&state->node, sizeof(state->node));

    delete_table_at(&analyzer->tuple_references, key);
    free_tuple_reference_vector(&state->references);
    free_memory(state);
}

void copy_tuple_reference_vector(Vector* destination, const Vector* source)
{
    if (destination == source) {
        return;
    }

    free_tuple_reference_vector(destination);

    for (size_t i = 0; i < source->count; i++) {
        TupleReference* copy = allocate_memory(sizeof(TupleReference));
        *copy = *(TupleReference*)source->data[i];

        push_vector_item(destination, copy);
    }
}

void copy_tuple_references(Analyzer* analyzer, ASTNode* destination, ASTNode* source, size_t start, size_t offset,
    size_t leaves)
{
    const Vector* references = get_tuple_references(analyzer, source);

    for (size_t i = 0; i < references->count; i++) {
        TupleReference access = *(TupleReference*)references->data[i];

        copy_tuple_reference(analyzer, destination, access, start, offset, leaves);
    }
}

void discard_transient_tuple_references(Analyzer* analyzer)
{
    Table* states = &analyzer->tuple_references;

    for (size_t i = 0; i < states->capacity; i++) {
        discard_transient_tuple_reference_bucket(analyzer, states->data[i]);
    }
}

void free_tuple_reference_states(Analyzer* analyzer)
{
    Table* states = &analyzer->tuple_references;

    for (size_t i = 0; i < states->capacity; i++) {
        free_tuple_reference_bucket(states->data[i]);
    }

    free_table(states);
}

void free_tuple_reference_vector(Vector* references)
{
    free_vector_items(references);
    init_vector(references);
}

const Vector* get_tuple_references(Analyzer* analyzer, ASTNode* ast)
{
    if (ast->type == ASTVariable) {
        ast = ast->variable.symbol;
    }

    TupleReferenceState* state = find_tuple_reference_state(analyzer, ast);

    if (state) {
        return &state->references;
    }

    static const Vector empty;

    return &empty;
}

void merge_tuple_reference_vectors(Vector* destination, const Vector* source)
{
    for (size_t i = 0; i < source->count; i++) {
        TupleReference access = *(TupleReference*)source->data[i];

        append_tuple_reference(destination, access);
    }
}

void remove_tuple_references(Analyzer* analyzer, ASTNode* ast, size_t start, size_t leaves)
{
    TupleReferenceState* state = find_tuple_reference_state(analyzer, ast);

    if (!state) {
        return;
    }

    Vector previous = state->references;

    init_vector(&state->references);

    for (size_t i = 0; i < previous.count; i++) {
        TupleReference access = *(TupleReference*)previous.data[i];

        retain_tuple_reference(analyzer, ast, access, start, leaves);
    }

    free_tuple_reference_vector(&previous);
}

void set_tuple_reference_vector(Analyzer* analyzer, ASTNode* ast, const Vector* source)
{
    if (!source->count) {
        clear_tuple_references(analyzer, ast);

        return;
    }

    Vector* destination = create_tuple_references(analyzer, ast);

    copy_tuple_reference_vector(destination, source);
}

bool tuple_reference_vectors_equal(const Vector* left, const Vector* right)
{
    if (left->count != right->count) {
        return false;
    }

    size_t index = 0;

    while (index < left->count && tuple_references_equal(left->data[index], right->data[index])) {
        index++;
    }

    return index == left->count;
}
