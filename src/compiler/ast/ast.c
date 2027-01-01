#include "compiler/ast/ast.h"
#include "builtin/builtin.h"
#include "common/array_type.h"
#include "common/memory.h"
#include "common/tuple_type.h"
#include "common/vector.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/function_effects.h"
#include "compiler/ast/generic.h"
#include "compiler/ast/literal.h"
#include "compiler/ast/match.h"
#include "compiler/ast/named_type.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/lexer/token.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"
#include "runtime/string_object.h"
#include <string.h>

static void free_type_dimensions(Type type);

static void free_ast_node_vector(Vector* nodes)
{
    size_t count = count_vector(nodes);

    for (size_t i = 0; i < count; i++) {
        free_ast_node(nodes->data[i]);
    }

    free_vector(nodes);
}

static void free_owned_default(const TupleElement* field)
{
    if (field->owns_default) {
        free_ast_node(field->default_value);
    }
}

static void free_tuple_dimensions(const TupleType* tuple)
{
    for (size_t i = 0; i < tuple->count; i++) {
        free_owned_default(&tuple->elements[i]);
        free_type_dimensions(tuple->elements[i].type);
    }

    free_memory((void*)tuple);
}

static void free_type_dimensions(Type type)
{
    if (type.kind == TypeTuple && !type.tuple->resolved) {
        free_tuple_dimensions(type.tuple);

        return;
    }

    if (type.kind == TypeNamed) {
        free_named_type(type.named);

        return;
    }

    if (!is_contiguous_type(type.kind) || !type.array || !type.array->dimensions) {
        return;
    }

    const ArrayType* array_type = type.array;
    Vector* dimensions = array_type->dimensions;

    free_type_dimensions(array_type->element_type);
    free_ast_node_vector(dimensions);
    free_memory(dimensions);
    free_memory((void*)array_type);
}

static void free_type_argument(Type* type)
{
    free_type_dimensions(*type);
    free_memory(type);
}

static void free_function_generics(GenericFunction* generics)
{
    if (!generics) {
        return;
    }

    free_vector_items(&generics->bindings.names);
    free_vector_items(&generics->bindings.constraints);
    free_type_argument_vector(&generics->bindings.arguments);
    free_ast_node(generics->specializations);
    free_scope_chain(generics->declaration_scope);
    free_memory(generics);
}

static void wrap_destructured_constant(ASTNode* binding, Token token)
{
    if (binding->binding.binding_type != BindingConstant) {
        return;
    }

    token.type = TokenKeywordConst;
    ASTNode* expression = binding->binding.expr;
    binding->binding.expr = create_prefix_node(token, expression);
}

static bool parameter_signatures_equal(ASTNode* left, ASTNode* right)
{
    if (left->parameter.variadic != right->parameter.variadic) {
        return false;
    }

    if (left->parameter.reference_type != right->parameter.reference_type) {
        return false;
    }

    return types_equal(left->parameter.type_id, right->parameter.type_id);
}

Type add_implicit_generic_parameter(ASTNode* function, Token token)
{
    GenericBindings* bindings = &function->function_definition.generics->bindings;
    size_t index = bindings->names.count;
    Token* name = allocate_memory(sizeof(Token));
    *name = token;
    name->length = 0;

    push_vector_item(&bindings->names, name);

    return get_generic_argument_type(bindings, index);
}

void append_tuple_element(ASTNode* ast, ASTNode* element, StringView name)
{
    StringView* field = NULL;

    if (name.length) {
        field = allocate_memory(sizeof(StringView));
        *field = name;
    }

    push_vector_item(&ast->tuple.field_names, field);
    push_vector_item(&ast->tuple.elements, element);
}

static void insert_field(Vector* items, size_t index, void* value)
{
    size_t count = items->count - index;
    push_vector_item(items, NULL);
    void** position = items->data + index;

    memmove(position + 1, position, count * sizeof(void*));
    *position = value;
}

static void complete_tuple_field(ASTNode* ast, const TupleType* tuple, size_t index, bool named)
{
    if (tuple_field_supplied(ast, tuple, index, index)) {
        return;
    }

    const TupleElement* field = &tuple->elements[index];

    if (!field->default_value) {
        fatal_source_error(ast->tuple.token.line, ast->tuple.token.column, "Missing required tuple field %.*s",
            (int)field->name.length, field->name.chars);
    }

    if (ast->tuple.elements.count == tuple->count) {
        semantic_error("Tuple field name does not match its type", ast->tuple.token);
    }

    insert_field(&ast->tuple.elements, index, NULL);

    if (named) {
        StringView* name = allocate_memory(sizeof(StringView));
        *name = field->name;
        insert_field(&ast->tuple.field_names, index, name);
    }
}

void apply_tuple_defaults(ASTNode* ast, const TupleType* tuple)
{
    size_t count = ast->tuple.elements.count;

    if (count >= tuple->count || !tuple->elements[tuple->count - 1].default_value) {
        return;
    }

    StringView first = get_tuple_literal_field_name(ast, 0);

    if (!ast->tuple.initializer && !first.length) {
        return;
    }

    for (size_t i = 0; i < tuple->count; i++) {
        complete_tuple_field(ast, tuple, i, first.length != 0);
    }
}

void convert_call_to_builtin_call(ASTNode* ast, const Builtin* builtin, Type result)
{
    Vector args = ast->function_call.args;
    Token token = ast->function_call.token;

    free_type_argument_vector(&ast->function_call.type_args);
    free_vector(&ast->function_call.reference_origins);
    free_vector(&ast->function_call.exclusive_argument_origins);
    free_vector(&ast->function_call.shared_argument_origins);
    free_string_object(ast->function_call.id);

    ast->type = ASTBuiltinCall;
    ast->builtin_call.builtin = builtin;
    ast->builtin_call.args = args;
    ast->builtin_call.token = token;
    ast->builtin_call.result = result;
}

void convert_call_to_constructor_call(ASTNode* ast, Type type, ReferenceType reference_type)
{
    ASTNode* expression = ast->function_call.args.data[0];
    Token token = ast->function_call.token;

    free_type_argument_vector(&ast->function_call.type_args);
    free_string_object(ast->function_call.id);
    free_vector(&ast->function_call.args);
    free_vector(&ast->function_call.reference_origins);
    free_vector(&ast->function_call.exclusive_argument_origins);
    free_vector(&ast->function_call.shared_argument_origins);

    ast->type = ASTConstructorCall;
    ast->constructor_call.expr = expression;
    ast->constructor_call.token = token;
    ast->constructor_call.type_id = type;
    ast->constructor_call.reference_type = reference_type;
}

static void replace_and_free_ast_node(ASTNode* ast, ASTNode* replacement)
{
    ASTNode previous = *ast;
    *ast = *replacement;
    *replacement = previous;
    free_ast_node(replacement);
}

void convert_static_field(ASTNode* ast, ASTNode* field)
{
    Token token = ast->index.token;
    token.chars = field->binding.id->chars;
    token.length = field->binding.id->length;
    ASTNode* replacement;

    if (ast->type == ASTIndexAssignment) {
        replacement = create_assignment_node(ast->index.operator, token, ast->index.value);
        replacement->assignment.static_field = field;
        ast->index.value = NULL;
    } else {
        replacement = create_identifier_node(token);
        replacement->identifier.static_field = field;
    }

    replace_and_free_ast_node(ast, replacement);
}

void convert_string_interpolation_to_builtin_call(ASTNode* ast, const Builtin* builtin)
{
    Vector parts = ast->string_interpolation.parts;
    Token token = ast->string_interpolation.token;

    ast->type = ASTBuiltinCall;
    ast->builtin_call.args = parts;
    ast->builtin_call.builtin = builtin;
    ast->builtin_call.token = token;
    ast->builtin_call.result = (Type){.kind = builtin->return_type_id};
}

void convert_tuple_initializer(ASTNode* ast, Type type)
{
    Vector elements = ast->function_call.args;
    Token token = ast->function_call.token;

    free_type_argument_vector(&ast->function_call.type_args);
    free_vector(&ast->function_call.reference_origins);
    free_vector(&ast->function_call.exclusive_argument_origins);
    free_vector(&ast->function_call.shared_argument_origins);
    free_string_object(ast->function_call.id);

    ast->type = ASTTuple;
    ast->tuple.token = token;
    ast->tuple.elements = elements;
    ast->tuple.type_id = type;
    ast->tuple.initializer = true;

    init_vector(&ast->tuple.field_names);
}

void convert_variant(ASTNode* ast, Token token, Type type, size_t variant, bool pack)
{
    ASTNode* value = create_enum_value_node(token, type, variant);

    if (pack) {
        ASTNode* payload = create_tuple_node(token, false);
        payload->tuple.elements = ast->function_call.args;
        init_vector(&ast->function_call.args);
        value->constructor_call.expr = payload;
    } else if (ast->type == ASTFunctionCall) {
        value->constructor_call.expr = pop_vector_item(&ast->function_call.args);
    }

    replace_and_free_ast_node(ast, value);
}

ASTNode* copy_default_literal(const ASTNode* value)
{
    ASTNode* expression = value->prefix.expr;
    bool negated = expression->type == ASTPrefix && expression->prefix.operator.type == TokenMinus;
    ASTNode* literal = negated ? expression->prefix.expr : expression;

    if (!is_literal(literal)) {
        return NULL;
    }

    ASTNode* copy = copy_literal_node(literal);

    if (negated) {
        copy = create_prefix_node(expression->prefix.operator, copy);
    }

    return create_prefix_node(value->prefix.operator, copy);
}

ASTNode* create_array_node(Token token, Type type, bool flat)
{
    ASTNode* ast = create_ast_node(ASTArray);
    ast->array.token = token;
    ast->array.type_id = type;
    ast->array.flat = flat;

    return ast;
}

ASTNode* create_assignment_node(Token operator, Token token, ASTNode* expr)
{
    ASTNode* ast = create_ast_node(ASTAssignment);
    ast->assignment.scope = NULL;
    ast->assignment.operator = operator;
    ast->assignment.token = token;
    ast->assignment.symbol = NULL;
    ast->assignment.operand_type.kind = TypeUnknown;
    ast->assignment.expr = expr;
    ast->assignment.initializes_binding = false;

    return ast;
}

ASTNode* create_ast_node(ASTNodeType type)
{
    ASTNode* ast = allocate_zeroed_memory(1, sizeof(ASTNode));
    ast->type = type;

    switch (type) {
        case ASTUse:
            init_vector(&ast->use.names);
            break;
        case ASTIndex:
        case ASTIndexAssignment:
            init_vector(&ast->index.reference_origins);
            break;
        case ASTArray:
            init_vector(&ast->array.elements);
            break;
        case ASTTuple:
            init_vector(&ast->tuple.elements);
            init_vector(&ast->tuple.field_names);
            break;
        case ASTSlice:
            init_vector(&ast->slice.reference_origins);
            break;
        case ASTBuiltinCall:
            init_vector(&ast->builtin_call.args);
            break;
        case ASTCompound:
            init_vector(&ast->compound.statements);
            break;
        case ASTConditional:
            init_vector(&ast->conditional.reference_origins);
            break;
        case ASTFunctionCall:
            init_vector(&ast->function_call.args);
            init_vector(&ast->function_call.type_args);
            init_vector(&ast->function_call.reference_origins);
            init_vector(&ast->function_call.exclusive_argument_origins);
            init_vector(&ast->function_call.shared_argument_origins);
            break;
        case ASTFunctionDefinition:
            init_vector(&ast->function_definition.params);
            break;
        case ASTMatch:
            init_vector(&ast->match.arms);
            init_vector(&ast->match.reference_origins);
            break;
        case ASTParameter:
            init_vector(&ast->parameter.reference_origins);
            init_vector(&ast->parameter.missing_leaves);
            break;
        case ASTPrefix:
            init_vector(&ast->prefix.reference_origins);
            break;
        case ASTBinding:
            init_vector(&ast->binding.reference_origins);
            init_vector(&ast->binding.missing_leaves);
            break;
        default:
            break;
    }

    return ast;
}

ASTNode* create_binding_node(Token token, StringObject* id, BindingType binding_type)
{
    ASTNode* ast = create_ast_node(ASTBinding);
    ast->binding.scope = NULL;
    ast->binding.id = id;
    ast->binding.token = token;
    ast->binding.binding_type = binding_type;
    ast->binding.type_id = (Type){.kind = TypeUnknown};
    ast->binding.reference_type = RefNone;
    ast->binding.expr = NULL;

    return ast;
}

ASTNode* create_binary_node(ASTNode* left_expr, ASTNode* right_expr, Token token)
{
    if (!right_expr) {
        return NULL;
    }

    ASTNode* ast = create_ast_node(ASTBinary);
    ast->binary.left_expr = left_expr;
    ast->binary.operator = token;
    ast->binary.right_expr = right_expr;
    ast->binary.type_id = (Type){.kind = TypeUnknown};

    return ast;
}

ASTNode* create_boolean_node(Token token, bool value)
{
    ASTNode* ast = create_ast_node(ASTBoolean);
    ast->boolean_literal.value = value;
    ast->boolean_literal.token = token;
    ast->boolean_literal.type_id = (Type){.kind = TypeBool};

    return ast;
}

ASTNode* create_builtin_constant_node(ASTNode* literal)
{
    ASTNode* ast = create_ast_node(ASTBuiltinConstant);
    ast->builtin_constant.literal = literal;

    return ast;
}

ASTNode* create_character_node(Token token, uint32_t value)
{
    ASTNode* ast = create_ast_node(ASTCharacter);
    ast->character_literal.value = value;
    ast->character_literal.token = token;
    ast->character_literal.type_id = (Type){.kind = TypeChar};

    return ast;
}

ASTNode* create_compound_node(Scope* scope)
{
    ASTNode* ast = create_ast_node(ASTCompound);
    ast->compound.scope = scope;

    return ast;
}

ASTNode* create_conditional_node(Token token, ASTNode* condition, ASTNode* then_branch, ASTNode* else_branch)
{
    ASTNode* ast = create_ast_node(ASTConditional);
    ast->conditional.token = token;
    ast->conditional.condition = condition;
    ast->conditional.then_branch = then_branch;
    ast->conditional.else_branch = else_branch;
    ast->conditional.type_id = (Type){.kind = TypeVoid};
    ast->conditional.reference_type = RefNone;
    ast->conditional.expression = true;

    return ast;
}

ASTNode* create_enum_value_node(Token token, Type type, size_t variant)
{
    ASTNode* value = create_ast_node(ASTEnumValue);
    value->constructor_call.token = token;
    value->constructor_call.type_id = type;
    value->constructor_call.variant = variant;

    return value;
}

ASTNode* create_float_node(Token token, double value, Type type_id)
{
    ASTNode* ast = create_ast_node(ASTFloat);
    ast->float_literal.value = value;
    ast->float_literal.token = token;
    ast->float_literal.type_id = type_id;

    return ast;
}

ASTNode* create_for_node(Token token)
{
    ASTNode* ast = create_ast_node(ASTFor);
    ast->for_statement.token = token;

    return ast;
}

ASTNode* create_function_call_node(Token token)
{
    ASTNode* ast = create_ast_node(ASTFunctionCall);
    ast->function_call.scope = NULL;
    ast->function_call.id = copy_string_object(token.chars, token.length);
    ast->function_call.token = token;
    ast->function_call.symbol = NULL;

    return ast;
}

ASTNode* create_function_definition_node(Token token, StringObject* id)
{
    ASTNode* ast = create_ast_node(ASTFunctionDefinition);
    ast->function_definition.scope = NULL;
    ast->function_definition.id = id;
    ast->function_definition.token = token;
    ast->function_definition.return_type_id = (Type){.kind = TypeI32};
    ast->function_definition.return_reference_type = RefNone;
    ast->function_definition.return_reference_origin = NULL;
    ast->function_definition.has_explicit_return_type = false;
    ast->function_definition.body = NULL;

    return ast;
}

ASTNode* create_identifier_node(Token token)
{
    ASTNode* ast = create_ast_node(ASTIdentifier);
    ast->identifier.scope = NULL;
    ast->identifier.id = copy_string_object(token.chars, token.length);
    init_vector(&ast->identifier.reference_origins);
    ast->identifier.token = token;
    ast->identifier.symbol = NULL;

    return ast;
}

ASTNode* create_index_node(Token token, ASTNode* target, ASTNode* index)
{
    ASTNode* ast = create_ast_node(ASTIndex);
    ast->index.token = token;
    ast->index.target = target;
    ast->index.index = index;

    return ast;
}

ASTNode* create_integer_node(Token token, uint64_t value, Type type_id)
{
    ASTNode* ast = create_ast_node(ASTInteger);
    ast->integer_literal.value = value;
    ast->integer_literal.token = token;
    ast->integer_literal.type_id = type_id;

    return ast;
}

ASTNode* create_loop_control_node(Token token)
{
    ASTNodeType type = ASTBreak;

    if (token.type == TokenKeywordContinue) {
        type = ASTContinue;
    }

    ASTNode* ast = create_ast_node(type);
    ast->loop_control.token = token;

    return ast;
}

ASTNode* create_match_node(Token token)
{
    ASTNode* ast = create_ast_node(ASTMatch);
    ast->match.token = token;
    ast->match.type_id = (Type){.kind = TypeVoid};
    ast->match.reference_type = RefNone;
    ast->match.expression = true;

    return ast;
}

ASTNode* create_member_access_node(Token token, ASTNode* target, bool call)
{
    ASTNode* index = NULL;

    if (!call) {
        index = create_integer_node(token, 0, (Type){.kind = TypeUsize});
    }

    ASTNode* member = create_index_node(token, target, index);
    member->index.field_name = create_string_view(token.chars, token.length);

    return member;
}

ASTNode* create_parameter_node(Token token, StringObject* id)
{
    ASTNode* ast = create_ast_node(ASTParameter);
    ast->parameter.scope = NULL;
    ast->parameter.id = id;
    ast->parameter.token = token;
    ast->parameter.type_id = (Type){.kind = TypeI32};
    ast->parameter.reference_type = RefNone;

    return ast;
}

ASTNode* create_prefix_node(Token token, ASTNode* expr)
{
    ASTNode* ast = create_ast_node(ASTPrefix);
    ast->prefix.operator = token;
    ast->prefix.expr = expr;

    return ast;
}

ASTNode* create_return_node(Token token, ASTNode* expr)
{
    ASTNode* ast = create_ast_node(ASTReturn);
    ast->return_statement.token = token;
    ast->return_statement.expr = expr;

    return ast;
}

ASTNode* create_slice_node(Token token, ASTNode* expr, ASTNode* start)
{
    ASTNode* ast = create_ast_node(ASTSlice);
    ast->slice.token = token;
    ast->slice.expr = expr;
    ast->slice.start = start;
    ast->slice.reference_type = RefShared;

    return ast;
}

ASTNode* create_string_interpolation_node(Token token)
{
    ASTNode* ast = create_ast_node(ASTStringInterpolation);
    ast->string_interpolation.token = token;

    init_vector(&ast->string_interpolation.parts);

    return ast;
}

ASTNode* create_string_node(Token token, StringObject* value)
{
    ASTNode* ast = create_ast_node(ASTString);
    ast->string_literal.value = value;
    ast->string_literal.token = token;
    ast->string_literal.type_id = (Type){.kind = TypeString};

    return ast;
}

ASTNode* create_test_block_node(Token token, StringObject* id)
{
    ASTNode* function = create_function_definition_node(token, id);
    function->function_definition.has_explicit_return_type = true;
    function->function_definition.return_type_id = (Type){.kind = TypeVoid};

    ASTNode* ast = create_ast_node(ASTTestBlock);
    ast->test_block.token = token;
    ast->test_block.function = function;

    return ast;
}

ASTNode* create_tuple_node(Token token, bool initializer)
{
    ASTNode* ast = create_ast_node(ASTTuple);
    ast->tuple.token = token;
    ast->tuple.type_id = (Type){.kind = TypeUnknown};
    ast->tuple.initializer = initializer;

    return ast;
}

ASTNode* create_type_declaration_node(Token token, StringObject* id, TokenType keyword)
{
    ASTNodeType kind = keyword == TokenKeywordEnum ? ASTEnumDeclaration : ASTTypeDeclaration;
    ASTNode* ast = create_ast_node(kind);
    ast->type_declaration.token = token;
    ast->type_declaration.id = id;
    ast->type_declaration.nominal = keyword != TokenKeywordAlias;
    ast->type_declaration.reference_type = RefNone;

    init_vector(&ast->type_declaration.bindings.names);
    init_vector(&ast->type_declaration.bindings.arguments);

    return ast;
}

ASTNode* create_typed_binary_node(ASTNode* left, ASTNode* right, Token token, Type operand_type, Type result_type)
{
    ASTNode* ast = create_binary_node(left, right, token);
    ast->binary.operand_type = operand_type;
    ast->binary.type_id = result_type;

    return ast;
}

ASTNode* create_typed_boolean_node(Token token, bool value, Type type)
{
    ASTNode* ast = create_boolean_node(token, value);
    ast->boolean_literal.type_id = type;

    return ast;
}

ASTNode* create_typed_character_node(Token token, uint32_t value, Type type)
{
    ASTNode* ast = create_character_node(token, value);
    ast->character_literal.type_id = type;

    return ast;
}

ASTNode* create_while_node(Token token, ASTNode* condition, ASTNode* body)
{
    ASTNode* ast = create_ast_node(ASTWhile);
    ast->while_statement.token = token;
    ast->while_statement.condition = condition;
    ast->while_statement.body = body;

    return ast;
}

void finish_function_generics(ASTNode* function)
{
    GenericFunction* generics = function->function_definition.generics;

    if (generics->bindings.names.count || generics->bindings.arguments.count) {
        return;
    }

    free_function_generics(generics);

    function->function_definition.generics = NULL;
}

void free_ast_node(ASTNode* ast)
{
    if (!ast) {
        return;
    }

    switch (ast->type) {
        case ASTArray:
            free_type_dimensions(ast->array.type_id);
            free_ast_node_vector(&ast->array.elements);
            break;
        case ASTTuple:
            free_type_dimensions(ast->tuple.type_id);
            free_ast_node_vector(&ast->tuple.elements);
            free_vector_items(&ast->tuple.field_names);
            break;
        case ASTSlice:
            free_ast_node(ast->slice.expr);
            free_ast_node(ast->slice.start);
            free_ast_node(ast->slice.end);
            free_vector(&ast->slice.reference_origins);
            break;
        case ASTIndex:
        case ASTIndexAssignment:
            free_ast_node(ast->index.target);
            free_ast_node(ast->index.index);
            free_ast_node(ast->index.value);
            free_vector(&ast->index.reference_origins);
            break;
        case ASTEnumValue:
        case ASTConstructorCall:
            free_ast_node(ast->constructor_call.expr);
            break;
        case ASTAssignment:
            free_ast_node(ast->assignment.expr);
            break;
        case ASTBinary:
            free_ast_node(ast->binary.left_expr);
            free_ast_node(ast->binary.right_expr);
            break;
        case ASTBuiltinCall:
            free_ast_node_vector(&ast->builtin_call.args);
            break;
        case ASTBuiltinConstant:
            free_ast_node(ast->builtin_constant.literal);
            break;
        case ASTUse:
            free_vector_items(&ast->use.names);

            if (ast->use.source) {
                free_ast_node(ast->use.file);
                free_memory(ast->use.source);
                free_memory(ast->use.path);
            }

            break;
        case ASTCompound:
            free_scope(ast->compound.scope);
            free_ast_node_vector(&ast->compound.statements);
            break;
        case ASTConditional:
            free_ast_node(ast->conditional.condition);
            free_ast_node(ast->conditional.then_branch);
            free_ast_node(ast->conditional.else_branch);
            free_vector(&ast->conditional.reference_origins);
            break;
        case ASTFunctionCall:
            free_ast_node(ast->function_call.callee);
            free_type_dimensions(ast->function_call.constructor_type);
            free_type_argument_vector(&ast->function_call.type_args);
            free_string_object(ast->function_call.id);
            free_ast_node_vector(&ast->function_call.args);
            free_vector(&ast->function_call.reference_origins);
            free_vector(&ast->function_call.exclusive_argument_origins);
            free_vector(&ast->function_call.shared_argument_origins);
            break;
        case ASTFunctionDefinition:
            free_function_generics(ast->function_definition.generics);
            free_type_dimensions(ast->function_definition.return_type_id);
            free_string_object(ast->function_definition.id);
            free_ast_node_vector(&ast->function_definition.params);
            clear_function_effects(ast);
            free_ast_node(ast->function_definition.body);
            break;
        case ASTEnumVariant:
            free_type_dimensions(ast->enum_variant.payload);
            break;
        case ASTEnumDeclaration:
        case ASTTypeDeclaration:
            free_ast_node_vector(&ast->type_declaration.variants);
            free_type_dimensions(ast->type_declaration.type_id);
            free_type_argument_vector(&ast->type_declaration.terms);
            free_vector_items(&ast->type_declaration.bindings.constraints);
            free_vector_items(&ast->type_declaration.bindings.names);
            free_vector(&ast->type_declaration.bindings.arguments);
            free_string_object(ast->type_declaration.id);
            break;
        case ASTTestBlock:
            free_ast_node(ast->test_block.function);
            break;
        case ASTMatch:
            free_ast_node(ast->match.subject);
            free_match_arms(&ast->match.arms);
            free_vector(&ast->match.reference_origins);
            break;
        case ASTParameter:
            free_type_dimensions(ast->parameter.type_id);
            free_ast_node(ast->parameter.default_value);
            free_string_object(ast->parameter.id);
            free_vector(&ast->parameter.reference_origins);
            free_vector(&ast->parameter.missing_leaves);
            break;
        case ASTPrefix:
            free_ast_node(ast->prefix.expr);
            free_vector(&ast->prefix.reference_origins);
            break;
        case ASTFor:
            free_ast_node(ast->for_statement.array);
            free_ast_node(ast->for_statement.end);
            free_ast_node(ast->for_statement.index);
            free_ast_node(ast->for_statement.value);
            free_ast_node(ast->for_statement.body);
            break;
        case ASTWhile:
            free_ast_node(ast->while_statement.condition);
            free_ast_node(ast->while_statement.body);
            break;
        case ASTReturn:
            free_ast_node(ast->return_statement.expr);
            break;
        case ASTString:
            free_string_object(ast->string_literal.value);
            break;
        case ASTStringInterpolation:
            free_ast_node_vector(&ast->string_interpolation.parts);
            break;
        case ASTBinding:
            free_type_dimensions(ast->binding.type_id);
            free_string_object(ast->binding.id);
            free_ast_node(ast->binding.expr);
            free_vector(&ast->binding.reference_origins);
            free_vector(&ast->binding.missing_leaves);
            break;
        case ASTIdentifier:
            free_string_object(ast->identifier.id);
            free_vector(&ast->identifier.reference_origins);
            break;
        default:
            break;
    }

    free_memory(ast);
}

void free_named_type(const NamedType* named)
{
    free_memory((void*)named);
}

static void free_tuple_defaults(const TupleType* tuple)
{
    for (size_t i = 0; i < tuple->count; i++) {
        free_owned_default(&tuple->elements[i]);
    }
}

void free_tuple_types(Vector* tuples)
{
    for (size_t i = 0; i < tuples->count; i++) {
        free_tuple_defaults(tuples->data[i]);
    }

    free_vector_items(tuples);
}

void free_type_argument_vector(Vector* types)
{
    for (size_t i = 0; i < types->count; i++) {
        free_type_argument(types->data[i]);
    }

    free_vector(types);
}

bool function_accepts_argument_count(const ASTNode* function, size_t count)
{
    const Vector* params = &function->function_definition.params;

    if (count > params->count) {
        return has_variadic_parameter(params);
    }

    if (count == params->count) {
        return true;
    }

    ASTNode* first_omitted = params->data[count];

    return first_omitted->parameter.default_value || first_omitted->parameter.variadic;
}

static bool constraints_equal(const GenericFunction* left, const GenericFunction* right)
{
    size_t count = left ? left->bindings.constraints.count : 0;
    size_t other_count = right ? right->bindings.constraints.count : 0;
    bool equal = count == other_count;

    for (size_t i = 0; i < count && equal; i++) {
        GenericConstraint* a = left->bindings.constraints.data[i];
        GenericConstraint* b = right->bindings.constraints.data[i];
        equal = a == b || (a && b && a->declaration == b->declaration);
    }

    return equal;
}

bool function_signatures_equal(ASTNode* left, ASTNode* right)
{
    Vector* left_params = &left->function_definition.params;
    Vector* right_params = &right->function_definition.params;

    if (left_params->count != right_params->count) {
        return false;
    }

    bool equal = true;

    for (size_t i = 0; i < left_params->count && equal; i++) {
        equal = parameter_signatures_equal(left_params->data[i], right_params->data[i]);
    }

    return equal && constraints_equal(left->function_definition.generics, right->function_definition.generics);
}

ASTNode* get_function_analysis_body(const ASTNode* function)
{
    if (is_generic_function(function)) {
        return function->function_definition.generics->specializations;
    }

    return function->function_definition.body;
}

ReferenceType get_parameter_argument_reference(ASTNode* parameter)
{
    if (!parameter || !parameter->parameter.variadic) {
        return get_reference_type(parameter);
    }

    Type type = get_parameter_argument_type(parameter);
    type = get_type_representation(type);

    return is_contiguous_type(type.kind) ? RefShared : RefNone;
}

Type get_parameter_argument_type(ASTNode* parameter)
{
    if (parameter->parameter.variadic) {
        return parameter->parameter.type_id.array->element_type;
    }

    return parameter->parameter.type_id;
}

StringView get_tuple_literal_field_name(const ASTNode* ast, size_t index)
{
    if (index >= ast->tuple.field_names.count || !ast->tuple.field_names.data[index]) {
        return (StringView){0};
    }

    return *(StringView*)ast->tuple.field_names.data[index];
}

static ASTNode* create_destructured_target(ASTNode* node, Token source, Token operator, size_t position)
{
    bool assignment = node->type == ASTIdentifier;
    Token token = assignment ? node->identifier.token : node->binding.token;

    if (is_wildcard_token(token)) {
        free_ast_node(node);

        return create_ast_node(ASTNone);
    }

    ASTNode* target = create_identifier_node(source);
    ASTNode* index = create_integer_node(token, position, (Type){.kind = TypeUsize});
    ASTNode* value = create_index_node(token, target, index);

    if (assignment) {
        free_ast_node(node);

        ASTNode* destination = create_assignment_node(operator, token, value);
        destination->assignment.grouped = true;

        return destination;
    }

    node->binding.expr = value;
    wrap_destructured_constant(node, source);

    return node;
}

bool has_variadic_parameter(const Vector* params)
{
    if (!params || !params->count) {
        return false;
    }

    ASTNode* last = params->data[params->count - 1];

    return last->parameter.variadic;
}

void initialize_destructuring(ASTNode* group, ASTNode* source, Token operator)
{
    Vector bindings = group->compound.statements;
    size_t count = bindings.count;

    source->binding.destructure_count = count;
    group->compound.statements = (Vector){0};
    group->compound.flatten = true;
    
    push_vector_item(&group->compound.statements, source);

    for (size_t i = 0; i < count; i++) {
        ASTNode* target = create_destructured_target(bindings.data[i], source->binding.token, operator, i);
        push_vector_item(&group->compound.statements, target);
    }

    free_vector(&bindings);
}

void initialize_function_generics(ASTNode* function, GenericBindings* parent, Vector* types, Token source)
{
    GenericFunction* generics = allocate_zeroed_memory(1, sizeof(GenericFunction));
    generics->bindings.parent = parent;
    generics->source = source;
    function->function_definition.generics = generics;

    init_vector(&generics->bindings.names);
    init_vector(&generics->bindings.arguments);

    if (types) {
        generics->bindings.arguments = *types;
    }
}

bool is_function_specialization(const ASTNode* function)
{
    const GenericFunction* generics = function->function_definition.generics;

    return generics && generics->template;
}

bool is_generic_function(const ASTNode* function)
{
    const GenericFunction* generics = function->function_definition.generics;

    return generics && generics->bindings.names.count && !generics->template;
}

static bool is_variable_argument(ASTNode* argument)
{
    while (argument->type == ASTConstructorCall) {
        argument = argument->constructor_call.expr;
    }

    if (is_prefix(argument)) {
        return argument->prefix.operator.type == TokenCircumflex;
    }

    if (!is_identifier(argument)) {
        return false;
    }

    return is_variable_reference(argument->identifier.symbol);
}

bool parameter_accepts_argument_reference(ASTNode* parameter, ASTNode* argument)
{
    ReferenceType source = get_reference_type(argument);
    ReferenceType destination = get_parameter_argument_reference(parameter);

    if (is_variable_parameter(parameter)) {
        return source == RefExclusive && is_variable_argument(argument);
    }

    if (source == RefNone || destination == RefNone || source == destination) {
        return true;
    }

    return source == RefExclusive && destination == RefShared;
}

bool parameter_accepts_argument_type(ASTNode* parameter, ASTNode* argument)
{
    Type source = get_node_data_type(argument);
    Type destination = get_parameter_argument_type(parameter);
    ReferenceType source_reference = get_reference_type(argument);
    ReferenceType destination_reference = get_parameter_argument_reference(parameter);

    return can_assign_type(source, destination, source_reference, destination_reference);
}

void replace_ast_node(ASTNode* ast, ASTNode* replacement)
{
    *ast = *replacement;

    free_memory(replacement);
}

void set_declaration_private(ASTNode* ast)
{
    switch (ast->type) {
        case ASTBinding:
            ast->binding.is_private = true;
            break;
        case ASTFunctionDefinition:
            ast->function_definition.is_private = true;
            break;
        case ASTEnumDeclaration:
        case ASTTypeDeclaration:
            ast->type_declaration.is_private = true;
            break;
        default:
            break;
    }
}

bool tuple_field_supplied(const ASTNode* ast, const TupleType* tuple, size_t field, size_t argument)
{
    if (argument >= ast->tuple.elements.count) {
        return false;
    }

    StringView name = get_tuple_literal_field_name(ast, argument);

    return !name.length || string_views_equal(name, tuple->elements[field].name);
}

void wrap_tuple_index(ASTNode* ast, Token token, size_t position)
{
    ASTNode* index = create_integer_node(token, position, (Type){.kind = TypeUsize});
    ASTNode* target = create_index_node(token, NULL, index);
    ASTNode value = *ast;
    
    *ast = *target;
    *target = value;
    ast->index.target = target;
    ast->index.constant = true;
}
