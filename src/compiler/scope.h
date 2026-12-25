#ifndef SCOPE_H
#define SCOPE_H

#include "common/table.h"
#include "compiler/lexer/token.h"

typedef struct ASTNode ASTNode;
typedef struct Scope Scope;
typedef struct StringObject StringObject;

typedef struct Scope
{
    Scope* parent;
    Scope* function_scope;
    size_t level;
    Table symbols;
    ASTNode* imports;
} Scope;

Scope* copy_scope_chain(const Scope* scope);
Scope* create_scope(Scope* parent);
StringObject* create_static_field_id(const StringObject* name, Token field);
void free_scope(Scope* scope);
void free_scope_chain(Scope* scope);
const Scope* get_file_scope(const Scope* scope);
ASTNode* get_local_symbol(const Scope* scope, StringView id);
size_t get_scope_level(const Scope* scope);
ASTNode* get_symbol(const Scope* scope, Token token);
bool is_top_level_scope(const Scope* scope);
void replace_local_symbol(Scope* scope, StringView id, ASTNode* symbol);
ASTNode* set_local_symbol(Scope* scope, StringView id, ASTNode* symbol);

#endif
