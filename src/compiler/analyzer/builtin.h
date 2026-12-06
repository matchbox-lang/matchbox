#ifndef ANALYZER_BUILTIN_H
#define ANALYZER_BUILTIN_H

#include "compiler/analyzer/analyzer.h"

void analyze_builtin_call(Analyzer* analyzer, ASTNode* ast);
void analyze_string_constructor(Analyzer* analyzer, ASTNode* ast);
void analyze_string_interpolation(Analyzer* analyzer, ASTNode* ast);
void resolve_builtin_call(Analyzer* analyzer, ASTNode* ast);
void validate_constant_builtin(Analyzer* analyzer, const Builtin* builtin, Token token);

#endif
