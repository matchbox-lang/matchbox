#ifndef ANALYZER_TUPLE_REFERENCE_H
#define ANALYZER_TUPLE_REFERENCE_H

#include "compiler/analyzer/analyzer.h"

typedef struct TupleReference
{
    ASTNode* origin;
    ReferenceType reference;
    size_t leaf_offset;
    size_t origin_leaf_offset;
} TupleReference;

void add_tuple_reference(Analyzer* analyzer, ASTNode* ast, TupleReference access);
void clear_tuple_references(Analyzer* analyzer, ASTNode* ast);
void copy_tuple_reference_vector(Vector* destination, const Vector* source);
void copy_tuple_references(Analyzer* analyzer, ASTNode* destination, ASTNode* source, size_t start, size_t offset,
    size_t leaves);
void discard_transient_tuple_references(Analyzer* analyzer);
void free_tuple_reference_states(Analyzer* analyzer);
void free_tuple_reference_vector(Vector* references);
const Vector* get_tuple_references(Analyzer* analyzer, ASTNode* ast);
void merge_tuple_reference_vectors(Vector* destination, const Vector* source);
void remove_tuple_references(Analyzer* analyzer, ASTNode* ast, size_t start, size_t leaves);
void set_tuple_reference_vector(Analyzer* analyzer, ASTNode* ast, const Vector* source);
bool tuple_reference_in_range(const TupleReference* access, size_t start, size_t leaves);
bool tuple_reference_vector_includes(const Vector* references, const Vector* subset);
bool tuple_reference_vectors_equal(const Vector* left, const Vector* right);

#endif
