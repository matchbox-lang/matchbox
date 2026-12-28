#ifndef ANALYZER_EXPRESSION_H
#define ANALYZER_EXPRESSION_H

#include "compiler/analyzer/analyzer.h"

void analyze_binary(Analyzer* analyzer, ASTNode* ast);
Type analyze_binary_operand_types(Token operator, Type left_type, Type right_type, Type* operand_type);
void analyze_compound_operand(Analyzer* analyzer, ASTNode* ast, Type expected, ReferenceType reference);
void analyze_prefix(Analyzer* analyzer, ASTNode* ast, Type expected);
Type analyze_value_binary_types(Analyzer* analyzer, Token operator, Type left, Type right, Type* operand_type);
void validate_prefix_operand_type(Token operator, Type type);

#endif
