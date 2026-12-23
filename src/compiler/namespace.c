#include "compiler/namespace.h"
#include "common/io.h"
#include "common/memory.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"
#include "compiler/token_list.h"
#include "config.h"
#include <string.h>

static char* read_namespace(const char* path, Token name)
{
    size_t prefix = path ? strlen(path) : 0;

    while (prefix && path[prefix - 1] != '/' && path[prefix - 1] != '\\') {
        prefix--;
    }

    char* filename = allocate_memory(prefix + name.length + sizeof(PROGRAM_FILE_EXTENSION));

    if (prefix) {
        memcpy(filename, path, prefix);
    }

    for (size_t i = 0; i < name.length; i++) {
        filename[prefix + i] = name.chars[i] == '.' ? '/' : name.chars[i];
    }

    memcpy(filename + prefix + name.length, PROGRAM_FILE_EXTENSION, sizeof(PROGRAM_FILE_EXTENSION));
    char* source = read_file_contents(filename);

    free_memory(filename);

    if (!source) {
        semantic_token_error("Unresolved namespace ", name);
    }

    return source;
}

static bool matches_namespace(ASTNode* ast, Token name)
{
    return token_texts_equal(&ast->use.name, &name);
}

static ASTNode* loaded_file(ASTNode* file, Token name)
{
    while (file && !matches_namespace(file, name)) {
        file = file->use.previous_file;
    }

    return file ? file->use.file : NULL;
}

static bool selected(Vector* names, StringView id)
{
    Token token = {.chars = id.chars, .length = id.length};
    size_t index = find_token_name(names, token);

    return index < names->count;
}

static ASTNode* exported_symbol(Scope* scope, StringView id)
{
    ASTNode* symbol = get_local_symbol(scope, id);

    if (!symbol) {
        return NULL;
    }

    if (symbol->type == ASTBinding) {
        return symbol->binding.is_private ? NULL : symbol;
    }

    if (symbol->type == ASTTypeDeclaration) {
        return symbol->type_declaration.is_private ? NULL : symbol;
    }

    if (symbol->type != ASTFunctionDefinition) {
        return NULL;
    }

    while (symbol && symbol->function_definition.is_private) {
        symbol = symbol->function_definition.next_overload;
    }

    return symbol;
}

static void validate_import(Scope* scope, Token* name)
{
    StringView id = create_string_view(name->chars, name->length);

    if (!exported_symbol(scope, id)) {
        semantic_token_error("Unknown or private declaration ", *name);
    }
}

static ASTNode* import_candidate(ASTNode* item, Token prefix, StringView id, bool selective)
{
    if (prefix.length && !matches_namespace(item, prefix)) {
        return NULL;
    }

    Vector* names = &item->use.names;

    if (selective ? !selected(names, id) : names->count != 0) {
        return NULL;
    }

    return exported_symbol(item->use.file->compound.scope, id);
}

static ASTNode* merge_import(ASTNode* result, ASTNode* symbol, Token token)
{
    if (result && symbol && result != symbol) {
        semantic_token_error("Ambiguous import ", token);
    }

    return symbol ? symbol : result;
}

static ASTNode* lookup_import(ASTNode* imports, Token token, Token prefix, StringView id, bool selective)
{
    ASTNode* result = NULL;

    for (ASTNode* item = imports; item; item = item->use.previous) {
        ASTNode* symbol = import_candidate(item, prefix, id, selective);
        result = merge_import(result, symbol, token);
    }

    return result;
}

ASTNode* find_import(ASTNode* imports, Token token)
{
    if (!imports) {
        return NULL;
    }

    size_t start = token.length;

    while (start && token.chars[start - 1] != '.') {
        start--;
    }

    Token prefix = token;
    prefix.length = start ? start - 1 : 0;
    StringView id = create_string_view(token.chars + start, token.length - start);
    ASTNode* symbol = lookup_import(imports, token, prefix, id, true);

    if (!symbol) {
        symbol = lookup_import(imports, token, prefix, id, false);
    }

    if (!symbol && start) {
        semantic_token_error("Declaration not imported: ", token);
    }

    return symbol;
}

void load_namespace(Parser* parser, ASTNode* ast)
{
    Token name = ast->use.name;
    Parser* parent = parser;

    while (parent->file && !matches_namespace(parent->file, name)) {
        parent = parent->parent;
    }

    if (parent->file) {
        semantic_token_error("Circular import of ", name);
    }

    ast->use.file = loaded_file(parser->files, name);

    if (ast->use.file) {
        return;
    }

    ast->use.source = read_namespace(parser->path, name);
    Scope* scope = create_scope(NULL);
    ast->use.file = create_compound_node(scope);
    Parser child = {.top_level = ast->use.file, .path = parser->path, .parent = parser, .file = ast};
    child.files = parser->files;

    if (!parse(&child, ast->use.source)) {
        unexpected_end_of_input_error(child.current_token);
    }

    ast->use.previous_file = child.files;
    parser->files = ast;
}

void register_import(Analyzer* analyzer, ASTNode* ast)
{
    Vector* names = &ast->use.names;

    for (size_t i = 0; i < names->count; i++) {
        validate_import(ast->use.file->compound.scope, names->data[i]);
    }

    analyzer->current_scope->imports = ast;

    if (ast->use.source) {
        analyzer->files = ast;
    }
}
