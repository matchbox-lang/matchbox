#ifndef ANALYZER_GLOBAL_ACCESS_H
#define ANALYZER_GLOBAL_ACCESS_H

#include "compiler/analyzer/analyzer.h"

void track_global_argument_accesses(Analyzer* analyzer, ASTNode* call);
void validate_function_global_access(Analyzer* analyzer, ASTNode* call, bool apply_effects);
void validate_global_binding_access(Analyzer* analyzer, ASTNode* origin, ReferenceType type, Token token);

#endif
