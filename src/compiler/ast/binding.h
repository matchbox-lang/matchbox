#ifndef AST_BINDING_H
#define AST_BINDING_H

#include "common/vector.h"
#include <stdbool.h>

typedef struct ASTNode ASTNode;

typedef enum BindingType
{
    BindingMutable,
    BindingFixed,
    BindingReadonly,
    BindingConstant
} BindingType;

typedef enum BindingState
{
    BindingUninitialized,
    BindingPossiblyInitialized,
    BindingInitialized
} BindingState;

void copy_missing_leaves(Vector* destination, const Vector* source);
BindingState get_binding_state(const ASTNode* ast);
Vector* get_missing_leaves(ASTNode* binding);
bool has_no_value_reads(ASTNode* ast);
bool has_only_non_escaping_member_reads(const ASTNode* binding);
void initialize_variable(ASTNode* ast);
bool is_initialized(const ASTNode* ast);
bool is_moved(ASTNode* symbol);
void mark_address_taken(ASTNode* symbol);
void mark_leaves_missing(ASTNode* binding, size_t start, size_t leaves);
void mark_leaves_present(ASTNode* binding, size_t start, size_t leaves);
void merge_missing_leaves(Vector* destination, const Vector* source);
bool missing_leaves_include(const Vector* destination, const Vector* source);
bool missing_leaves_overlap(const Vector* missing, size_t start, size_t leaves);
bool requires_variable_initializer(const ASTNode* ast);
void set_moved_state(ASTNode* symbol, bool moved);
void track_non_escaping_member_read(ASTNode* symbol);
void track_variable_read(ASTNode* symbol);

#endif
