#ifndef ANALYZER_TUPLE_H
#define ANALYZER_TUPLE_H

#include "common/tuple_type.h"
#include "compiler/analyzer/analyzer.h"

void analyze_moving_tuple_arguments(Analyzer* analyzer, Vector* arguments, const TupleType* pattern);
void analyze_tuple(Analyzer* analyzer, ASTNode* ast);
void analyze_tuple_arguments(Analyzer* analyzer, ASTNode* ast, bool arguments_moved);
Type analyze_tuple_binary(Analyzer* analyzer, Token operator, Type left, Type right, Type* operand_type);
void analyze_tuple_compound_operand(Analyzer* analyzer, ASTNode* ast);
void analyze_tuple_index(Analyzer* analyzer, ASTNode* ast, Type type, uint64_t value);
void apply_tuple_annotations(Analyzer* analyzer, ASTNode* tuple, size_t count);
const char* get_tuple_prefix_error(Token operator, Type type);
void resolve_tuple_type(Analyzer* analyzer, Type* type);
void specialize_field_default(Analyzer* analyzer, TupleElement* field, Type pattern);
bool supports_tuple_binary(Token operator, Type left, Type right);

#endif
