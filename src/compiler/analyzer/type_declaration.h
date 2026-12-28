#ifndef ANALYZER_TYPE_DECLARATION_H
#define ANALYZER_TYPE_DECLARATION_H

#include "compiler/analyzer/analyzer.h"

bool matches_variant_type(Analyzer* analyzer, ASTNode* owner, Type actual);
void register_type_declarations(Analyzer* analyzer, Vector* nodes, size_t start);
Type resolve_named_constructor_type(Analyzer* analyzer, ASTNode* ast, bool* arguments_analyzed);
void resolve_named_type(Analyzer* analyzer, Type* type, ReferenceType* reference);
void resolve_type_declaration(Analyzer* analyzer, ASTNode* ast);
ASTNode* resolve_type_set(Analyzer* analyzer, Token name);
Type specialize_variant(Analyzer* analyzer, ASTNode* ast, ASTNode* owner, Type pattern, Type expected, Token token,
    bool* analyzed);
bool type_set_contains(const Vector* members, Type type);

#endif
