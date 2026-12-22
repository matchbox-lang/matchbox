#include "compiler/generator/storage_layout.h"
#include "common/errors.h"
#include "common/memory.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/generator/type_layout.h"
#include <stdint.h>

typedef struct SymbolStorage
{
    const ASTNode* symbol;
    int global_position;
    int register_position;
    bool allocation;
    OwnedMembers owned_members;
} SymbolStorage;

static SymbolStorage* find_symbol_storage(const StorageLayout* layout, const ASTNode* symbol)
{
    StringView key = create_string_view((const char*)&symbol, sizeof(symbol));

    return get_table_at(&layout->symbols, key);
}

static SymbolStorage* add_symbol_storage(StorageLayout* layout, const ASTNode* symbol)
{
    SymbolStorage* storage = allocate_memory(sizeof(SymbolStorage));
    storage->symbol = symbol;
    storage->global_position = -1;
    storage->register_position = -1;
    storage->allocation = false;
    storage->owned_members = OwnedMembersNone;
    
    StringView key = create_string_view((const char*)&storage->symbol, sizeof(storage->symbol));

    set_table_at(&layout->symbols, key, storage);

    return storage;
}

static void assign_global_position(StorageLayout* layout, ASTNode* node, size_t* position)
{
    if (!is_binding_node(node)) {
        return;
    }

    size_t slots = get_node_slot_count(node);

    if (slots > (size_t)UINT16_MAX + 1 - *position) {
        global_index_overflow_error();
    }

    SymbolStorage* storage = find_symbol_storage(layout, node);

    if (!storage) {
        storage = add_symbol_storage(layout, node);
    }

    storage->global_position = (int)*position;
    *position += slots;
}

static void free_symbol_storage_bucket(TableItem* item)
{
    while (item) {
        free_memory(item->value);

        item = item->next;
    }
}

size_t assign_global_positions(StorageLayout* layout, const Vector* nodes)
{
    size_t position = 0;

    for (size_t i = 0; i < nodes->count; i++) {
        assign_global_position(layout, nodes->data[i], &position);
    }

    return position;
}

size_t assign_parameter_positions(StorageLayout* layout, const Vector* parameters)
{
    size_t position = 0;

    for (size_t i = 0; i < parameters->count; i++) {
        ASTNode* parameter = parameters->data[i];

        set_register_position(layout, parameter, (int)position);

        position += get_node_slot_count(parameter);
    }

    return position;
}

size_t count_node_slots(const Vector* nodes)
{
    size_t slots = 0;

    for (size_t i = 0; i < nodes->count; i++) {
        slots += get_node_slot_count(nodes->data[i]);
    }

    return slots;
}

void free_storage_layout(StorageLayout* layout)
{
    for (size_t i = 0; i < layout->symbols.capacity; i++) {
        free_symbol_storage_bucket(layout->symbols.data[i]);
    }

    free_table(&layout->symbols);
}

OwnedMembers get_binding_owned_members(const StorageLayout* layout, const ASTNode* symbol)
{
    const SymbolStorage* storage = find_symbol_storage(layout, symbol);

    return storage ? storage->owned_members : OwnedMembersNone;
}

OwnedMembers get_function_result_owned_members(const StorageLayout* layout, const ASTNode* function)
{
    const SymbolStorage* storage = find_symbol_storage(layout, function);

    return storage ? storage->owned_members : OwnedMembersNone;
}

int get_global_position(const StorageLayout* layout, const ASTNode* symbol)
{
    const SymbolStorage* storage = find_symbol_storage(layout, symbol);

    if (!storage || storage->global_position < 0) {
        fatal_error("Global storage position is unavailable");
    }

    return storage->global_position;
}

size_t get_node_slot_count(const ASTNode* ast)
{
    Type type = get_node_representation(ast);
    size_t slots = get_value_slot_count(type);

    if (get_reference_type(ast) != RefNone && !is_slice_type(type.kind)) {
        return 1;
    }

    return slots;
}

int get_register_position(const StorageLayout* layout, const ASTNode* symbol)
{
    const SymbolStorage* storage = find_symbol_storage(layout, symbol);

    if (!storage || storage->register_position < 0) {
        fatal_error("Local storage position is unavailable");
    }

    return storage->register_position;
}

_Noreturn void global_index_overflow_error(void)
{
    fatal_error("Cannot create more than %u globals", UINT16_MAX + 1u);
}

bool has_binding_allocation(const StorageLayout* layout, const ASTNode* symbol)
{
    const SymbolStorage* storage = find_symbol_storage(layout, symbol);

    return storage && storage->allocation;
}

void init_storage_layout(StorageLayout* layout)
{
    init_table(&layout->symbols, 256);
}

void set_binding_allocation(StorageLayout* layout, const ASTNode* symbol, bool allocation)
{
    SymbolStorage* storage = find_symbol_storage(layout, symbol);

    storage->allocation = allocation;
    storage->owned_members = OwnedMembersNone;
}

void set_binding_owned_members(StorageLayout* layout, const ASTNode* symbol, OwnedMembers members)
{
    SymbolStorage* storage = find_symbol_storage(layout, symbol);

    storage->owned_members = members;
}

void set_function_result_owned_members(StorageLayout* layout, const ASTNode* function, OwnedMembers members)
{
    SymbolStorage* storage = find_symbol_storage(layout, function);

    if (!storage && members == OwnedMembersNone) {
        return;
    }

    if (!storage) {
        storage = add_symbol_storage(layout, function);
    }

    storage->owned_members = members;
}

void set_register_position(StorageLayout* layout, const ASTNode* symbol, int position)
{
    SymbolStorage* storage = find_symbol_storage(layout, symbol);

    if (!storage) {
        storage = add_symbol_storage(layout, symbol);
    }

    storage->register_position = position;
}
