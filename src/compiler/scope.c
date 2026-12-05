#include "compiler/scope.h"
#include "common/memory.h"
#include "common/table.h"
#include <stdbool.h>
#include <stddef.h>

static Scope* get_function_scope(Scope* scope, Scope* parent)
{
    if (parent) {
        return parent->function_scope;
    }

    return scope;
}

Scope* create_scope(Scope* parent)
{
    Scope* scope = allocate_memory(sizeof(Scope));
    scope->parent = parent;
    scope->function_scope = get_function_scope(scope, parent);
    scope->level = get_scope_level(parent) + 1;

    init_table(&scope->symbols, 32);
    
    return scope;
}

void free_scope(Scope* scope)
{
    if (!scope) {
        return;
    }

    free_table(&scope->symbols);
    free_memory(scope);
}

ASTNode* get_local_symbol(const Scope* scope, StringView id)
{
    return get_table_at(&scope->symbols, id);
}

size_t get_scope_level(const Scope* scope)
{
    return scope ? scope->level : 0;
}

ASTNode* get_symbol(const Scope* scope, StringView id)
{
    ASTNode* symbol = get_table_at(&scope->symbols, id);
    if (symbol) {
        return symbol;
    }

    if (scope->parent) {
        return get_symbol(scope->parent, id);
    }

    return NULL;
}

bool is_top_level_scope(const Scope* scope)
{
    return scope->level == 1;
}

ASTNode* set_local_symbol(Scope* scope, StringView id, ASTNode* symbol)
{
    if (set_table_at(&scope->symbols, id, symbol)) {
        return symbol;
    }

    return NULL;
}
