#include "compiler/parser/tuple.h"
#include "common/memory.h"
#include "common/vector.h"
#include "compiler/ast/ast.h"
#include "compiler/parser/expression.h"
#include "compiler/parser/type.h"
#include "compiler/parser/variable.h"
#include "compiler/diagnostics.h"

static bool parse_field_modifier(Parser* parser, TupleElement* element)
{
    Token token = parser->current_token;

    if (token.type == TokenKeywordReadonly && !element->readonly) {
        element->readonly = true;

        return true;
    }

    if (token.type != TokenKeywordTransparent) {
        return false;
    }

    if (element->transparent) {
        semantic_error("Duplicate transparent modifier", token);
    }

    element->transparent = true;

    return true;
}

static StringView consume_field_name(Parser* parser)
{
    Token name = parser->current_token;

    consume(parser, TokenIdentifier);
    consume(parser, TokenColon);

    return create_string_view(name.chars, name.length);
}

bool parse_tuple_element_type(Parser* parser, TupleElement* element, bool require_name)
{
    while (parse_field_modifier(parser, element)) {
        advance(parser);
    }

    if (is_end_of_file(parser)) {
        return false;
    }

    element->name = require_name ? consume_field_name(parser) : parse_tuple_field_name(parser);

    bool complete = parse_declared_type(parser, &element->type, &element->reference);

    if (!complete || !element->name.length) {
        return complete;
    }

    complete = parse_default_value(parser, &element->default_value);
    element->owns_default = element->default_value != NULL;

    return complete;
}

StringView parse_tuple_field_name(Parser* parser)
{
    if (parser->current_token.type != TokenIdentifier) {
        return (StringView){0};
    }

    Lexer lexer = parser->lexer;
    Token next = scan_token(&lexer);

    if (next.type != TokenColon) {
        return (StringView){0};
    }

    return consume_field_name(parser);
}

static bool parse_tuple_element(Parser* parser, ASTNode* tuple)
{
    consume(parser, TokenComma);

    bool parenthesized = tuple->tuple.token.type == TokenLparen;

    if (parenthesized && parser->current_token.type == TokenRparen) {
        return true;
    }

    StringView name = parenthesized ? parse_tuple_field_name(parser) : (StringView){0};
    ASTNode* element = parse_expression(parser);

    if (!element) {
        return false;
    }

    append_tuple_element(tuple, element, name);

    return true;
}

ASTNode* parse_tuple_tail(Parser* parser, ASTNode* first, Token token, StringView name)
{
    ASTNode* tuple = create_tuple_node(token, false);
    bool complete = true;

    if (first) {
        append_tuple_element(tuple, first, name);
    }

    while (complete && parser->current_token.type == TokenComma) {
        complete = parse_tuple_element(parser, tuple);
    }

    if (!complete) {
        free_ast_node(tuple);

        return NULL;
    }

    return tuple;
}

static bool parse_next_tuple_element_type(Parser* parser, Vector* elements, Type* type, bool is_block)
{
    if (parser->current_token.type == TokenKeywordStatic) {
        return parse_static_field(parser, type);
    }

    if (!is_block && parser->current_token.type == TokenRparen) {
        return true;
    }

    TupleElement* element = allocate_zeroed_memory(1, sizeof(TupleElement));

    push_vector_item(elements, element);

    return parse_tuple_element_type(parser, element, is_block);
}

static bool finish_tuple_type(Parser* parser, Type* type, Vector* elements, const TupleElement* first, bool complete)
{
    size_t first_count = first != NULL;
    size_t count = first_count + elements->count;
    TupleType* tuple = create_tuple_type(count);

    if (first) {
        tuple->elements[0] = *first;
    }

    size_t transparent_count = first && first->transparent;

    for (size_t i = 0; i < elements->count; i++) {
        tuple->elements[first_count + i] = *(TupleElement*)elements->data[i];
        transparent_count += tuple->elements[first_count + i].transparent;

        free_memory(elements->data[i]);
    }

    free_vector(elements);

    *type = (Type){.kind = TypeTuple, .tuple = tuple};

    if (!complete || is_end_of_file(parser)) {
        return false;
    }

    if (transparent_count > 1) {
        semantic_error("A tuple can have only one transparent field", parser->current_token);
    }

    if (!tuple_field_names_valid(tuple)) {
        semantic_error("Tuple fields must have unique names and cannot mix named and positional fields",
            parser->current_token);
    }

    return true;
}

bool parse_tuple_type_tail(Parser* parser, Type* type, const TupleElement* first)
{
    Vector elements;

    init_vector(&elements);

    bool complete = first || parse_next_tuple_element_type(parser, &elements, type, false);

    while (complete && parser->current_token.type == TokenComma) {
        consume(parser, TokenComma);

        complete = parse_next_tuple_element_type(parser, &elements, type, false);
    }

    if (!finish_tuple_type(parser, type, &elements, first, complete)) {
        return false;
    }

    consume(parser, TokenRparen);

    return true;
}

static bool parse_type_block_field(Parser* parser, Vector* elements, Type* type)
{
    if (is_end_of_file(parser) || !parse_next_tuple_element_type(parser, elements, type, true)) {
        return false;
    }

    consume_statement_separator(parser, TokenRbrace);

    return true;
}

bool parse_type_block(Parser* parser, Type* type)
{
    Vector elements;
    bool complete = true;

    init_vector(&elements);
    consume(parser, TokenLbrace);

    while (complete && parser->current_token.type != TokenRbrace) {
        complete = parse_type_block_field(parser, &elements, type);
    }

    if (!finish_tuple_type(parser, type, &elements, NULL, complete)) {
        return false;
    }

    consume(parser, TokenRbrace);

    return true;
}
