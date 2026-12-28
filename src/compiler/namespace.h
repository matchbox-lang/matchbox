#ifndef NAMESPACE_H
#define NAMESPACE_H

#include "compiler/analyzer/analyzer.h"
#include "compiler/parser/parser.h"

ASTNode* find_import(ASTNode* imports, Token token);
ASTNode* find_standard_declaration(const Analyzer* analyzer, Token module, StringView name);
void load_namespace(Parser* parser, ASTNode* ast);
void register_import(Analyzer* analyzer, ASTNode* ast);

#endif
