#ifndef ANALYZER_AGGREGATE_H
#define ANALYZER_AGGREGATE_H

#include "compiler/analyzer/analyzer.h"

typedef enum MemberAnalysis
{
    MemberAnalyzed,
    MemberCompoundOperand,
    MemberMoved,
    MemberUnanalyzed
} MemberAnalysis;

ValueMember analyze_member_initializer(Analyzer* analyzer, ASTNode* ast, Type expected, ReferenceType reference,
    Token token, MemberAnalysis analysis);
void collect_member_references(Analyzer* analyzer, ASTNode* owner, ASTNode* expression, ValueMember member,
    Token token);
void validate_aggregate_references(Analyzer* analyzer, ASTNode* value, Token token);

#endif
