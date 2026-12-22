#ifndef ANALYZER_TUPLE_H
#define ANALYZER_TUPLE_H

#include "common/tuple_type.h"
#include "compiler/analyzer/analyzer.h"

void activate_merged_tuple_access(Analyzer* analyzer, ASTNode* binding);
void analyze_moving_tuple_arguments(Analyzer* analyzer, Vector* arguments, const TupleType* pattern);
void analyze_tuple(Analyzer* analyzer, ASTNode* ast);
void analyze_tuple_arguments(Analyzer* analyzer, ASTNode* ast, bool arguments_moved);
Type analyze_tuple_binary(Analyzer* analyzer, Token operator, Type left, Type right, Type* operand_type);
void analyze_tuple_compound_operand(Analyzer* analyzer, ASTNode* ast);
void analyze_tuple_copy(Analyzer* analyzer, ASTNode* ast, ASTNode* argument, Token token);
void analyze_tuple_index(Analyzer* analyzer, ASTNode* ast, Type type, uint64_t value);
void analyze_tuple_index_value(Analyzer* analyzer, ASTNode* ast);
void collect_tuple_element_references(Analyzer* analyzer, ASTNode* tuple, ASTNode* expression, TupleElement element);
void initialize_tuple_parameter(Analyzer* analyzer, ASTNode* parameter, Type type, size_t offset);
void release_tuple_access(Analyzer* analyzer, ASTNode* binding);
void resolve_tuple_type(Analyzer* analyzer, Type* type);
void set_tuple_binding_references(Analyzer* analyzer, ASTNode* binding, ASTNode* expression);
void set_tuple_call_references(Analyzer* analyzer, ASTNode* caller, ASTNode* callee);
void track_tuple_return(Analyzer* analyzer, ASTNode* ast);
void validate_tuple_prefix(Token operator, Type type);
void validate_tuple_value_references(Analyzer* analyzer, ASTNode* value, Token token);

#endif
