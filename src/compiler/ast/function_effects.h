#ifndef AST_FUNCTION_EFFECTS_H
#define AST_FUNCTION_EFFECTS_H

#include "compiler/ast/ast.h"

struct FunctionEffects
{
    Vector moves;
    Vector aggregate_moves;
    Vector aggregate_references;
    Vector initializations;
    Vector possible_initializations;
    Vector uninitialized_returns;
    bool returns_pooled_string;
    bool returns_owned_string;
};

typedef struct AggregateMoveEffect
{
    ASTNode* symbol;
    size_t leaf_offset;
    bool restores;
} AggregateMoveEffect;

typedef struct AggregateReferenceEffect
{
    ASTNode* symbol;
    Vector references;
    bool changes_references;
} AggregateReferenceEffect;

void add_function_aggregate_move(ASTNode* function, ASTNode* symbol, size_t offset, bool restores);
void clear_function_effects(ASTNode* function);
FunctionEffects* create_function_effects(ASTNode* function);
bool function_returns_pooled_string(const ASTNode* function);
AggregateReferenceEffect* get_aggregate_reference_effect(ASTNode* function, ASTNode* symbol);
void record_function_string_return(ASTNode* function, const ASTNode* expression);

#endif
