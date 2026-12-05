#ifndef SCOPE_H
#define SCOPE_H

#include "common/table.h"

typedef struct ASTNode ASTNode;
typedef struct Scope Scope;

typedef struct Scope
{
    Scope* parent;
    Scope* function_scope;
    size_t level;
    Table symbols;
} Scope;

Scope* create_scope(Scope* parent);
void free_scope(Scope* scope);
ASTNode* get_local_symbol(const Scope* scope, StringView id);
size_t get_scope_level(const Scope* scope);
ASTNode* get_symbol(const Scope* scope, StringView id);
bool is_top_level_scope(const Scope* scope);
ASTNode* set_local_symbol(Scope* scope, StringView id, ASTNode* symbol);

#endif
