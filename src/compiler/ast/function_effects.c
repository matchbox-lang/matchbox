#include "compiler/ast/function_effects.h"
#include "common/memory.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"

static void free_aggregate_reference_effect(AggregateReferenceEffect* effect)
{
    free_vector_items(&effect->references);
    free_memory(effect);
}

static void free_aggregate_reference_effects(Vector* effects)
{
    for (size_t i = 0; i < effects->count; i++) {
        free_aggregate_reference_effect(effects->data[i]);
    }

    free_vector(effects);
}

void add_function_aggregate_move(ASTNode* function, ASTNode* symbol, size_t offset, bool restores)
{
    FunctionEffects* effects = function->function_definition.effects;
    AggregateMoveEffect* move = allocate_memory(sizeof(AggregateMoveEffect));

    move->symbol = symbol;
    move->leaf_offset = offset;
    move->restores = restores;
    push_vector_item(&effects->aggregate_moves, move);
}

void clear_function_effects(ASTNode* function)
{
    FunctionEffects* effects = function->function_definition.effects;
    if (!effects) {
        return;
    }

    free_vector(&effects->moves);
    free_vector_items(&effects->aggregate_moves);
    free_aggregate_reference_effects(&effects->aggregate_references);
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
    init_vector(&effects->aggregate_moves);
    init_vector(&effects->aggregate_references);
    init_vector(&effects->initializations);
    init_vector(&effects->possible_initializations);
    init_vector(&effects->uninitialized_returns);

    return effects;
}

bool function_returns_pooled_string(const ASTNode* function)
{
    const FunctionEffects* effects = function->function_definition.effects;

    return effects && effects->returns_pooled_string && !effects->returns_owned_string;
}

AggregateReferenceEffect* get_aggregate_reference_effect(ASTNode* function, ASTNode* symbol)
{
    FunctionEffects* effects = function->function_definition.effects;

    if (!effects) {
        effects = create_function_effects(function);
    }

    Vector* references = &effects->aggregate_references;
    size_t index = 0;

    while (index < references->count && ((AggregateReferenceEffect*)references->data[index])->symbol != symbol) {
        index++;
    }

    if (index < references->count) {
        return references->data[index];
    }

    AggregateReferenceEffect* effect = allocate_zeroed_memory(1, sizeof(AggregateReferenceEffect));

    effect->symbol = symbol;
    init_vector(&effect->references);
    push_vector_item(references, effect);

    return effect;
}

void record_function_string_return(ASTNode* function, const ASTNode* expression)
{
    Type type = get_node_representation(expression);

    if (type.kind != TypeString || get_reference_type(expression) != RefNone) {
        return;
    }

    FunctionEffects* effects = function->function_definition.effects;

    if (!effects) {
        effects = create_function_effects(function);
    }

    if (expression->type == ASTString) {
        effects->returns_pooled_string = true;
    } else {
        effects->returns_owned_string = true;
    }
}

