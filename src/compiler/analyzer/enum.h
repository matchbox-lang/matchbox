#ifndef ANALYZER_ENUM_H
#define ANALYZER_ENUM_H

#include "compiler/analyzer/analyzer.h"

Type analyze_enum_binary(Analyzer* analyzer, Token operator, Type type, Type* operand_type);
void analyze_enum_value(Analyzer* analyzer, ASTNode* ast);
void register_variants(Scope* scope, const Vector* variants);
Type resolve_enum_type(Analyzer* analyzer, const Vector* variants);
bool resolve_unqualified_variant(Analyzer* analyzer, ASTNode* ast, Token token, ASTNode* symbol);
void resolve_variant(Analyzer* analyzer, ASTNode* ast, Token token, ASTNode* owner);
bool resolve_variant_call(Analyzer* analyzer, ASTNode* ast);

#endif
