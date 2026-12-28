#ifndef ANALYZER_ENUM_H
#define ANALYZER_ENUM_H

#include "compiler/analyzer/analyzer.h"
#include "compiler/ast/match.h"

Type analyze_enum_binary(Analyzer* analyzer, Token operator, Type type, Type* operand_type);
void analyze_enum_value(Analyzer* analyzer, ASTNode* ast, bool analyzed);
void prepare_enum_pattern(Analyzer* analyzer, ASTNode* ast, MatchArm* arm);
void register_variants(Scope* scope, const Vector* variants);
bool resolve_enum_owner(Analyzer* analyzer, ASTNode* owner);
Type resolve_enum_type(Analyzer* analyzer, const Vector* variants);
bool resolve_unqualified_variant(Analyzer* analyzer, ASTNode* ast, ASTNode* symbol, Type expected);
void resolve_variant(Analyzer* analyzer, ASTNode* ast, Token token, ASTNode* owner, Type expected);
bool resolve_variant_call(Analyzer* analyzer, ASTNode* ast);

#endif
