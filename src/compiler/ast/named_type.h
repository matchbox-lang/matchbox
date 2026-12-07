#ifndef AST_NAMED_TYPE_H
#define AST_NAMED_TYPE_H

#include "compiler/lexer/token.h"
#include "compiler/generic_bindings.h"
#include <stdbool.h>

struct NamedType
{
    Token token;
    Token suffix;
    GenericBindings* bindings;
    bool reference;
};

void free_named_type(const NamedType* named);

#endif
