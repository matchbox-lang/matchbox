#ifndef ANALYZER_CONVERSION_H
#define ANALYZER_CONVERSION_H

#include "compiler/analyzer/analyzer.h"

void analyze_conversion(Analyzer* analyzer, ASTNode* ast);
void analyze_type_conversion(ASTNode* ast, Type destination);
void apply_analyzed_argument_type(ASTNode* argument, Type type);
void apply_declared_type(ASTNode* expression, Type type, ReferenceType reference_type);
bool apply_integer_literal_type(ASTNode* expression, Type type);
void apply_literal_type(ASTNode* expression, Type type);
size_t get_argument_conversion_cost(ASTNode* argument, Type type);
void infer_conversion_literal(ASTNode* ast, Type destination);

#endif
