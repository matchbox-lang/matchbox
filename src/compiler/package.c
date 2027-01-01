#include "compiler/package.h"
#include "common/memory.h"
#include "common/tuple_type.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/validation.h"
#include "compiler/generator/constant.h"
#include "compiler/generator/tuple.h"
#include "compiler/parser/expression.h"
#include "compiler/parser/tuple.h"
#include "compiler/compiler.h"
#include "compiler/diagnostics.h"
#include "config.h"

#define MIN_STACK_SIZE 1024u
#define MAX_STACK_SIZE (1u << 30)

typedef struct PackageParser
{
    Parser* parser;
    Token stack_size;
} PackageParser;

static const char package_schema[] =
    "type Build = (stack_size: usize = 16384)\n"
    "type Package = (name: string, version: string = \"0.1.0\", license: string = \"\", build: Build = Build())";

static ASTNode* parse_package_tuple(PackageParser* context, const TupleType* schema);

static Type resolve_package_schema(Compiler* compiler)
{
    parse(&compiler->parser, package_schema);
    analyze(&compiler->analyzer, 0, false);

    Vector* declarations = &compiler->ast->compound.statements;
    ASTNode* package = declarations->data[declarations->count - 1];

    return package->type_declaration.type_id;
}

static size_t parse_field_index(Parser* parser, const TupleType* schema, ASTNode** fields)
{
    Token token = parser->current_token;
    StringView name = parse_tuple_field_name(parser);

    if (!name.length) {
        semantic_error("Package fields must be named", token);
    }

    size_t index = find_tuple_field(schema, name);

    if (index == schema->count) {
        semantic_token_error("Unknown package field ", token);
    }

    if (fields[index]) {
        semantic_token_error("Duplicate package field ", token);
    }

    return index;
}

static void parse_field(PackageParser* context, const TupleType* schema, ASTNode** fields)
{
    Parser* parser = context->parser;
    size_t index = parse_field_index(parser, schema, fields);
    TupleElement field = schema->elements[index];
    Type type = get_type_representation(field.type);
    StringView stack_size = create_string_view("stack_size", sizeof("stack_size") - 1);

    if (string_views_equal(field.name, stack_size)) {
        context->stack_size = parser->current_token;
    }

    if (type.kind == TypeTuple) {
        fields[index] = parse_package_tuple(context, type.tuple);
    } else {
        fields[index] = parse_expression(parser);
    }

    if (!fields[index]) {
        unexpected_end_of_input_error(parser->current_token);
    }

    if (parser->current_token.type != TokenRparen) {
        consume(parser, TokenComma);
    }
}

static void append_field(ASTNode* tuple, TupleElement field, ASTNode* value)
{
    if (!value && !field.default_value) {
        Token token = tuple->tuple.token;
        int length = (int)field.name.length;

        fatal_source_error(token.line, token.column, "Missing required package field '%.*s'", length, field.name.chars);
    }

    append_tuple_element(tuple, value, field.name);
}

static ASTNode* parse_package_tuple(PackageParser* context, const TupleType* schema)
{
    Parser* parser = context->parser;
    Token token = parser->current_token;

    consume(parser, TokenLparen);

    ASTNode** fields = allocate_zeroed_memory(schema->count, sizeof(ASTNode*));

    while (parser->current_token.type != TokenRparen) {
        parse_field(context, schema, fields);
    }

    consume(parser, TokenRparen);

    ASTNode* tuple = create_tuple_node(token, false);

    for (size_t i = 0; i < schema->count; i++) {
        append_field(tuple, schema->elements[i], fields[i]);
    }

    free_memory(fields);

    return tuple;
}

static size_t stack_size_offset(Type package)
{
    Type schema = get_type_representation(package);
    StringView build = create_string_view("build", sizeof("build") - 1);
    StringView stack_size = create_string_view("stack_size", sizeof("stack_size") - 1);
    size_t index = find_tuple_field(schema.tuple, build);
    Type settings = get_type_representation(schema.tuple->elements[index].type);
    size_t field = find_tuple_field(settings.tuple, stack_size);
    size_t offset = get_tuple_element_offset(schema.tuple, index);
    offset += get_tuple_element_offset(settings.tuple, field);

    return offset;
}

static size_t evaluate_stack_size(Compiler* compiler, ASTNode* tuple, Type package)
{
    Token token = tuple->tuple.token;
    token.type = TokenKeywordConst;
    ASTNode* constant = create_prefix_node(token, tuple);

    apply_declared_type(tuple, package, RefNone);
    analyze_node(&compiler->analyzer, constant);
    validate_constant_expression(constant);
    evaluate_constant_expression(compiler, constant);

    size_t offset = stack_size_offset(package);
    size_t position = constant->prefix.constant_position + offset;
    Value size = compiler->module->constants.data[position];

    return AS_UNSIGNED(size);
}

size_t analyze_package(const char* source)
{
    ModuleObject* module = create_module_object();
    Compiler compiler;
    Parser* parser = &compiler.parser;

    init_compiler(&compiler, module);

    Type package = resolve_package_schema(&compiler);
    Type schema = get_type_representation(package);

    init_lexer(&parser->lexer, source);
    advance(parser);

    PackageParser context = {.parser = parser, .stack_size = parser->current_token};
    ASTNode* tuple = parse_package_tuple(&context, schema.tuple);

    if (parser->current_token.type != TokenEof) {
        semantic_error("Expected exactly one tuple in " PROGRAM_PACKAGE_FILE, parser->current_token);
    }

    size_t bytes = evaluate_stack_size(&compiler, tuple, package);

    if (bytes > MAX_STACK_SIZE) {
        semantic_error("Stack size cannot exceed 1 GiB (1073741824 bytes)", context.stack_size);
    }

    if (bytes < MIN_STACK_SIZE) {
        semantic_error("Stack size must be at least 1 KiB (1024 bytes)", context.stack_size);
    }

    return bytes;
}
