#include "compiler/token_list.h"
#include "common/memory.h"

void append_token_name(Vector* names, Token token)
{
    Token* name = allocate_memory(sizeof(Token));
    *name = token;

    push_vector_item(names, name);
}

size_t find_token_name(Vector* names, Token token)
{
    size_t index = 0;

    while (index < names->count && !token_texts_equal(names->data[index], &token)) {
        index++;
    }

    return index;
}
