#ifndef ANALYZER_VARIABLE_H
#define ANALYZER_VARIABLE_H

#include "compiler/analyzer/analyzer.h"

void analyze_assignment(Analyzer* analyzer, ASTNode* ast);
void analyze_binding(Analyzer* analyzer, ASTNode* ast);
void analyze_identifier(Analyzer* analyzer, ASTNode* ast, Type expected);
ASTNode* find_symbol(Analyzer* analyzer, Token token);
ValueMember resolve_destructuring_target(Analyzer* analyzer, size_t index, ASTNode* value);
void resolve_type_member(Analyzer* analyzer, ASTNode* ast, Type expected);
void validate_constant_binding(Analyzer* analyzer, ASTNode* symbol, Token token);
void validate_constant_mutation(ASTNode* symbol, ReferenceType type, Token token);
void validate_constant_reference(Analyzer* analyzer, ASTNode* symbol, Token token);

#endif
