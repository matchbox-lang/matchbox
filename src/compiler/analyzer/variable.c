#include "compiler/analyzer/variable.h"
#include "common/array_type.h"
#include "common/tuple_type.h"
#include "compiler/analyzer/aggregate_reference.h"
#include "compiler/analyzer/array.h"
#include "compiler/analyzer/enum.h"
#include "compiler/analyzer/expression.h"
#include "compiler/analyzer/index.h"
#include "compiler/analyzer/ownership.h"
#include "compiler/analyzer/reference.h"
#include "compiler/analyzer/tuple.h"
#include "compiler/analyzer/type.h"
#include "compiler/analyzer/type_declaration.h"
#include "compiler/analyzer/validation.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/control_flow.h"
#include "compiler/ast/match.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/lexer/token.h"
#include "compiler/cleanup.h"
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
    if (ast->assignment.static_field) {
        return ast->assignment.static_field;
    }

    ASTNode* symbol = find_symbol(analyzer, ast->assignment.token);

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

static void validate_assignment_rebinding(ASTNode* ast, ASTNode* symbol, ReferenceType reference)
{
    bool compound = ast->assignment.operator.type != TokenEqual;
    bool fixed_parameter = is_parameter(symbol) && !is_variable_parameter(symbol);

    if (!compound && fixed_parameter && reference != RefNone) {
        semantic_token_error("Cannot reassign fixed parameter ", ast->assignment.token);
    }

    if (!is_binding_node(symbol) || symbol->binding.binding_state == BindingUninitialized) {
        return;
    }

    if (symbol->binding.binding_type == BindingReadonly) {
        semantic_error("Cannot mutate readonly field", ast->assignment.token);
    }

    Type type = get_node_representation(symbol);
    bool mutates_aggregate = compound && is_aggregate_type(type.kind);

    if (!mutates_aggregate && symbol->binding.binding_type != BindingMutable) {
        semantic_token_error("Cannot reassign fixed binding ", ast->assignment.token);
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

    ReferenceType reference = get_reference_type(symbol);
    bool variable_reference = is_variable_reference(symbol);
    Type type = get_node_representation(symbol);
    bool check_access = reference == RefNone || variable_reference || type.kind == TypeEnum;

    if (check_access && has_exclusive_access(symbol)) {
        binding_access_error("Cannot mutate binding ", token, " while exclusive access is active");
    }

    if (*get_shared_access_count(symbol)) {
        binding_access_error("Cannot mutate binding ", token, " while shared access is active");
    }

    validate_assignment_rebinding(ast, symbol, reference);
}

static ReferenceType get_assignment_reference(ASTNode* ast, ASTNode* symbol)
{
    ReferenceType reference = get_reference_type(symbol);

    if (is_variable_reference(symbol)) {
        return RefNone;
    }

    if (ast->assignment.operator.type != TokenEqual && reference == RefExclusive) {
        return RefNone;
    }

    return reference;
}

static void validate_assignment_type(ASTNode* ast, ASTNode* symbol, Type binding_type)
{
    ASTNode* expression = ast->assignment.expr;
    Type expression_type = get_node_data_type(expression);
    ReferenceType binding_reference_type = get_assignment_reference(ast, symbol);
    ReferenceType expression_reference_type = get_reference_type(expression);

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

static void analyze_aggregate_compound_assignment(Analyzer* analyzer, ASTNode* ast, ASTNode* symbol)
{
    validate_assignment_target(ast, symbol);
    validate_compound_assignment_target(ast, symbol);

    const Vector* moves = get_missing_leaves(symbol);

    if (moves->count) {
        symbol_error(" is moved", ast->assignment.token);
    }

    Type left = get_node_data_type(symbol);

    if (has_readonly_field(left)) {
        semantic_error("Cannot mutate readonly field", ast->assignment.operator);
    }

    Type left_base = get_type_representation(left);
    Type right = get_node_data_type(ast->assignment.expr);
    Type right_base = get_type_representation(right);
    Token operator = ast->assignment.operator;
    operator.type = get_assignment_binary_token(operator.type);

    if (left_base.kind != right_base.kind) {
        semantic_error("Compound assignment requires two arrays or two tuples", ast->assignment.operator);
    }

    Type result = analyze_value_binary_types(analyzer, operator, left, right, &ast->assignment.operand_type);

    if (!types_equal(result, left)) {
        semantic_error("Compound assignment cannot change element types", ast->assignment.operator);
    }

    if (get_reference_type(symbol) != RefNone) {
        Type replaced_type = get_array_leaf_type(left_base);

        validate_reference_replacement(replaced_type, ast->assignment.operator, false);
    }

    mark_address_taken(symbol);
}

static void analyze_assignment_operand(Analyzer* analyzer, ASTNode* ast, Type type, ReferenceType reference)
{
    ASTNode* expression = ast->assignment.expr;

    Type base = get_type_representation(type);
    bool compound = ast->assignment.operator.type != TokenEqual;
    if (compound && is_aggregate_type(base.kind)) {
        analyze_compound_operand(analyzer, expression, type, reference);

        return;
    }

    analyze_node_as(analyzer, expression, type, reference);
}

static ValueMember get_assignment_destination(ASTNode* symbol)
{
    Type type = get_node_data_type(symbol);
    ReferenceType reference = get_reference_type(symbol);

    if (is_variable_reference(symbol)) {
        type = get_reference_target_type(type);
        reference = RefNone;
    }

    return (ValueMember){type, reference, 0};
}

static Type analyze_assignment_expression(Analyzer* analyzer, ASTNode* ast, ASTNode* symbol)
{
    bool reassigns_binding = ast->assignment.operator.type == TokenEqual && is_binding_node(symbol);
    bool variable_reference = is_variable_reference(symbol);

    if (reassigns_binding && !variable_reference && symbol->binding.reference_access_active) {
        release_reference_access(analyzer, symbol);
    }

    ValueMember destination = get_assignment_destination(symbol);
    analyze_assignment_operand(analyzer, ast, destination.type, destination.reference);

    return destination.type;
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

static void validate_variable_reference_assignment(Analyzer* analyzer, ASTNode* ast, ASTNode* symbol)
{
    validate_assignment_target(ast, symbol);

    const Vector* references = get_aggregate_references(analyzer, symbol);

    if (references->count) {
        semantic_error("Cannot change reference origins through an aggregate reference", ast->assignment.token);
    }
}

static void analyze_string_append(ASTNode* ast, ASTNode* symbol, Type destination_type)
{
    Type right = get_node_data_type(ast->assignment.expr);
    Token operator = ast->assignment.operator;
    operator.type = TokenPlus;

    analyze_binary_operand_types(operator, destination_type, right, &ast->assignment.operand_type);
    validate_assignment_target(ast, symbol);

    if (get_reference_type(symbol) == RefNone) {
        return;
    }

    validate_reference_replacement(destination_type, ast->assignment.operator, false);
}

static void complete_assignment(Analyzer* analyzer, ASTNode* ast, Type destination_type, bool initializes_binding)
{
    ASTNode* symbol = ast->assignment.symbol;

    validate_assignment_type(ast, symbol, destination_type);

    Type type = get_type_representation(destination_type);
    bool replaces_referent = is_variable_reference(symbol);

    if (replaces_referent) {
        validate_variable_reference_assignment(analyzer, ast, symbol);
        validate_reference_replacement(type, ast->assignment.operator, true);
    }

    bool transfers_allocation = replaces_referent && get_cleanup_type(type) == CleanupAllocation;
    bool direct = get_reference_type(symbol) == RefNone;
    ASTNode* expression = ast->assignment.expr;

    if (direct && ast->assignment.operator.type == TokenEqual) {
        consume_direct_binding_value(analyzer, expression);
    } else if (direct || transfers_allocation) {
        consume_transferred_value(analyzer, expression);
    } else {
        consume_owned_value(analyzer, expression);
    }

    validate_assignment_operator(ast, symbol);

    if (replaces_referent) {
        return;
    }

    Vector* moves = get_missing_leaves(symbol);
    moves->count = 0;

    update_reference_binding(analyzer, ast, symbol, initializes_binding);
    initialize_variable(symbol);
}

static void initialize_binding(Analyzer* analyzer, ASTNode* ast)
{
    Scope* root = analyzer->top_level->compound.scope;
    bool local_static = ast->binding.is_static && !is_top_level_scope(analyzer->current_scope);

    if (local_static && is_none(ast->binding.expr)) {
        semantic_token_error("Initializer required for local static binding ", ast->binding.token);
    }
    
    ast->binding.scope = ast->binding.is_static ? root : analyzer->current_scope;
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

    if (!is_inline_aggregate(type.kind) || get_reference_type(ast) != RefNone) {
        return;
    }

    size_t leaves = count_type_leaves(type);

    mark_leaves_missing(ast, 0, leaves);
}

static ASTNode* get_destructuring_target(Analyzer* analyzer, size_t index)
{
    return analyzer->current_nodes->data[analyzer->next_node + index];
}

static bool has_assignment_target(Analyzer* analyzer, size_t index, ASTNode* symbol)
{
    bool found = false;

    for (size_t i = 0; i < index && !found; i++) {
        ASTNode* previous = get_destructuring_target(analyzer, i);
        found = previous->type == ASTAssignment && previous->assignment.symbol == symbol;
    }

    return found;
}

static bool prepare_destructuring_target(Analyzer* analyzer, size_t index)
{
    ASTNode* target = get_destructuring_target(analyzer, index);

    if (is_none(target)) {
        return false;
    }

    if (is_binding_node(target)) {
        return target->binding.type_id.kind != TypeUnknown;
    }

    ASTNode* symbol = find_assignment_symbol(analyzer, target);

    if (has_assignment_target(analyzer, index, symbol)) {
        semantic_token_error("Duplicate assignment target ", target->assignment.token);
    }

    validate_assignment_target(target, symbol);
    target->assignment.symbol = symbol;

    return true;
}

static bool prepare_destructuring_targets(Analyzer* analyzer, size_t count)
{
    bool annotated = false;

    for (size_t i = 0; i < count; i++) {
        bool typed = prepare_destructuring_target(analyzer, i);
        annotated = annotated || typed;
    }

    return annotated;
}

static void apply_destructuring_annotations(Analyzer* analyzer, ASTNode* expression, size_t count)
{
    if (!expression) {
        return;
    }

    if (expression->type == ASTPrefix && expression->prefix.operator.type == TokenKeywordConst) {
        apply_destructuring_annotations(analyzer, expression->prefix.expr, count);

        return;
    }

    if (is_tuple_literal(expression)) {
        apply_tuple_annotations(analyzer, expression, count);

        return;
    }

    if (expression->type == ASTArray) {
        apply_array_annotations(analyzer, expression, count);

        return;
    }

    if (expression->type == ASTCompound) {
        ASTNode* result = get_branch_result(expression);
        apply_destructuring_annotations(analyzer, result, count);

        return;
    }

    if (expression->type == ASTConditional) {
        apply_destructuring_annotations(analyzer, expression->conditional.then_branch, count);
        apply_destructuring_annotations(analyzer, expression->conditional.else_branch, count);

        return;
    }

    if (expression->type != ASTMatch) {
        return;
    }

    for (size_t i = 0; i < expression->match.arms.count; i++) {
        MatchArm* arm = expression->match.arms.data[i];
        apply_destructuring_annotations(analyzer, arm->branch, count);
    }
}

static void analyze_binding_initializer(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* expression = ast->binding.expr;
    bool previous = analyzer->aggregate_projection;
    bool projection = expression->type == ASTIdentifier || expression->type == ASTIndex;
    size_t count = ast->binding.destructure_count;

    if (prepare_destructuring_targets(analyzer, count)) {
        apply_destructuring_annotations(analyzer, expression, count);
    }

    analyzer->aggregate_projection = count && projection;
    analyze_node_as(analyzer, expression, ast->binding.type_id, ast->binding.reference_type);
    analyzer->aggregate_projection = previous;
}

static void validate_destructuring_source(ASTNode* binding)
{
    size_t expected = binding->binding.destructure_count;

    if (!expected) {
        return;
    }

    Token token = binding->binding.token;
    Type type = get_node_representation(binding);

    if (type.kind != TypeTuple && !is_array_type(type.kind)) {
        const char* name = get_data_type_name(type);
        fatal_source_error(token.line, token.column, "Destructuring requires a tuple or array, found %s", name);
    }

    size_t actual = type.kind == TypeTuple ? type.tuple->count : type.array->count;

    if (actual != expected) {
        fatal_source_error(token.line, token.column, "Expected %zu values for destructuring, found %zu", expected, actual);
    }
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
    validate_destructuring_source(ast);

    bool destructured = consume_destructuring_source(analyzer, ast, expression);

    if (!destructured) {
        consume_direct_binding_value(analyzer, expression);
        set_reference_origins_from_expression(analyzer, ast, expression);
    }

    initialize_variable(ast);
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
    const Vector* ast_aggregate_references = get_aggregate_references(analyzer, ast);

    if (ast->binding.destructure_count) {
        return;
    }

    if ((ast->binding.reference_type == RefNone && !ast_aggregate_references->count)
        || ast->binding.binding_state != BindingInitialized) {
        return;
    }

    establish_reference_access(analyzer, ast, ast->binding.expr);
}

void analyze_assignment(Analyzer* analyzer, ASTNode* ast)
{
    bool grouped = ast->assignment.grouped;
    ASTNode* symbol = grouped ? ast->assignment.symbol : find_assignment_symbol(analyzer, ast);

    // Group targets were checked before their previous values could move into the source
    if (grouped && is_moved(symbol)) {
        set_moved_state(symbol, false);
    }

    bool initializes_binding = !is_initialized(symbol);
    bool compound = ast->assignment.operator.type != TokenEqual;
    bool reassigns_reference = !compound && get_reference_type(symbol) != RefNone;
    Scope* scope = get_scope(symbol);
    bool global = scope && is_top_level_scope(scope);

    validate_constant_binding(analyzer, symbol, ast->assignment.token);
    validate_assignment_target(ast, symbol);

    if (analyzer->function && global && reassigns_reference) {
        binding_access_error("Cannot reassign global reference ", ast->assignment.token, " from a function");
    }

    validate_compound_assignment_target(ast, symbol);
    track_variable_read(symbol);

    Type destination_type = analyze_assignment_expression(analyzer, ast, symbol);
    Type base = get_type_representation(destination_type);

    ast->assignment.scope = analyzer->current_scope;
    ast->assignment.symbol = symbol;
    bool aggregate = is_aggregate_type(base.kind);
    bool transparent = base.kind == TypeTuple && base.tuple->transparent;

    if (compound && transparent && forward_compound_assignment(analyzer, ast)) {
        return;
    }

    if (compound && !aggregate) {
        forward_operand(analyzer, ast->assignment.expr, ast->assignment.token, destination_type);
    }

    if (compound && aggregate) {
        analyze_aggregate_compound_assignment(analyzer, ast, symbol);

        return;
    }

    bool appends_string = base.kind == TypeString && ast->assignment.operator.type == TokenPlusEqual;
    if (appends_string) {
        analyze_string_append(ast, symbol, destination_type);

        return;
    }

    complete_assignment(analyzer, ast, destination_type, initializes_binding);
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

void analyze_identifier(Analyzer* analyzer, ASTNode* ast, Type expected)
{
    ASTNode* field = ast->identifier.static_field;
    ASTNode* symbol = field ? field : find_symbol(analyzer, ast->identifier.token);

    if (resolve_unqualified_variant(analyzer, ast, symbol, expected)) {
        return;
    }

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

    Vector* moves = get_missing_leaves(symbol);

    if (is_moved(symbol) || (moves->count && !analyzer->aggregate_projection)) {
        symbol_error(" is moved", ast->identifier.token);
    }

    bool check_access = get_reference_type(symbol) == RefNone || type.kind == TypeEnum;

    if (check_access && has_exclusive_access(symbol)) {
        binding_access_error("Cannot read binding ", ast->identifier.token, " while exclusive access is active");
    }

    ast->identifier.scope = analyzer->current_scope;
    ast->identifier.symbol = symbol;
    track_variable_read(symbol);
}

ASTNode* find_symbol(Analyzer* analyzer, Token token)
{
    StringView id = create_string_view(token.chars, token.length);
    ASTNode* symbol = find_function_symbol(analyzer->current_scope, id);

    if (symbol) {
        return symbol;
    }

    const Scope* file = get_file_scope(analyzer->current_scope);

    return get_symbol(file, token);
}

static ASTNode* get_type_member_owner(Scope* scope, ASTNode* ast)
{
    ASTNode* target = ast->index.target;

    if (!ast->index.field_name.length || !is_identifier(target)) {
        return NULL;
    }

    return get_symbol(scope, target->identifier.token);
}

static ASTNode* resolve_static_field(ASTNode* owner, Token token)
{
    StringObject* id = create_static_field_id(owner->type_declaration.id, token);
    StringView key = get_string_view(id);
    ASTNode* field = get_local_symbol(owner->type_declaration.scope, key);

    free_string_object(id);

    if (!field) {
        symbol_error(" is not a static field", token);
    }

    return field;
}

ValueMember resolve_destructuring_target(Analyzer* analyzer, size_t index, ASTNode* value)
{
    ASTNode* target = get_destructuring_target(analyzer, index);

    if (is_none(target)) {
        return (ValueMember){0};
    }

    if (target->type == ASTAssignment) {
        return get_assignment_destination(target->assignment.symbol);
    }

    Type* type = &target->binding.type_id;
    resolve_named_type(analyzer, type, &target->binding.reference_type);

    if (has_inferred_dimensions(*type) && !infer_literal_dimensions(target, value)) {
        return (ValueMember){0};
    }

    resolve_type(analyzer, type);

    return (ValueMember){*type, target->binding.reference_type, 0};
}

void resolve_type_member(Analyzer* analyzer, ASTNode* ast, Type expected)
{
    ASTNode* owner = get_type_member_owner(analyzer->current_scope, ast);

    if (!is_type_declaration(owner)) {
        return;
    }

    if (ast->type == ASTIndex && resolve_enum_owner(analyzer, owner)) {
        resolve_variant(analyzer, ast, ast->index.token, owner, expected);

        return;
    }

    ASTNode* field = resolve_static_field(owner, ast->index.token);

    convert_static_field(ast, field);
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
