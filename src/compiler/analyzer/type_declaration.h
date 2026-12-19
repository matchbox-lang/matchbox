#ifndef ANALYZER_TYPE_DECLARATION_H
#define ANALYZER_TYPE_DECLARATION_H

#include "compiler/analyzer/analyzer.h"

void register_type_declarations(Analyzer* analyzer, Vector* nodes, size_t start);
Type resolve_named_constructor_type(Analyzer* analyzer, ASTNode* ast, bool* arguments_analyzed);
void resolve_named_type(Analyzer* analyzer, Type* type, ReferenceType* reference);
void resolve_type_declaration(Analyzer* analyzer, ASTNode* ast);

#endif
