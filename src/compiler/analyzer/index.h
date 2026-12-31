#ifndef ANALYZER_INDEX_H
#define ANALYZER_INDEX_H

#include "compiler/analyzer/analyzer.h"

void analyze_index(Analyzer* analyzer, ASTNode* ast);
void analyze_index_assignment(Analyzer* analyzer, ASTNode* ast);
void analyze_index_member(Analyzer* analyzer, ASTNode* ast, ValueMember element);
bool forward_compound_assignment(Analyzer* analyzer, ASTNode* ast);
bool forward_field(Analyzer* analyzer, ASTNode* ast, Token token);
Type forward_operand(Analyzer* analyzer, ASTNode* ast, Token token, Type expected);
void validate_writable_projection(const ASTNode* ast);

#endif
