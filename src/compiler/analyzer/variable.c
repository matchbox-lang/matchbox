#include "compiler/analyzer/variable.h"
#include "common/array_type.h"
#include "common/tuple_type.h"
#include "compiler/analyzer/array.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/expression.h"
#include "compiler/analyzer/ownership.h"
#include "compiler/analyzer/reference.h"
#include "compiler/analyzer/tuple_reference.h"
#include "compiler/analyzer/type.h"
#include "compiler/analyzer/type_declaration.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/lexer/token.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"
#include "runtime/string_object.h"

static _Noreturn void float_literal_requires_type_error(Token token)
{
    fatal_source_error(token.line, token.column, "Float literal requires an explicit type");
}

static _Noreturn void implicit_conversion_error(Token token, Type source, Type destination)
{
    const char* source_name = get_data_type_name(source);
    const char* destination_name = get_data_type_name(destination);

    fatal_token_error(token, "", "Cannot implicitly convert %s to %s for binding ", source_name, destination_name);
}

static _Noreturn void integer_literal_requires_type_error(Token token)
{
    fatal_source_error(token.line, token.column, "Integer literal requires an explicit type");
}

static ASTNode* find_function_symbol(Scope* scope, StringView id)
{
    Scope* function_scope = scope->function_scope;
    ASTNode* symbol = NULL;

    for (Scope* current = scope;
        current && current->function_scope == function_scope && !symbol;
        current = current->parent) {
        symbol = get_local_symbol(current, id);
    }

    return symbol;
}

static ASTNode* find_assignment_symbol(Analyzer* analyzer, ASTNode* ast)
{
    Token token = ast->assignment.token;
    StringView id = create_string_view(token.chars, token.length);
    ASTNode* symbol = find_symbol(analyzer, id);

    if (!symbol || !is_variable_type(symbol)) {
        symbol_error(" is undefined", ast->assignment.token);
    }

    return symbol;
}

static void validate_compound_assignment_target(ASTNode* ast, ASTNode* symbol)
{
    if (ast->assignment.operator.type == TokenEqual) {
        return;
    }

    if (!is_initialized(symbol)) {
        symbol_error(" is uninitialized", ast->assignment.token);
    }

    if (get_reference_type(symbol) == RefShared) {
        semantic_token_error("Cannot mutate through shared reference ", ast->assignment.token);
    }
}

static void validate_assignment_target(ASTNode* ast, ASTNode* symbol)
{
    Token token = ast->assignment.token;

    if (is_binding_node(symbol) && symbol->binding.binding_type == BindingConstant) {
        semantic_token_error("Cannot reassign constant ", token);
    }

    if (is_moved(symbol)) {
        symbol_error(" is moved", token);
    }

    if (get_reference_type(symbol) == RefNone && has_exclusive_access(symbol)) {
        binding_access_error("Cannot mutate binding ", token, " while exclusive access is active");
    }

    if (*get_shared_access_count(symbol)) {
        binding_access_error("Cannot mutate binding ", token, " while shared access is active");
    }

    Type type = get_node_data_type(symbol);
    Type type_base = get_type_representation(type);
    bool aggregate = is_aggregate_type(type_base.kind);
    bool mutates_aggregate = aggregate && ast->assignment.operator.type != TokenEqual;

    if (!mutates_aggregate && get_reference_type(symbol) == RefNone && is_binding_node(symbol)
        && symbol->binding.binding_type != BindingMutable
        && symbol->binding.binding_state != BindingUninitialized) {
        semantic_token_error("Cannot reassign fixed binding ", token);
    }
}

static void validate_assignment_type(ASTNode* ast, ASTNode* symbol)
{
    ASTNode* expression = ast->assignment.expr;
    Type expression_type = get_node_data_type(expression);
    Type binding_type = get_node_data_type(symbol);
    ReferenceType binding_reference_type = get_reference_type(symbol);
    ReferenceType expression_reference_type = get_reference_type(expression);

    if (ast->assignment.operator.type != TokenEqual && binding_reference_type == RefExclusive) {
        binding_reference_type = RefNone;
    }

    bool compatible_value = can_assign_type(
        expression_type, binding_type, expression_reference_type, binding_reference_type);

    if (compatible_value && binding_reference_type == expression_reference_type) {
        return;
    }

    if (binding_reference_type == RefNone && expression_reference_type == RefNone) {
        implicit_conversion_error(ast->assignment.token, expression_type, binding_type);
    }

    semantic_token_error("Assignment type does not match binding ", ast->assignment.token);
}

static void validate_array_compound_elements(Type left, Type right, Token token, Token operator)
{
    Type left_leaf = get_array_leaf_type(left);
    Type left_leaf_base = get_type_representation(left_leaf);
    Type right_leaf = get_array_leaf_type(right);
    bool compatible = can_assign_type(right_leaf, left_leaf, RefNone, RefNone);
    bool numeric = is_integer_type(left_leaf_base.kind) || is_float_type(left_leaf_base.kind);

    if (!compatible || !numeric) {
        semantic_error("Array compound assignment requires compatible numeric elements", token);
    }

    Type operand_type;
    Type result_type = analyze_binary_operand_types(operator, left_leaf, right_leaf, &operand_type);

    if (!types_equal(result_type, left_leaf)) {
        semantic_error("Array compound assignment cannot change element type", token);
    }
}

static void analyze_array_compound_assignment(ASTNode* ast, ASTNode* symbol)
{
    Type left = get_node_data_type(symbol);
    Type right = get_node_data_type(ast->assignment.expr);
    Type right_base = get_type_representation(right);
    Token operator = ast->assignment.operator;
    operator.type = get_assignment_binary_token(operator.type);

    bool nominal = left.kind == TypeNominal || right.kind == TypeNominal;

    if (nominal && !types_equal(left, right)) {
        semantic_error("Array compound assignment requires matching nominal types", ast->assignment.operator);
    }

    if (!is_array_type(right_base.kind) || !array_shapes_equal(left, right)) {
        semantic_error("Array compound assignment requires matching array shapes", ast->assignment.operator);
    }

    validate_array_compound_elements(left, right, ast->assignment.operator, operator);

    validate_assignment_target(ast, symbol);
    validate_compound_assignment_target(ast, symbol);
}

static void analyze_tuple_compound_assignment(Analyzer* analyzer, ASTNode* ast, ASTNode* symbol)
{
    const Vector* moves = get_tuple_moves(symbol);

    if (moves->count) {
        symbol_error(" is moved", ast->assignment.token);
    }

    Type left = get_node_data_type(symbol);
    Type right = get_node_data_type(ast->assignment.expr);
    Type right_base = get_type_representation(right);
    Token operator = ast->assignment.operator;
    operator.type = get_assignment_binary_token(operator.type);

    if (right_base.kind != TypeTuple) {
        semantic_error("Tuple compound assignment requires two tuples", ast->assignment.operator);
    }

    Type result = analyze_value_binary_types(analyzer, operator, left, right, &ast->assignment.operand_type);

    if (!types_equal(result, left)) {
        semantic_error("Tuple compound assignment cannot change element types", ast->assignment.operator);
    }
}

static Type analyze_assignment_expression(Analyzer* analyzer, ASTNode* ast, ASTNode* symbol)
{
    if (ast->assignment.operator.type == TokenEqual && is_binding_node(symbol)
        && is_initialized(symbol) && symbol->binding.reference_access_active) {
        release_reference_access(analyzer, symbol);
    }

    Type destination_type = get_node_data_type(symbol);
    ReferenceType reference = get_reference_type(symbol);

    apply_declared_type(ast->assignment.expr, destination_type, reference);
    analyze_node(analyzer, ast->assignment.expr);

    return destination_type;
}

static void validate_assignment_operator(ASTNode* ast, ASTNode* symbol)
{
    Type binding_type = get_node_representation(symbol);
    bool string_type = binding_type.kind == TypeString || binding_type.kind == TypeStringSlice;

    if (string_type && ast->assignment.operator.type != TokenEqual) {
        semantic_error("Invalid operator for string assignment", ast->assignment.operator);
    }

    if (binding_type.kind == TypeChar && ast->assignment.operator.type != TokenEqual) {
        semantic_error("Invalid operator for char assignment", ast->assignment.operator);
    }

    if (is_float_type(binding_type.kind)
        && !is_float_assignment_token(ast->assignment.operator.type)) {
        semantic_error("Invalid operands for assignment", ast->assignment.operator);
    }

    if (ast->assignment.operator.type == TokenPowerEqual && binding_type.kind != TypeI32) {
        semantic_error("Invalid operands for assignment", ast->assignment.operator);
    }
}

static void initialize_binding(Analyzer* analyzer, ASTNode* ast)
{
    ast->binding.scope = analyzer->current_scope;
    ast->binding.binding_state = BindingUninitialized;
}

static bool variable_types_match(ASTNode* ast, Type type, ReferenceType reference_type)
{
    ReferenceType declared_reference_type = ast->binding.reference_type;

    if (declared_reference_type != reference_type) {
        return false;
    }

    Type declared_type = ast->binding.type_id;

    return can_assign_type(type, declared_type, reference_type, declared_reference_type);
}

static void validate_variable_type_match(ASTNode* ast, Type type, ReferenceType reference_type)
{
    if (variable_types_match(ast, type, reference_type)) {
        return;
    }

    Type declared_type = ast->binding.type_id;
    ReferenceType declared_reference_type = ast->binding.reference_type;

    if (declared_reference_type == RefNone && reference_type == RefNone) {
        implicit_conversion_error(ast->binding.token, type, declared_type);
    }

    semantic_token_error("Initializer type does not match variable ", ast->binding.token);
}

static void resolve_variable_type(ASTNode* ast, ASTNode* expression)
{
    Type type = get_node_data_type(expression);
    Type type_base = get_type_representation(type);
    ReferenceType reference_type = get_reference_type(expression);

    if (ast->binding.type_id.kind != TypeUnknown) {
        validate_variable_type_match(ast, type, reference_type);

        return;
    }

    if (type_base.kind == TypeUnknown && expression->type == ASTFloat) {
        float_literal_requires_type_error(expression->float_literal.token);
    }

    if (type_base.kind == TypeUnknown) {
        integer_literal_requires_type_error(ast->binding.token);
    }

    ast->binding.type_id = type;
    ast->binding.reference_type = reference_type;
}

static void validate_missing_variable_initializer(ASTNode* ast)
{
    if (requires_variable_initializer(ast)) {
        semantic_token_error("Initializer required for binding ", ast->binding.token);
    }
}

static void initialize_deferred_tuple(ASTNode* ast)
{
    Type type = get_node_representation(ast);

    if (type.kind != TypeTuple || get_reference_type(ast) != RefNone) {
        return;
    }

    size_t leaves = count_type_leaves(type);

    record_tuple_move(ast, 0, leaves);
}

static void analyze_binding_initializer(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* expression = ast->binding.expr;
    bool previous = analyzer->aggregate_projection;
    bool projection = expression->type == ASTIdentifier || expression->type == ASTIndex;

    analyzer->aggregate_projection = ast->binding.destructure_count && projection;
    apply_declared_type(expression, ast->binding.type_id, ast->binding.reference_type);
    analyze_node(analyzer, expression);
    analyzer->aggregate_projection = previous;
}

static void analyze_variable_initializer(Analyzer* analyzer, ASTNode* ast, bool analyzed)
{
    ASTNode* expression = ast->binding.expr;

    if (is_none(expression)) {
        validate_missing_variable_initializer(ast);
        initialize_deferred_tuple(ast);

        return;
    }

    if (!analyzed) {
        analyze_binding_initializer(analyzer, ast);
    }

    resolve_variable_type(ast, expression);

    bool destructured = consume_destructuring_source(analyzer, ast, expression);

    if (!destructured) {
        consume_owned_value(analyzer, expression);
        set_reference_origins_from_expression(analyzer, ast, expression);
    }

    initialize_variable(ast);

    size_t count = ast->binding.destructure_count;
    Type type = get_node_representation(ast);

    if (!count) {
        return;
    }

    bool matches = type.kind == TypeTuple && type.tuple->count == count;
    matches = matches || (is_array_type(type.kind) && type.array->count == count);

    if (!matches) {
        semantic_error("Destructuring element count does not match", ast->binding.token);
    }
}

static void validate_variable_type(ASTNode* ast)
{
    Type type = get_node_representation(ast);

    if (type.kind == TypeVoid) {
        semantic_token_error("Invalid type for variable ", ast->binding.token);
    }
}

static void track_variable_reference(Analyzer* analyzer, ASTNode* ast)
{
    const Vector* ast_tuple_references = get_tuple_references(analyzer, ast);

    if (ast->binding.destructure_count) {
        return;
    }

    if ((ast->binding.reference_type == RefNone && !ast_tuple_references->count)
        || ast->binding.binding_state != BindingInitialized) {
        return;
    }

    establish_reference_access(analyzer, ast, ast->binding.expr);
}

void analyze_assignment(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* symbol = find_assignment_symbol(analyzer, ast);
    bool initializes_binding = !is_initialized(symbol);

    validate_constant_binding(analyzer, symbol, ast->assignment.token);
    validate_assignment_target(ast, symbol);
    validate_compound_assignment_target(ast, symbol);
    track_variable_read(symbol);

    Type destination_type = analyze_assignment_expression(analyzer, ast, symbol);
    destination_type = get_type_representation(destination_type);

    ast->assignment.scope = analyzer->current_scope;
    ast->assignment.symbol = symbol;
    bool compound = ast->assignment.operator.type != TokenEqual;

    if (compound && is_array_type(destination_type.kind)) {
        analyze_array_compound_assignment(ast, symbol);

        return;
    }

    if (compound && destination_type.kind == TypeTuple) {
        analyze_tuple_compound_assignment(analyzer, ast, symbol);

        return;
    }

    validate_assignment_type(ast, symbol);
    consume_owned_value(analyzer, ast->assignment.expr);
    validate_assignment_operator(ast, symbol);

    Vector* moves = get_tuple_moves(symbol);
    moves->count = 0;

    update_reference_binding(analyzer, ast, symbol, initializes_binding);
    initialize_variable(symbol);
}

void analyze_binding(Analyzer* analyzer, ASTNode* ast)
{
    StringView id = get_string_view(ast->binding.id);

    if (get_local_symbol(analyzer->current_scope, id)) {
        redefinition_error("Variable", ast->binding.token);
    }

    initialize_binding(analyzer, ast);

    resolve_named_type(analyzer, &ast->binding.type_id, &ast->binding.reference_type);

    bool analyzed = infer_variable_array_count(analyzer, ast);

    resolve_type(analyzer, &ast->binding.type_id);
    analyze_variable_initializer(analyzer, ast, analyzed);
    validate_variable_type(ast);
    set_local_symbol(analyzer->current_scope, id, ast);
    track_variable_reference(analyzer, ast);
}

void analyze_identifier(Analyzer* analyzer, ASTNode* ast)
{
    StringView id = get_string_view(ast->identifier.id);
    ASTNode* symbol = find_symbol(analyzer, id);

    if (!symbol || !is_variable_type(symbol)) {
        symbol_error(" is undefined", ast->identifier.token);
    }

    validate_constant_binding(analyzer, symbol, ast->identifier.token);

    Type type = get_node_representation(symbol);
    bool tuple_projection = analyzer->aggregate_projection && type.kind == TypeTuple;

    tuple_projection = tuple_projection && get_reference_type(symbol) == RefNone;

    if (!is_initialized(symbol) && !tuple_projection) {
        symbol_error(" is uninitialized", ast->identifier.token);
    }

    Vector* moves = get_tuple_moves(symbol);

    if (is_moved(symbol) || (moves->count && !analyzer->aggregate_projection)) {
        symbol_error(" is moved", ast->identifier.token);
    }

    if (get_reference_type(symbol) == RefNone
        && has_exclusive_access(symbol)) {
        binding_access_error("Cannot read binding ", ast->identifier.token, " while exclusive access is active");
    }

    ast->identifier.scope = analyzer->current_scope;
    ast->identifier.symbol = symbol;
    track_variable_read(symbol);
}

ASTNode* find_symbol(Analyzer* analyzer, StringView id)
{
    ASTNode* symbol = find_function_symbol(analyzer->current_scope, id);
    if (symbol) {
        return symbol;
    }

    return get_global_symbol(analyzer->current_scope, id);
}

void validate_constant_binding(Analyzer* analyzer, ASTNode* symbol, Token token)
{
    if (!analyzer->constant_scope
        || (is_binding_node(symbol) && symbol->binding.binding_type == BindingConstant)) {
        return;
    }

    Scope* scope = get_scope(symbol);

    if (scope->level > analyzer->constant_scope->level) {
        return;
    }

    fatal_token_error(token, " in constant expression", "Cannot access runtime binding ");
}

void validate_constant_mutation(ASTNode* symbol, ReferenceType type, Token token)
{
    if (type == RefExclusive && is_binding_node(symbol)
        && symbol->binding.binding_type == BindingConstant) {
        semantic_token_error("Cannot mutate constant ", token);
    }
}

void validate_constant_reference(Analyzer* analyzer, ASTNode* symbol, Token token)
{
    if (!analyzer->constant_scope || !symbol) {
        return;
    }

    Scope* scope = get_scope(symbol);
    bool called_function = analyzer->function_path != analyzer->constant_functions;

    if (scope->level > analyzer->constant_scope->level || (called_function && !is_top_level_scope(scope))) {
        return;
    }

    Token binding = token;

    if (symbol->type == ASTParameter) {
        binding = symbol->parameter.token;
    }

    if (is_binding_node(symbol)) {
        binding = symbol->binding.token;
    }

    binding.line = token.line;
    binding.column = token.column;

    fatal_token_error(binding, " in constant expression", "Cannot reference runtime binding ");
}
