#ifndef ANALYZER_ARRAY_H
#define ANALYZER_ARRAY_H

#include "compiler/analyzer/analyzer.h"

void analyze_array(Analyzer* analyzer, ASTNode* ast);
Type analyze_array_binary_types(Analyzer* analyzer, Token operator, Type left, Type right, Type* operand_type);
void analyze_array_compound_operand(Analyzer* analyzer, ASTNode* ast);
void analyze_array_element(Analyzer* analyzer, ASTNode* element, Type expected, Token token, bool copies_arrays);
void apply_array_annotations(Analyzer* analyzer, ASTNode* array, size_t count);
bool infer_literal_dimensions(ASTNode* binding, ASTNode* initializer);
bool infer_variable_array_count(Analyzer* analyzer, ASTNode* ast);
void resolve_array_dimensions(Analyzer* analyzer, Type* type);

#endif
