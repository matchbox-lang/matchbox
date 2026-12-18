#ifndef ANALYZER_CONSTRUCTOR_H
#define ANALYZER_CONSTRUCTOR_H

#include "compiler/analyzer/analyzer.h"

void analyze_constructor_call(Analyzer* analyzer, ASTNode* ast);
void analyze_type_constructor(Analyzer* analyzer, ASTNode* ast, Type destination);
void infer_constructor_literal(ASTNode* ast, Type destination);

#endif
