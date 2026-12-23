#ifndef TOKEN_LIST_H
#define TOKEN_LIST_H

#include "common/vector.h"
#include "compiler/lexer/token.h"

void append_token_name(Vector* names, Token token);
size_t find_token_name(Vector* names, Token token);

#endif
