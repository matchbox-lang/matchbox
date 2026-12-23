#ifndef ANALYZER_VARIABLE_H
#define ANALYZER_VARIABLE_H

#include "common/string_view.h"
#include "compiler/analyzer/analyzer.h"

void analyze_assignment(Analyzer* analyzer, ASTNode* ast);
void analyze_binding(Analyzer* analyzer, ASTNode* ast);
void analyze_identifier(Analyzer* analyzer, ASTNode* ast);
ASTNode* find_symbol(Analyzer* analyzer, StringView id);
void resolve_static_field(Analyzer* analyzer, ASTNode* ast);
void validate_constant_binding(Analyzer* analyzer, ASTNode* symbol, Token token);
void validate_constant_mutation(ASTNode* symbol, ReferenceType type, Token token);
void validate_constant_reference(Analyzer* analyzer, ASTNode* symbol, Token token);

#endif
