#include "compiler/parser/array.h"
#include "common/array_type.h"
#include "common/memory.h"
#include "common/vector.h"
#include "compiler/ast/ast.h"
#include "compiler/parser/expression.h"
#include "compiler/parser/function.h"

static bool parse_dimension(Parser* parser, Vector* dimensions)
{
    consume(parser, TokenLsquare);

    if (parser->current_token.type == TokenRsquare) {
        push_vector_item(dimensions, NULL);
        consume(parser, TokenRsquare);

        return true;
    }

    ASTNode* count = parse_expression(parser);

    if (!count) {
        return false;
    }

    push_vector_item(dimensions, count);

    if (is_end_of_file(parser)) {
        return false;
    }

    consume(parser, TokenRsquare);

    return true;
}

static bool parse_array_initializer_value(Parser* parser, ASTNode* ast)
{
    if (!parse_dimensions(parser, &ast->array.type_id)) {
        return false;
    }

    if (is_end_of_file(parser)) {
        return false;
    }

    return parse_argument_list(parser, &ast->array.elements);
}

static ASTNode* parse_array_element(Parser* parser, ASTNode* ast)
{
    ASTNode* element = parse_expression(parser);

    if (!element) {
        return NULL;
    }

    push_vector_item(&ast->array.elements, element);

    if (parser->current_token.type == TokenComma) {
        consume(parser, TokenComma);

        return ast;
    }

    if (parser->current_token.type != TokenRsquare && !is_end_of_file(parser)) {
        expected_tokens_error(TokenComma, TokenRsquare, parser->current_token);
    }

    return ast;
}

static bool parse_array_elements(Parser* parser, ASTNode* ast)
{
    ASTNode* result = ast;

    while (result && parser->current_token.type != TokenRsquare && !is_end_of_file(parser)) {
        result = parse_array_element(parser, ast);
    }

    return result && !is_end_of_file(parser);
}

static ASTNode* parse_slice(Parser* parser, ASTNode* index)
{
    ASTNode* slice = create_slice_node(index->index.token, index->index.target, index->index.index);

    index->index.target = NULL;
    index->index.index = NULL;

    free_ast_node(index);
    consume(parser, TokenRange);

    slice->slice.end = parse_expression(parser);

    if (!slice->slice.end || is_end_of_file(parser)) {
        free_ast_node(slice);

        return NULL;
    }

    consume(parser, TokenRsquare);

    return slice;
}

ASTNode* parse_array(Parser* parser)
{
    ASTNode* ast = create_ast_node(ASTArray);
    ast->array.token = parser->current_token;

    consume(parser, TokenLsquare);

    bool complete = parse_array_elements(parser, ast);

    if (!complete) {
        free_ast_node(ast);

        return NULL;
    }

    consume(parser, TokenRsquare);

    return ast;
}

ASTNode* parse_array_initializer(Parser* parser, Token token, TypeKind kind)
{
    ASTNode* ast = create_ast_node(ASTArray);
    ast->array.token = token;
    ast->array.type_id = (Type){.kind = kind};
    ast->array.fill = true;

    bool complete = parse_array_initializer_value(parser, ast);

    if (!complete) {
        free_ast_node(ast);

        return NULL;
    }

    return ast;
}

bool parse_dimensions(Parser* parser, Type* type)
{
    if (parser->current_token.type != TokenLsquare) {
        return true;
    }

    ArrayType* array_type = allocate_zeroed_memory(1, sizeof(ArrayType) + 1);
    Vector* dimensions = allocate_memory(sizeof(Vector));
    array_type->element_type = *type;
    array_type->dimensions = dimensions;

    init_vector(dimensions);

    *type = (Type){.kind = TypeArray, .array = array_type};
    bool complete = true;

    while (complete && parser->current_token.type == TokenLsquare) {
        complete = parse_dimension(parser, dimensions);
    }

    return complete;
}

ASTNode* parse_index(Parser* parser, ASTNode* array)
{
    ASTNode* ast = create_ast_node(ASTIndex);
    ast->index.target = array;
    ast->index.token = parser->current_token;

    consume(parser, TokenLsquare);

    ast->index.index = parse_expression(parser);

    if (parser->current_token.type == TokenRange) {
        return parse_slice(parser, ast);
    }

    if (!ast->index.index || is_end_of_file(parser)) {
        free_ast_node(ast);

        return NULL;
    }

    consume(parser, TokenRsquare);

    return ast;
}
