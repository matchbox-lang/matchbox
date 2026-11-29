#include "compiler/parser/tuple.h"
#include "common/memory.h"
#include "common/tuple_type.h"
#include "common/vector.h"
#include "compiler/ast/ast.h"
#include "compiler/parser/expression.h"
#include "compiler/parser/function.h"
#include "compiler/parser/type.h"
#include "compiler/diagnostics.h"

typedef struct TupleInitializerScan
{
    Lexer lexer;
    Token token;
    Token previous;
    size_t depth;
    size_t brackets;
    bool has_type;
} TupleInitializerScan;

static bool is_tuple_type_syntax_token(TokenType type)
{
    switch (type) {
        case TokenIdentifier:
        case TokenLparen:
        case TokenRparen:
        case TokenComma:
        case TokenColon:
        case TokenLsquare:
        case TokenRsquare:
        case TokenAmpersand:
        case TokenCircumflex:
            return true;
        default:
            return false;
    }
}

static bool is_tuple_type_token(TokenType type)
{
    if (is_type_token(type)) {
        return true;
    }

    return is_tuple_type_syntax_token(type);
}

static bool scan_tuple_type_token(TupleInitializerScan* scan)
{
    bool valid = is_tuple_type_token(scan->token.type);

    if (!scan->brackets && !valid) {
        return false;
    }

    scan->previous = scan->token;
    scan->brackets += scan->token.type == TokenLsquare;
    scan->brackets -= scan->token.type == TokenRsquare;
    scan->depth += scan->token.type == TokenLparen;
    scan->depth -= scan->token.type == TokenRparen;
    scan->token = scan_token(&scan->lexer);
    bool type_token = is_type_token(scan->previous.type);
    bool element_end = scan->token.type == TokenComma || scan->token.type == TokenRparen;
    bool typed_element = type_token && element_end;
    scan->has_type = scan->has_type || typed_element;

    return true;
}

static bool has_tuple_type_token(const TupleInitializerScan* scan)
{
    bool incomplete = scan->token.type == TokenEof || scan->token.type == TokenIncompleteInput;

    return scan->depth && !incomplete;
}

static bool scan_tuple_type(TupleInitializerScan* scan)
{
    bool valid = true;

    while (valid && has_tuple_type_token(scan)) {
        valid = scan_tuple_type_token(scan);
    }

    return valid;
}

static bool has_tuple_initializer_arguments(const TupleInitializerScan* scan)
{
    if (scan->depth) {
        return scan->has_type;
    }

    bool incomplete = scan->token.type == TokenEof || scan->token.type == TokenIncompleteInput;

    if (incomplete) {
        return scan->has_type;
    }

    bool adjacent = scan->has_type || scan->token.line == scan->previous.line;

    return adjacent && scan->token.type == TokenLparen;
}

bool is_tuple_initializer(Parser* parser)
{
    TupleInitializerScan scan = {
        .lexer = parser->lexer,
        .previous = parser->current_token,
        .depth = 1
    };

    scan.token = scan_token(&scan.lexer);
    bool valid = scan_tuple_type(&scan);

    if (!valid) {
        return false;
    }

    return has_tuple_initializer_arguments(&scan);
}

ASTNode* parse_tuple_field(Parser* parser, ASTNode* source)
{
    ASTNode* ast = create_ast_node(ASTIndex);
    ast->index.array = source;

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

ASTNode* parse_tuple_initializer(Parser* parser)
{
    ASTNode* ast = create_tuple_node(parser->current_token, true);
    ReferenceType reference;

    if (!parse_declared_type(parser, &ast->tuple.type_id, &reference)) {
        free_ast_node(ast);

        return NULL;
    }

    if (is_end_of_file(parser)) {
        free_ast_node(ast);

        return NULL;
    }

    if (!parse_argument_list(parser, &ast->tuple.elements)) {
        free_ast_node(ast);

        return NULL;
    }

    return ast;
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

static bool parse_tuple_element_type(Parser* parser, Vector* elements)
{
    TupleElement* element = allocate_zeroed_memory(1, sizeof(TupleElement));
    element->name = parse_tuple_field_name(parser);

    push_vector_item(elements, element);

    return parse_declared_type(parser, &element->type, &element->reference);
}

static bool parse_next_tuple_element_type(Parser* parser, Vector* elements)
{
    consume(parser, TokenComma);

    if (parser->current_token.type == TokenRparen) {
        return true;
    }

    return parse_tuple_element_type(parser, elements);
}

bool parse_tuple_type(Parser* parser, Type* type)
{
    Vector elements;

    init_vector(&elements);
    consume(parser, TokenLparen);

    bool complete = true;

    if (parser->current_token.type != TokenRparen) {
        complete = parse_tuple_element_type(parser, &elements);
    }

    while (complete && parser->current_token.type == TokenComma) {
        complete = parse_next_tuple_element_type(parser, &elements);
    }

    TupleType* tuple = create_tuple_type(elements.count);

    for (size_t i = 0; i < elements.count; i++) {
        tuple->elements[i] = *(TupleElement*)elements.data[i];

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
