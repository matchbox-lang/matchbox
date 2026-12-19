#ifndef ANALYZER_REFERENCE_H
#define ANALYZER_REFERENCE_H

#include "compiler/analyzer/analyzer.h"

void adjust_reference_access_count(ASTNode* origin, ReferenceType reference, int change);
void adjust_reference_origin_counts(const Vector* origins, ReferenceType reference, int change);
void analyze_reference(Analyzer* analyzer, ASTNode* ast);
void consume_exclusive_reference(Analyzer* analyzer, ASTNode* expression);
void establish_reference_access(Analyzer* analyzer, ASTNode* binding, ASTNode* expression);
bool has_value_references(Analyzer* analyzer, ASTNode* ast);
void release_inactive_reference_access(Analyzer* analyzer, Vector* references);
void release_reference_access(Analyzer* analyzer, ASTNode* reference);
void set_call_reference_origins(Analyzer* analyzer, ASTNode* caller, ASTNode* callee);
void set_reference_origins_from_expression(Analyzer* analyzer, ASTNode* destination, ASTNode* expression);
void update_reference_binding(Analyzer* analyzer, ASTNode* ast, ASTNode* symbol, bool initializes_binding);
void validate_argument_accesses(Analyzer* analyzer, ASTNode* caller, ASTNode* callee);
void validate_call_argument_access(Analyzer* analyzer, ASTNode* caller, ASTNode* callee, Token token);
void validate_reference_binding_access(ASTNode* symbol, ReferenceType requested, Token token);
void validate_reference_escape(ASTNode* origin, Token token);

#endif
