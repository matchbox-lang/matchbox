#ifndef AST_GENERIC_H
#define AST_GENERIC_H

#include "compiler/ast/ast.h"

typedef struct GenericConstraint
{
    Token name;
    ASTNode* declaration;
} GenericConstraint;

struct GenericFunction
{
    GenericBindings bindings;
    Vector constraints;
    Token source;
    ASTNode* template;
    ASTNode* specializations;
    Scope* declaration_scope;
    bool analyzed;
    bool cached;
};

#endif
