#include "compiler/parser/tuple.h"
#include "common/memory.h"
#include "common/vector.h"
#include "compiler/ast/ast.h"
#include "compiler/parser/expression.h"
#include "compiler/parser/type.h"
#include "compiler/parser/variable.h"
#include "compiler/diagnostics.h"

bool parse_tuple_element_type(Parser* parser, TupleElement* element)
{
    element->readonly = parser->current_token.type == TokenKeywordReadonly;

    if (element->readonly) {
        consume(parser, TokenKeywordReadonly);
    }

    element->name = parse_tuple_field_name(parser);

    return parse_declared_type(parser, &element->type, &element->reference);
}

ASTNode* parse_tuple_field(Parser* parser, ASTNode* source)
{
    ASTNode* ast = create_ast_node(ASTIndex);
    ast->index.target = source;

    consume(parser, TokenDot);

    ast->index.token = parser->current_token;
    ast->index.field_name = create_string_view(parser->current_token.chars, parser->current_token.length);
    ast->index.index = create_integer_node(parser->current_token, 0, (Type){.kind = TypeUsize});

    if (is_end_of_file(parser)) {
        free_ast_node(ast);

        return NULL;
    }

    consume(parser, TokenIdentifier);

    return ast;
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

    Token name = parser->current_token;

    consume(parser, name.type);
    consume(parser, TokenColon);

    return create_string_view(name.chars, name.length);
}

static bool parse_tuple_element(Parser* parser, ASTNode* tuple)
{
    consume(parser, TokenComma);

    if (parser->current_token.type == TokenRparen) {
        return true;
    }

    StringView name = parse_tuple_field_name(parser);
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

static bool parse_next_tuple_element_type(Parser* parser, Vector* elements, Type* type)
{
    if (parser->current_token.type == TokenKeywordStatic) {
        return parse_static_field(parser, type);
    }

    if (parser->current_token.type == TokenRparen) {
        return true;
    }

    TupleElement* element = allocate_zeroed_memory(1, sizeof(TupleElement));

    push_vector_item(elements, element);

    return parse_tuple_element_type(parser, element);
}

bool parse_tuple_type_tail(Parser* parser, Type* type, const TupleElement* first)
{
    Vector elements;

    init_vector(&elements);

    bool complete = first || parse_next_tuple_element_type(parser, &elements, type);

    while (complete && parser->current_token.type == TokenComma) {
        consume(parser, TokenComma);

        complete = parse_next_tuple_element_type(parser, &elements, type);
    }

    size_t first_count = first != NULL;
    size_t count = first_count + elements.count;
    TupleType* tuple = create_tuple_type(count);

    if (first) {
        tuple->elements[0] = *first;
    }

    for (size_t i = 0; i < elements.count; i++) {
        tuple->elements[first_count + i] = *(TupleElement*)elements.data[i];

        free_memory(elements.data[i]);
    }

    free_vector(&elements);

    *type = (Type){.kind = TypeTuple, .tuple = tuple};

    if (!complete || is_end_of_file(parser)) {
        return false;
    }

    if (!tuple_field_names_valid(tuple)) {
        semantic_error("Tuple fields must have unique names and cannot mix named and positional fields",
            parser->current_token);
    }

    consume(parser, TokenRparen);

    return true;
}
