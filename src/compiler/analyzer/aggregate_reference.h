#ifndef ANALYZER_AGGREGATE_REFERENCE_H
#define ANALYZER_AGGREGATE_REFERENCE_H

#include "compiler/analyzer/analyzer.h"

typedef struct AggregateReference
{
    ASTNode* origin;
    ReferenceType reference;
    size_t leaf_offset;
    size_t origin_leaf_offset;
} AggregateReference;

void activate_aggregate_region_access(Analyzer* analyzer, ASTNode* binding, size_t start, size_t leaves);
void activate_merged_aggregate_access(Analyzer* analyzer, ASTNode* binding);
void add_aggregate_reference(Analyzer* analyzer, ASTNode* ast, AggregateReference access);
bool aggregate_reference_in_range(const AggregateReference* access, size_t start, size_t leaves);
bool aggregate_reference_vector_includes(const Vector* references, const Vector* subset);
bool aggregate_reference_vectors_equal(const Vector* left, const Vector* right);
void clear_aggregate_references(Analyzer* analyzer, ASTNode* ast);
void copy_aggregate_reference_vector(Vector* destination, const Vector* source);
void copy_aggregate_references(Analyzer* analyzer, ASTNode* destination, ASTNode* source, size_t start, size_t offset,
    size_t leaves);
void copy_array_item_references(Analyzer* analyzer, ASTNode* destination, ASTNode* source, size_t leaves);
void discard_transient_aggregate_references(Analyzer* analyzer);
void free_aggregate_reference_states(Analyzer* analyzer);
void free_aggregate_reference_vector(Vector* references);
const Vector* get_aggregate_references(Analyzer* analyzer, ASTNode* ast);
void initialize_aggregate_parameter(Analyzer* analyzer, ASTNode* parameter, Type type, size_t offset);
void merge_aggregate_reference_vectors(Vector* destination, const Vector* source);
void release_aggregate_access(Analyzer* analyzer, ASTNode* binding);
void remove_aggregate_references(Analyzer* analyzer, ASTNode* ast, size_t start, size_t leaves);
void set_aggregate_binding_references(Analyzer* analyzer, ASTNode* binding, ASTNode* expression);
void set_aggregate_call_references(Analyzer* analyzer, ASTNode* caller, ASTNode* callee);
void set_aggregate_reference_vector(Analyzer* analyzer, ASTNode* ast, const Vector* source);
void track_aggregate_return(Analyzer* analyzer, ASTNode* ast);

#endif
