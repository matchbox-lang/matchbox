#include "compiler/ast/reference.h"
#include "common/array_type.h"
#include "common/memory.h"
#include "common/tuple_type.h"
#include "common/vector.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/scope.h"

static ReferenceType get_prefix_reference_type(TokenType type)
{
    if (type == TokenAmpersand) {
        return RefShared;
    }

    if (type == TokenCircumflex) {
        return RefExclusive;
    }

    return RefNone;
}

void add_reference_origin(Vector* origins, ASTNode* origin)
{
    if (!origin || contains_vector_item(origins, origin)) {
        return;
    }

    push_vector_item(origins, origin);
}

bool apply_slice_reference_operator(ASTNode* ast, Token operator)
{
    if (!can_apply_slice_reference_operator(ast, operator.type)) {
        return false;
    }

    ast->slice.token = operator;
    ast->slice.reference_type = get_prefix_reference_type(operator.type);

    return true;
}

void apply_slice_type(ASTNode* ast, Type type, ReferenceType reference_type)
{
    if (ast->type == ASTSlice) {
        ReferenceType explicit_reference = get_prefix_reference_type(ast->slice.token.type);
        bool explicit_range = ast->slice.start && explicit_reference != RefNone;
        ast->slice.type_id = type;
        ast->slice.reference_type = explicit_range ? explicit_reference : reference_type;

        return;
    }

    ASTNode* expression = allocate_memory(sizeof(ASTNode));
    *expression = *ast;

    *ast = (ASTNode){.type = ASTSlice};
    ast->slice.expr = expression;
    ast->slice.type_id = type;

    if (expression->type == ASTIdentifier) {
        ast->slice.token = expression->identifier.token;
    }

    if (expression->type == ASTFunctionCall) {
        ast->slice.token = expression->function_call.token;
    }

    if (expression->type == ASTString) {
        ast->slice.token = expression->string_literal.token;
    }

    if (expression->type == ASTPrefix) {
        ast->slice.token = expression->prefix.operator;
    }

    ast->slice.reference_type = reference_type;

    init_vector(&ast->slice.reference_origins);
}

bool can_apply_slice_reference_operator(const ASTNode* ast, TokenType operator)
{
    bool is_range = ast->type == ASTSlice && ast->slice.token.type == TokenLsquare;

    return is_range && get_prefix_reference_type(operator) != RefNone;
}

void convert_string_reference_to_slice(ASTNode* ast, Type type)
{
    ReferenceType reference = get_reference_type(ast);
    ASTNode* slice = create_slice_node(ast->prefix.operator, ast->prefix.expr, NULL);

    slice->slice.type_id = type;
    slice->slice.reference_type = reference;
    slice->slice.reference_origins = ast->prefix.reference_origins;

    replace_ast_node(ast, slice);
}

void copy_reference_origins(Vector* destination, Vector* source)
{
    if (destination == source) {
        return;
    }

    destination->count = 0;

    merge_reference_origins(destination, source);
}

ASTNode* get_argument_reference_origin(ASTNode* argument)
{
    ASTNode* origin = get_reference_origin_from_expression(argument);

    if (origin || !is_identifier(argument)) {
        return origin;
    }

    return get_reference_origin_or_self(argument->identifier.symbol);
}

ASTNode* get_reference_origin(const ASTNode* ast)
{
    if (!ast) {
        return NULL;
    }

    Vector* origins = get_reference_origins((ASTNode*)ast);
    if (origins && origins->count) {
        return origins->data[0];
    }

    if (ast->type == ASTIdentifier) {
        return get_reference_origin(ast->identifier.symbol);
    }

    return NULL;
}

ASTNode* get_reference_origin_from_expression(ASTNode* ast)
{
    if (ast->type == ASTPrefix && is_identifier(ast->prefix.expr)) {
        ASTNode* symbol = ast->prefix.expr->identifier.symbol;

        return get_reference_origin_or_self(symbol);
    }

    return get_reference_origin(ast);
}

ASTNode* get_reference_origin_or_self(ASTNode* symbol)
{
    ASTNode* origin = get_reference_origin(symbol);
    if (origin) {
        return origin;
    }

    return symbol;
}

static Vector* get_identifier_reference_origins(ASTNode* ast)
{
    ASTNode* symbol = ast->identifier.symbol;
    Vector* storage = get_reference_origins(symbol);
    Scope* scope = ast->identifier.scope;
    bool in_function = scope && !is_top_level_scope(scope->function_scope);

    if (!in_function || !is_reassignable_global_reference(symbol)) {
        return storage;
    }

    Vector* origins = &ast->identifier.reference_origins;

    copy_reference_origins(origins, storage);
    add_reference_origin(origins, symbol);

    return origins;
}

Vector* get_reference_origins(ASTNode* ast)
{
    if (!ast) {
        return NULL;
    }

    switch (ast->type) {
        case ASTConstructorCall:
            return get_reference_origins(ast->constructor_call.expr);
        case ASTIndex:
            return &ast->index.reference_origins;
        case ASTSlice:
            return &ast->slice.reference_origins;
        case ASTConditional:
            return &ast->conditional.reference_origins;
        case ASTFunctionCall:
            return &ast->function_call.reference_origins;
        case ASTMatch:
            return &ast->match.reference_origins;
        case ASTParameter:
            return &ast->parameter.reference_origins;
        case ASTPrefix:
            return &ast->prefix.reference_origins;
        case ASTIdentifier:
            return get_identifier_reference_origins(ast);
        case ASTBinding:
            return &ast->binding.reference_origins;
        default:
            return NULL;
    }
}

Vector* get_reference_origins_from_expression(ASTNode* ast)
{
    Vector* origins = get_reference_origins(ast);
    if (origins) {
        return origins;
    }

    static Vector empty;

    return &empty;
}

static ReferenceType get_index_reference_type(const ASTNode* ast)
{
    Type type = get_node_representation(ast->index.target);

    if (is_contiguous_type(type.kind)) {
        return type.array->reference;
    }

    if (type.kind != TypeTuple || !ast->index.constant) {
        return RefNone;
    }

    return type.tuple->elements[ast->index.position].reference;
}

ReferenceType get_reference_type(const ASTNode* ast)
{
    if (!ast) {
        return RefNone;
    }

    switch (ast->type) {
        case ASTIndex:
        case ASTIndexAssignment:
            return get_index_reference_type(ast);
        case ASTConstructorCall:
            return ast->constructor_call.reference_type;
        case ASTSlice:
            return ast->slice.reference_type;
        case ASTConditional:
            return ast->conditional.reference_type;
        case ASTFunctionCall:
            return ast->function_call.symbol->function_definition.return_reference_type;
        case ASTFunctionDefinition:
            return ast->function_definition.return_reference_type;
        case ASTMatch:
            return ast->match.reference_type;
        case ASTParameter:
            return ast->parameter.reference_type;
        case ASTPrefix:
            return get_prefix_reference_type(ast->prefix.operator.type);
        case ASTIdentifier:
            return get_reference_type(ast->identifier.symbol);
        case ASTBinding:
            return ast->binding.reference_type;
        default:
            return RefNone;
    }
}

size_t* get_exclusive_access_count(ASTNode* symbol)
{
    if (is_parameter(symbol)) {
        return &symbol->parameter.exclusive_access_count;
    }

    return &symbol->binding.exclusive_access_count;
}

size_t* get_shared_access_count(ASTNode* symbol)
{
    if (is_parameter(symbol)) {
        return &symbol->parameter.shared_access_count;
    }

    return &symbol->binding.shared_access_count;
}

bool has_exclusive_access(ASTNode* symbol)
{
    size_t* count = get_exclusive_access_count(symbol);

    return *count != 0;
}

bool is_reassignable_global_reference(const ASTNode* symbol)
{
    if (!is_binding_node(symbol) || symbol->binding.binding_type != BindingMutable) {
        return false;
    }

    Scope* scope = get_scope(symbol);
    bool global = scope && is_top_level_scope(scope);

    return global && get_reference_type(symbol) != RefNone;
}

void merge_reference_origins(Vector* destination, Vector* source)
{
    size_t count = count_vector(source);

    for (size_t i = 0; i < count; i++) {
        ASTNode* origin = get_vector_at(source, i);

        add_reference_origin(destination, origin);
    }
}

void set_expression_reference_type(ASTNode* ast, ReferenceType type)
{
    if (ast->type == ASTConditional) {
        ast->conditional.reference_type = type;

        return;
    }

    ast->match.reference_type = type;
}
