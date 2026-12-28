#ifndef ANALYZER_OWNERSHIP_H
#define ANALYZER_OWNERSHIP_H

#include "compiler/analyzer/analyzer.h"
#include "compiler/ast/binding.h"

typedef struct OwnershipState
{
    ASTNode* symbol;
    Vector reference_origins;
    Vector aggregate_references;
    Vector missing_leaves;
    size_t shared_access_count;
    size_t exclusive_access_count;
    BindingState binding_state;
    bool reference_access_active;
    bool moved;
} OwnershipState;

void analyze_ownership_branch(Analyzer* analyzer, Vector* states, ASTNode* branch,
    Type expected_type, Type* type, bool moves_result);
void apply_function_ownership_effects(Analyzer* analyzer, ASTNode* function);
void apply_ownership_states(Analyzer* analyzer, Vector* states);
void capture_ownership_states(Analyzer* analyzer, Vector* states, Scope* scope);
void consume_aggregate_element(Analyzer* analyzer, ASTNode* ast);
bool consume_destructuring_source(Analyzer* analyzer, ASTNode* binding, ASTNode* expression);
void consume_direct_binding_value(Analyzer* analyzer, ASTNode* ast);
void consume_enum_payload(Analyzer* analyzer, ASTNode* subject, ASTNode* binding);
void consume_owned_value(Analyzer* analyzer, ASTNode* ast);
void consume_transferred_value(Analyzer* analyzer, ASTNode* ast);
void copy_ownership_states(Vector* destination, Vector* source);
void free_ownership_states(Vector* states);
void merge_ownership_outcome(Analyzer* analyzer, Vector* merged_states, Vector* states, bool* initialized);
void merge_ownership_states(Analyzer* analyzer, Vector* then_states, Vector* else_states);
void record_function_binding_moves(Analyzer* analyzer, ASTNode* function, Vector* states);
void record_return_initializations(Analyzer* analyzer);
void record_escaping_allocation(Analyzer* analyzer, ASTNode* ast);
void release_references_dead_on_branch(Analyzer* analyzer, Vector* states, ASTNode* branch, ASTNode* binding);
void restore_aggregate_element(ASTNode* ast);
void update_ownership_states(Analyzer* analyzer, Vector* states);
void validate_aggregate_projection(ASTNode* ast);
void validate_global_destructuring_source(Analyzer* analyzer, ASTNode* binding);
void validate_loop_ownership(Analyzer* analyzer, Vector* entry_states, Token token);

#endif
