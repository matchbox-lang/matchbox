#include "compiler/generator/scope_cleanup.h"
#include "compiler/generator/storage_layout.h"
#include "compiler/generator/value_ownership.h"

static void emit_block_cleanup(Compiler* compiler, const BlockCleanup* block)
{
    for (size_t i = block->count; i > 0; i--) {
        ASTNode* binding = get_vector_at(block->nodes, i - 1);

        if (binding->type == ASTBinding && binding->binding.is_static) {
            continue;
        }

        if (!has_binding_allocation(&compiler->layout, binding)) {
            continue;
        }

        emit_binding_cleanup(compiler, binding);
    }
}

void emit_scope_cleanup(Compiler* compiler, const BlockCleanup* limit)
{
    const BlockCleanup* block;

    for (block = compiler->block_cleanup; block != limit; block = block->previous) {
        emit_block_cleanup(compiler, block);
    }
}
