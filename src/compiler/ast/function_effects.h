#ifndef AST_FUNCTION_EFFECTS_H
#define AST_FUNCTION_EFFECTS_H

#include "compiler/ast/ast.h"

struct FunctionEffects
{
    Vector moves;
    Vector tuple_field_changes;
    Vector tuple_references;
    Vector initializations;
    Vector possible_initializations;
    Vector uninitialized_returns;
};

typedef struct TupleMoveEffect
{
    ASTNode* symbol;
    size_t leaf_offset;
    bool restores;
} TupleMoveEffect;

typedef struct TupleReferenceEffect
{
    ASTNode* symbol;
    Vector references;
    bool changes_references;
} TupleReferenceEffect;

void add_function_tuple_move(ASTNode* function, ASTNode* symbol, size_t offset, bool restores);
void clear_function_effects(ASTNode* function);
FunctionEffects* create_function_effects(ASTNode* function);
TupleReferenceEffect* get_tuple_reference_effect(ASTNode* function, ASTNode* symbol);

#endif
