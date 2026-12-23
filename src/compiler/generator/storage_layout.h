#ifndef GENERATOR_STORAGE_LAYOUT_H
#define GENERATOR_STORAGE_LAYOUT_H

#include "common/table.h"
#include "common/vector.h"

typedef struct ASTNode ASTNode;

typedef enum OwnedMembers
{
    OwnedMembersArrays,
    OwnedMembersConcatenated,
    OwnedMembersNone
} OwnedMembers;

typedef struct StorageLayout
{
    Table symbols;
    Vector globals;
} StorageLayout;

void assign_global_position(StorageLayout* layout, ASTNode* node, size_t* position);
size_t assign_parameter_positions(StorageLayout* layout, const Vector* parameters);
size_t count_node_slots(const Vector* nodes);
void free_storage_layout(StorageLayout* layout);
OwnedMembers get_binding_owned_members(const StorageLayout* layout, const ASTNode* symbol);
OwnedMembers get_function_result_owned_members(const StorageLayout* layout, const ASTNode* function);
int get_global_position(const StorageLayout* layout, const ASTNode* symbol);
size_t get_node_slot_count(const ASTNode* ast);
int get_register_position(const StorageLayout* layout, const ASTNode* symbol);
_Noreturn void global_index_overflow_error(void);
bool has_binding_allocation(const StorageLayout* layout, const ASTNode* symbol);
void init_storage_layout(StorageLayout* layout);
void set_binding_allocation(StorageLayout* layout, const ASTNode* symbol, bool allocation);
void set_binding_owned_members(StorageLayout* layout, const ASTNode* symbol, OwnedMembers members);
void set_function_result_owned_members(StorageLayout* layout, const ASTNode* function, OwnedMembers members);
void set_register_position(StorageLayout* layout, const ASTNode* symbol, int position);

#endif
