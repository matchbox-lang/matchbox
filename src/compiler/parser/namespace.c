#include "compiler/parser/namespace.h"
#include "compiler/diagnostics.h"
#include "compiler/namespace.h"
#include "compiler/token_list.h"
#include <string.h>

static Token parse_namespace(Parser* parser, Vector* names)
{
    Token name = parser->current_token;

    consume(parser, TokenIdentifier);

    while (parser->current_token.type == TokenComma) {
        append_token_name(names, name);
        advance(parser);
        name = parser->current_token;
        consume(parser, TokenIdentifier);
    }

    if (names->count || parser->current_token.type == TokenKeywordFrom) {
        append_token_name(names, name);
        consume(parser, TokenKeywordFrom);
        name = parser->current_token;
        consume(parser, TokenIdentifier);
    }

    while (parser->current_token.type == TokenDot) {
        advance(parser);
        consume(parser, TokenIdentifier);
        name.length += 1 + parser->previous_token.length;
    }

    Token last = parser->previous_token;

    if (name.chars + name.length != last.chars + last.length) {
        semantic_error("Expected a dotted namespace name", last);
    }

    return name;
}

static size_t namespace_prefix(ASTNode* imports, Token token)
{
    size_t length = 0;

    while (imports) {
        Token name = imports->use.name;
        bool matches = strncmp(token.chars, name.chars, name.length) == 0;
        bool longer = matches && name.length > length && token.chars[name.length] == '.';

        length = longer ? name.length : length;
        imports = imports->use.previous;
    }

    return length;
}

void consume_identifier(Parser* parser)
{
    Token token = parser->current_token;

    consume(parser, TokenIdentifier);

    if (parser->current_token.type != TokenDot) {
        return;
    }

    size_t prefix = namespace_prefix(parser->imports, token);

    if (!prefix) {
        return;
    }

    while (parser->current_token.chars < token.chars + prefix) {
        advance(parser);
    }

    consume(parser, TokenDot);
    consume(parser, TokenIdentifier);
    token.length = parser->previous_token.chars + parser->previous_token.length - token.chars;
    parser->previous_token = token;
}

ASTNode* parse_use(Parser* parser)
{
    consume(parser, TokenKeywordUse);

    ASTNode* ast = create_ast_node(ASTUse);
    ast->use.name = parse_namespace(parser, &ast->use.names);
    ast->use.previous = parser->imports;

    load_namespace(parser, ast);
    parser->imports = ast;

    return ast;
}
