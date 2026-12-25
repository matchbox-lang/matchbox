#include "compiler/scope.h"
#include "common/memory.h"
#include "common/table.h"
#include "compiler/namespace.h"
#include "runtime/string_object.h"
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

static void copy_scope_bucket(Scope* destination, const TableItem* item)
{
    for (; item; item = item->next) {
        set_local_symbol(destination, item->key, item->value);
    }
}

static Scope* get_function_scope(Scope* scope, Scope* parent)
{
    if (parent) {
        return parent->function_scope;
    }

    return scope;
}

Scope* copy_scope_chain(const Scope* scope)
{
    if (!scope) {
        return NULL;
    }

    Scope* parent = copy_scope_chain(scope->parent);
    Scope* copy = create_scope(parent);
    copy->imports = scope->imports;
    copy->function_scope = scope->function_scope;

    for (size_t i = 0; i < scope->symbols.capacity; i++) {
        copy_scope_bucket(copy, scope->symbols.data[i]);
    }

    return copy;
}

Scope* create_scope(Scope* parent)
{
    Scope* scope = allocate_memory(sizeof(Scope));
    scope->imports = NULL;
    scope->parent = parent;
    scope->function_scope = get_function_scope(scope, parent);
    scope->level = get_scope_level(parent) + 1;

    init_table(&scope->symbols, 32);
    
    return scope;
}

StringObject* create_static_field_id(const StringObject* name, Token field)
{
    size_t length = name->length + 1 + field.length;
    char* chars = allocate_memory(length);

    memcpy(chars, name->chars, name->length);
    chars[name->length] = '.';
    memcpy(chars + name->length + 1, field.chars, field.length);

    StringObject* id = copy_string_object(chars, length);

    free_memory(chars);

    return id;
}

void free_scope(Scope* scope)
{
    if (!scope) {
        return;
    }

    free_table(&scope->symbols);
    free_memory(scope);
}

void free_scope_chain(Scope* scope)
{
    while (scope) {
        Scope* parent = scope->parent;

        free_scope(scope);

        scope = parent;
    }
}

const Scope* get_file_scope(const Scope* scope)
{
    while (scope->parent) {
        scope = scope->parent;
    }

    return scope;
}

ASTNode* get_local_symbol(const Scope* scope, StringView id)
{
    return get_table_at(&scope->symbols, id);
}

size_t get_scope_level(const Scope* scope)
{
    return scope ? scope->level : 0;
}

ASTNode* get_symbol(const Scope* scope, Token token)
{
    StringView id = create_string_view(token.chars, token.length);
    ASTNode* symbol = get_local_symbol(scope, id);

    while (!symbol && scope->parent) {
        scope = scope->parent;
        symbol = get_local_symbol(scope, id);
    }

    return symbol ? symbol : find_import(scope->imports, token);
}

bool is_top_level_scope(const Scope* scope)
{
    return scope->level == 1;
}

void replace_local_symbol(Scope* scope, StringView id, ASTNode* symbol)
{
    delete_table_at(&scope->symbols, id);
    set_local_symbol(scope, id, symbol);
}

ASTNode* set_local_symbol(Scope* scope, StringView id, ASTNode* symbol)
{
    if (set_table_at(&scope->symbols, id, symbol)) {
        return symbol;
    }

    return NULL;
}
