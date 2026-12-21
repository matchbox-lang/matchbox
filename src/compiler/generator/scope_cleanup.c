#include "compiler/generator/scope_cleanup.h"
#include "compiler/generator/memory.h"
#include "compiler/generator/storage_layout.h"

static void emit_block_cleanup(Compiler* compiler, const BlockCleanup* block)
{
    for (size_t i = block->count; i > 0; i--) {
        ASTNode* binding = get_vector_at(block->nodes, i - 1);

        if (!has_binding_allocation(&compiler->layout, binding)) {
            continue;
        }

        int reg = get_register_position(&compiler->layout, binding);

        emit_free(compiler, reg);
    }
}

void emit_scope_cleanup(Compiler* compiler, const BlockCleanup* limit)
{
    const BlockCleanup* block;

    for (block = compiler->block_cleanup; block != limit; block = block->previous) {
        emit_block_cleanup(compiler, block);
    }
}
