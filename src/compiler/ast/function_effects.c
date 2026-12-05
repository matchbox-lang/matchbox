#include "compiler/ast/function_effects.h"
#include "common/memory.h"

static void free_tuple_reference_effect(TupleReferenceEffect* effect)
{
    free_vector_items(&effect->references);
    free_memory(effect);
}

static void free_tuple_reference_effects(Vector* effects)
{
    for (size_t i = 0; i < effects->count; i++) {
        free_tuple_reference_effect(effects->data[i]);
    }

    free_vector(effects);
}

void add_function_tuple_move(ASTNode* function, ASTNode* symbol, size_t offset, bool restores)
{
    FunctionEffects* effects = function->function_definition.effects;
    TupleMoveEffect* move = allocate_memory(sizeof(TupleMoveEffect));

    move->symbol = symbol;
    move->leaf_offset = offset;
    move->restores = restores;
    push_vector_item(&effects->tuple_field_changes, move);
}

void clear_function_effects(ASTNode* function)
{
    FunctionEffects* effects = function->function_definition.effects;
    if (!effects) {
        return;
    }

    free_vector(&effects->moves);
    free_vector_items(&effects->tuple_field_changes);
    free_tuple_reference_effects(&effects->tuple_references);
    free_vector(&effects->initializations);
    free_vector(&effects->possible_initializations);
    free_vector(&effects->uninitialized_returns);
    free_memory(effects);

    function->function_definition.effects = NULL;
}

FunctionEffects* create_function_effects(ASTNode* function)
{
    FunctionEffects* effects = allocate_zeroed_memory(1, sizeof(FunctionEffects));
    function->function_definition.effects = effects;

    init_vector(&effects->moves);
    init_vector(&effects->tuple_field_changes);
    init_vector(&effects->tuple_references);
    init_vector(&effects->initializations);
    init_vector(&effects->possible_initializations);
    init_vector(&effects->uninitialized_returns);

    return effects;
}

TupleReferenceEffect* get_tuple_reference_effect(ASTNode* function, ASTNode* symbol)
{
    FunctionEffects* effects = function->function_definition.effects;

    if (!effects) {
        effects = create_function_effects(function);
    }

    Vector* references = &effects->tuple_references;
    size_t index = 0;

    while (index < references->count && ((TupleReferenceEffect*)references->data[index])->symbol != symbol) {
        index++;
    }

    if (index < references->count) {
        return references->data[index];
    }

    TupleReferenceEffect* effect = allocate_zeroed_memory(1, sizeof(TupleReferenceEffect));

    effect->symbol = symbol;
    init_vector(&effect->references);
    push_vector_item(references, effect);

    return effect;
}

