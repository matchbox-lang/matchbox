#include "compiler/namespace.h"
#include "common/io.h"
#include "common/memory.h"
#include "common/path.h"
#include "compiler/ast/predicate.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"
#include "compiler/token_list.h"
#include "config.h"
#include <errno.h>
#include <string.h>

static char* namespace_path(const char* directory, size_t length, Token name)
{
    char* filename = allocate_memory(length + 1 + name.length + sizeof(PROGRAM_FILE_EXTENSION));

    if (length) {
        memcpy(filename, directory, length);
    }

    bool separator = length && !path_is_separator(filename[length - 1]);

    if (separator) {
        filename[length++] = '/';
    }

    for (size_t i = 0; i < name.length; i++) {
        filename[length + i] = name.chars[i] == '.' ? '/' : name.chars[i];
    }

    memcpy(filename + length + name.length, PROGRAM_FILE_EXTENSION, sizeof(PROGRAM_FILE_EXTENSION));

    return filename;
}

static bool matches_namespace(ASTNode* ast, Token name)
{
    return token_texts_equal(&ast->use.name, &name);
}

static bool matches_path(ASTNode* file, const char* path)
{
    return strcmp(file->use.path, path) == 0;
}

static ASTNode* loaded_file(Parser* parser, Token name, char* path)
{
    Parser* parent = parser;

    while (parent->file && !matches_path(parent->file, path)) {
        parent = parent->parent;
    }

    if (parent->file) {
        free_memory(path);
        semantic_token_error("Circular import of ", name);
    }

    ASTNode* file = parser->files;

    while (file && !matches_path(file, path)) {
        file = file->use.previous_file;
    }

    return file ? file->use.file : NULL;
}

static bool load_file(Parser* parser, ASTNode* ast, char* path)
{
    ast->use.file = loaded_file(parser, ast->use.name, path);

    if (ast->use.file) {
        free_memory(path);

        return true;
    }

    errno = 0;
    ast->use.source = read_file_contents(path);
    bool missing = errno == ENOENT;

    if (ast->use.source) {
        ast->use.path = path;

        return true;
    }

    free_memory(path);

    if (!missing) {
        semantic_token_error("Could not read namespace ", ast->use.name);
    }

    return false;
}

static void read_namespace(Parser* parser, ASTNode* ast)
{
    Token name = ast->use.name;
    size_t length = directory_length(parser->path);
    char* path = namespace_path(parser->path, length, name);

    if (load_file(parser, ast, path)) {
        return;
    }

    const char* std_path = standard_library_path();

    if (!std_path) {
        semantic_token_error("Unresolved namespace ", name);
    }

    length = strlen(std_path);
    path = namespace_path(std_path, length, name);

    if (!load_file(parser, ast, path)) {
        semantic_token_error("Unresolved namespace ", name);
    }

    ast->use.stdlib = true;
}

static bool selected(Vector* names, StringView id)
{
    Token token = {.chars = id.chars, .length = id.length};
    size_t index = find_token_name(names, token);

    return index < names->count;
}

static ASTNode* exported_symbol(ASTNode* symbol)
{
    if (!symbol) {
        return NULL;
    }

    if (symbol->type == ASTBinding) {
        return symbol->binding.is_private ? NULL : symbol;
    }

    if (is_type_declaration(symbol)) {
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

    ASTNode* symbol = get_local_symbol(scope, id);

    if (!exported_symbol(symbol)) {
        semantic_token_error("Unknown or private declaration ", *name);
    }
}

static ASTNode* merge_import(ASTNode* result, ASTNode* symbol, Token token)
{
    if (result && symbol && result != symbol) {
        semantic_token_error("Ambiguous import ", token);
    }

    return symbol ? symbol : result;
}

static bool imports_variant(Vector* names, ASTNode* variant)
{
    ASTNode* owner = variant->enum_variant.owner;

    if (owner->type_declaration.is_private) {
        return false;
    }

    if (!names->count) {
        return true;
    }

    size_t index = find_token_name(names, owner->type_declaration.token);

    return index < names->count;
}

static ASTNode* imported_variant(Vector* names, ASTNode* variant, Token token)
{
    ASTNode* result = NULL;

    while (variant) {
        bool visible = imports_variant(names, variant);
        ASTNode* candidate = visible ? variant : NULL;
        result = merge_import(result, candidate, token);
        variant = variant->enum_variant.previous;
    }

    return result;
}

static ASTNode* import_candidate(ASTNode* item, Token prefix, StringView id, bool selective, Token token)
{
    if (prefix.length && !matches_namespace(item, prefix)) {
        return NULL;
    }

    Vector* names = &item->use.names;

    if (selective != (names->count != 0)) {
        return NULL;
    }

    Scope* scope = item->use.file->compound.scope;
    ASTNode* symbol = get_local_symbol(scope, id);

    if (symbol && symbol->type == ASTEnumVariant) {
        return imported_variant(names, symbol, token);
    }

    if (selective && !selected(names, id)) {
        return NULL;
    }

    return exported_symbol(symbol);
}

static ASTNode* lookup_import(ASTNode* imports, Token token, Token prefix, StringView id, bool selective)
{
    ASTNode* result = NULL;

    for (ASTNode* item = imports; item; item = item->use.previous) {
        ASTNode* symbol = import_candidate(item, prefix, id, selective, token);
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

ASTNode* find_standard_declaration(const Analyzer* analyzer, Token module, StringView name)
{
    ASTNode* file = analyzer->files;

    while (file && (!file->use.stdlib || !matches_namespace(file, module))) {
        file = file->use.previous_file;
    }

    if (!file) {
        return NULL;
    }

    return get_local_symbol(file->use.file->compound.scope, name);
}

void load_namespace(Parser* parser, ASTNode* ast)
{
    read_namespace(parser, ast);

    if (ast->use.file) {
        return;
    }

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
