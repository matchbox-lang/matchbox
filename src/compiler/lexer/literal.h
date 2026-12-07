#ifndef LITERAL_H
#define LITERAL_H

#include "common/unicode.h"
#include "compiler/lexer/token.h"

#define LITERAL_SCALAR_MAX_LENGTH 10

uint64_t decode_binary_literal(Token token);
uint64_t decode_decimal_literal(Token token);
double decode_float_literal(Token token);
uint64_t decode_hexadecimal_literal(Token token);
bool decode_literal_scalar(const char* chars, size_t length, DecodedScalar* scalar);
uint64_t decode_octal_literal(Token token);
bool decode_string_contents(const char* chars, size_t length, char* bytes, size_t* count);

#endif
