#ifndef AST_CONTROL_FLOW_H
#define AST_CONTROL_FLOW_H

#include "compiler/ast/ast.h"

typedef bool (*VisitReturn)(ASTNode* ast, void* context);

ASTNode* find_node_return(ASTNode* ast);
ASTNode* get_branch_result(ASTNode* branch);
bool visit_node_returns(ASTNode* ast, VisitReturn visit, void* context);

#endif
