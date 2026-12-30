#ifndef PARSER_GENERIC_H
#define PARSER_GENERIC_H

#include "compiler/parser/parser.h"

bool is_type_argument_list(Parser* parser);
bool parse_generic_names(Parser* parser, bool allow_constraints);
Type parse_named_type(Parser* parser, ReferenceType reference_type, bool* complete);
bool parse_type_arguments(Parser* parser, Vector* types);

#endif
