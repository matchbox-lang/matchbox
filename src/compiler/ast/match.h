#ifndef AST_MATCH_H
#define AST_MATCH_H

#include "compiler/ast/ast.h"

typedef struct MatchArm
{
    ASTNode* pattern;
    ASTNode* binding;
    ASTNode* guard;
    Token guard_token;
    ASTNode* branch;
} MatchArm;

MatchArm* create_match_arm(ASTNode* ast);
ASTNode* finish_conditional_match(ASTNode* ast, ASTNode* then_branch, ASTNode* fallback);
void free_match_arm(MatchArm* arm);
void free_match_arms(Vector* arms);
bool is_literal_match_pattern(ASTNode* pattern);
bool is_match_alternative(ASTNode* pattern);
bool is_simple_match_value(const ASTNode* ast);
bool match_binds_payload(const MatchArm* arm);
bool match_has_wildcard(ASTNode* ast);

#endif
