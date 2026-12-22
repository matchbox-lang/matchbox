#include "compiler/ast/binding.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"

static bool leaf_in_range(const void* leaf, size_t start, size_t leaves)
{
    size_t position = (uintptr_t)leaf - 1;

    return position >= start && position - start < leaves;
}

static void append_missing_leaf(Vector* destination, const void* leaf)
{
    size_t position = (uintptr_t)leaf - 1;
    bool existing = missing_leaves_overlap(destination, position, 1);

    if (!existing) {
        push_vector_item(destination, (void*)leaf);
    }
}

static void retain_missing_leaf(Vector* missing, size_t index, size_t* count, size_t start, size_t leaves)
{
    if (leaf_in_range(missing->data[index], start, leaves)) {
        return;
    }

    missing->data[(*count)++] = missing->data[index];
}

static bool includes_missing_leaf(const Vector* destination, const void* leaf)
{
    size_t position = (uintptr_t)leaf - 1;

    return missing_leaves_overlap(destination, position, 1);
}

void copy_missing_leaves(Vector* destination, const Vector* source)
{
    if (destination == source) {
        return;
    }

    resize_vector(destination, source->count);

    for (size_t i = 0; i < source->count; i++) {
        destination->data[i] = source->data[i];
    }
}

BindingState get_binding_state(const ASTNode* ast)
{
    if (!ast) {
        return BindingUninitialized;
    }

    if (ast->type == ASTBinding) {
        return ast->binding.binding_state;
    }

    return ast->type == ASTParameter ? BindingInitialized : BindingUninitialized;
}

Vector* get_missing_leaves(ASTNode* binding)
{
    if (is_parameter(binding)) {
        return &binding->parameter.missing_leaves;
    }

    return &binding->binding.missing_leaves;
}

bool has_no_value_reads(ASTNode* ast)
{
    return ast->binding.read_count == ast->binding.discarded_read_count;
}

bool has_only_non_escaping_member_reads(const ASTNode* binding)
{
    bool non_escaping = binding->binding.read_count == binding->binding.non_escaping_read_count;

    return non_escaping && !binding->binding.address_taken;
}

void initialize_variable(ASTNode* ast)
{
    if (is_binding_node(ast)) {
        ast->binding.binding_state = BindingInitialized;
    }
}

bool is_initialized(const ASTNode* ast)
{
    BindingState state = get_binding_state(ast);

    return state == BindingInitialized;
}

bool is_moved(ASTNode* symbol)
{
    if (is_parameter(symbol)) {
        return symbol->parameter.moved;
    }

    return symbol->binding.moved;
}

void mark_address_taken(ASTNode* symbol)
{
    if (!symbol || !is_binding_node(symbol)) {
        return;
    }

    symbol->binding.address_taken = true;
}

void mark_leaves_missing(ASTNode* binding, size_t start, size_t leaves)
{
    Vector* missing = get_missing_leaves(binding);

    for (size_t i = 0; i < leaves; i++) {
        append_missing_leaf(missing, (void*)(uintptr_t)(start + i + 1));
    }

    mark_address_taken(binding);
}

void mark_leaves_present(ASTNode* binding, size_t start, size_t leaves)
{
    Vector* missing = get_missing_leaves(binding);
    size_t count = 0;

    for (size_t i = 0; i < missing->count; i++) {
        retain_missing_leaf(missing, i, &count, start, leaves);
    }

    missing->count = count;
}

void merge_missing_leaves(Vector* destination, const Vector* source)
{
    for (size_t i = 0; i < source->count; i++) {
        append_missing_leaf(destination, source->data[i]);
    }
}

bool missing_leaves_include(const Vector* destination, const Vector* source)
{
    size_t index = 0;

    while (index < source->count && includes_missing_leaf(destination, source->data[index])) {
        index++;
    }

    return index == source->count;
}

bool missing_leaves_overlap(const Vector* missing, size_t start, size_t leaves)
{
    size_t index = 0;

    while (index < missing->count && !leaf_in_range(missing->data[index], start, leaves)) {
        index++;
    }

    return index < missing->count;
}

bool requires_variable_initializer(const ASTNode* ast)
{
    BindingType binding_type = ast->binding.binding_type;

    if (binding_type == BindingConstant) {
        return true;
    }

    TypeKind kind = ast->binding.type_id.kind;

    return binding_type == BindingFixed && kind == TypeUnknown;
}

void set_moved_state(ASTNode* symbol, bool moved)
{
    if (is_parameter(symbol)) {
        symbol->parameter.moved = moved;

        return;
    }

    symbol->binding.moved = moved;
}

void track_non_escaping_member_read(ASTNode* symbol)
{
    if (!is_binding_node(symbol)) {
        return;
    }

    Type type = get_node_representation(symbol);

    if (is_array_type(type.kind)) {
        symbol->binding.non_escaping_read_count++;
    }
}

void track_variable_read(ASTNode* symbol)
{
    if (!is_binding_node(symbol)) {
        return;
    }

    symbol->binding.read_count++;
}
