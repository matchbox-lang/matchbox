#include "compiler/analyzer/tuple.h"
#include "common/tuple_type.h"
#include "compiler/analyzer/array.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/expression.h"
#include "compiler/analyzer/ownership.h"
#include "compiler/analyzer/reference.h"
#include "compiler/analyzer/tuple_reference.h"
#include "compiler/analyzer/type.h"
#include "compiler/analyzer/type_alias.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/function.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"

static size_t get_tuple_binding_offset(ASTNode* ast);

static Type analyze_tuple_binary_element(Analyzer* analyzer, Token operator, TupleElement left, TupleElement right,
    Type* operand_type)
{
    if (left.reference != RefNone || right.reference != RefNone) {
        semantic_error("Tuple binary operators require value elements", operator);
    }

    if (is_array_type(left.type.kind) || is_array_type(right.type.kind)) {
        return analyze_array_binary_types(analyzer, operator, left.type, right.type, operand_type);
    }

    if (left.type.kind == TypeTuple || right.type.kind == TypeTuple) {
        return analyze_tuple_binary(analyzer, operator, left.type, right.type, operand_type);
    }

    if (is_slice_type(left.type.kind) || is_slice_type(right.type.kind)) {
        semantic_error("Tuple binary operators do not support slice elements", operator);
    }

    Type result = analyze_binary_operand_types(operator, left.type, right.type, operand_type);

    if (result.kind == TypeString) {
        *operand_type = result;
    }

    return result;
}

Type analyze_tuple_binary(Analyzer* analyzer, Token operator, Type left, Type right, Type* operand_type)
{
    bool equality = is_equality_token(operator.type);
    bool broadcast = left.kind != TypeTuple || right.kind != TypeTuple;

    if (broadcast && equality) {
        semantic_error("Tuple binary operators require two tuples", operator);
    }

    bool same_shape = broadcast || tuple_shapes_equal(left, right);

    if (!same_shape && !equality) {
        semantic_error("Tuple binary operators require matching shapes", operator);
    }

    if (!same_shape) {
        *operand_type = (Type){.kind = TypeUnknown};

        return (Type){.kind = TypeBool};
    }

    Type shape = left.kind == TypeTuple ? left : right;
    TupleType* tuple = create_tuple_type(shape.tuple->count);
    TupleType* operands = create_tuple_type(shape.tuple->count);

    push_vector_item(&analyzer->tuple_types, tuple);
    push_vector_item(&analyzer->tuple_types, operands);

    for (size_t i = 0; i < tuple->count; i++) {
        TupleElement left_element = get_tuple_operand_element(left, i);
        TupleElement right_element = get_tuple_operand_element(right, i);
        tuple->elements[i].type = analyze_tuple_binary_element(
            analyzer, operator, left_element, right_element, &operands->elements[i].type);
        tuple->elements[i].name = shape.tuple->elements[i].name;
        operands->elements[i].name = shape.tuple->elements[i].name;
        tuple->elements[i].reference = RefNone;
        operands->elements[i].reference = RefNone;
    }

    layout_tuple_type(tuple);
    layout_tuple_type(operands);

    *operand_type = (Type){.kind = TypeTuple, .tuple = operands};

    if (equality) {
        return (Type){.kind = TypeBool};
    }

    return (Type){.kind = TypeTuple, .tuple = tuple};
}

static void validate_tuple_prefix_element(Token operator, TupleElement element)
{
    if (element.reference != RefNone) {
        semantic_error("Tuple prefix operators require value elements", operator);
    }

    validate_prefix_operand_type(operator, element.type);
}

void validate_tuple_prefix(Token operator, Type type)
{
    for (size_t i = 0; i < type.tuple->count; i++) {
        validate_tuple_prefix_element(operator, type.tuple->elements[i]);
    }
}

static bool apply_tuple_move_effect(Analyzer* analyzer, ASTNode* symbol, const TupleMoveEffect* move)
{
    if (move->symbol != symbol) {
        return false;
    }

    if (move->restores) {
        forget_tuple_moves(symbol, move->offset, 1);

        return true;
    }

    remove_tuple_references(analyzer, symbol, move->offset, 1);
    record_tuple_move(symbol, move->offset, 1);

    return true;
}

bool apply_tuple_move_effects(Analyzer* analyzer, ASTNode* symbol, const FunctionArrayEffects* effects)
{
    bool partial = false;

    for (size_t i = 0; i < effects->tuple_moves.count; i++) {
        bool applied = apply_tuple_move_effect(analyzer, symbol, effects->tuple_moves.data[i]);
        partial = partial || applied;
    }

    return partial;
}

void analyze_tuple_copy(Analyzer* analyzer, ASTNode* ast, ASTNode* argument, Token token)
{
    Type type = get_node_data_type(argument);
    size_t slots = get_value_slot_count(type);

    if (has_exclusive_tuple_reference(type)) {
        semantic_error("Cannot copy a tuple containing an exclusive reference", token);
    }

    copy_tuple_references(analyzer, ast, argument, 0, 0, slots);
}

void resolve_tuple_type(Analyzer* analyzer, Type* type)
{
    if (type->kind != TypeTuple || type->tuple->resolved) {
        return;
    }

    TupleType* tuple = (TupleType*)type->tuple;

    for (size_t i = 0; i < tuple->count; i++) {
        TupleElement* element = &tuple->elements[i];

        resolve_named_type(analyzer, &element->type, &element->reference);
        resolve_type(analyzer, &element->type);
    }

    layout_tuple_type(tuple);
    push_vector_item(&analyzer->tuple_types, tuple);
}

static void analyze_tuple_element(Analyzer* analyzer, ASTNode* ast, TupleElement* element, Type expected,
    ReferenceType reference, Token token)
{
    apply_declared_type(ast, expected, reference);
    analyze_node(analyzer, ast);

    element->type = get_node_data_type(ast);
    element->reference = get_reference_type(ast);
    bool compatible = types_equal(element->type, expected);
    compatible = compatible || can_implicitly_widen_type(element->type.kind, expected.kind);

    if (element->type.kind == TypeVoid || element->type.kind == TypeUnknown) {
        semantic_error("Invalid tuple element type", token);
    }

    if (expected.kind != TypeUnknown && (!compatible || element->reference != reference)) {
        semantic_error("Tuple element type does not match", token);
    }

    if (expected.kind != TypeUnknown) {
        element->type = expected;
    }

    consume_array(analyzer, ast);
}

static TupleElement get_expected_tuple_element(Type type, size_t index)
{
    if (type.kind == TypeTuple) {
        return type.tuple->elements[index];
    }

    return (TupleElement){.type = {.kind = TypeUnknown}, .reference = RefNone};
}

static void analyze_named_tuple_element(Analyzer* analyzer, ASTNode* ast, TupleType* tuple, Type declared, size_t index)
{
    TupleElement expected = get_expected_tuple_element(declared, index);
    StringView name = get_tuple_literal_field_name(ast, index);
    StringView first = get_tuple_literal_field_name(ast, 0);
    bool same_name = string_views_equal(name, expected.name);

    if ((name.length != 0) != (first.length != 0)) {
        semantic_error("Cannot mix named and positional tuple fields", ast->tuple.token);
    }

    if (declared.kind == TypeTuple && name.length && !same_name) {
        semantic_error("Tuple field name does not match its type", ast->tuple.token);
    }

    tuple->elements[index].name = name;

    if (declared.kind == TypeTuple) {
        tuple->elements[index].name = expected.name;
    }

    analyze_tuple_element(analyzer, ast->tuple.elements.data[index], &tuple->elements[index],
        expected.type, expected.reference, ast->tuple.token);
}

void analyze_tuple(Analyzer* analyzer, ASTNode* ast)
{
    resolve_type(analyzer, &ast->tuple.type_id);

    size_t count = ast->tuple.elements.count;
    Type declared = ast->tuple.type_id;

    if (declared.kind != TypeUnknown && (declared.kind != TypeTuple || declared.tuple->count != count)) {
        semantic_error("Tuple element count does not match its type", ast->tuple.token);
    }

    TupleType* tuple = create_tuple_type(count);

    for (size_t i = 0; i < count; i++) {
        analyze_named_tuple_element(analyzer, ast, tuple, declared, i);
    }

    layout_tuple_type(tuple);
    push_vector_item(&analyzer->tuple_types, tuple);

    if (!tuple_field_names_valid(tuple)) {
        semantic_error("Tuple fields must have unique names and cannot mix named and positional fields", ast->tuple.token);
    }

    ast->tuple.type_id = (Type){.kind = TypeTuple, .tuple = tuple};

    for (size_t i = 0; i < count; i++) {
        collect_tuple_element_references(analyzer, ast, ast->tuple.elements.data[i], tuple->elements[i]);
    }
}

void analyze_tuple_index(Analyzer* analyzer, ASTNode* ast, Type type, uint64_t value)
{
    Type index_type = get_node_data_type(ast->index.index);
    bool integer = is_integer_type(index_type.kind);

    if (!integer || get_reference_type(ast->index.index) != RefNone) {
        semantic_error("Tuple index requires a compile-time integer", ast->index.token);
    }

    if (!ast->index.constant) {
        semantic_error("Tuple index must be a compile-time constant", ast->index.token);
    }

    if (value >= type.tuple->count) {
        semantic_error("Tuple index is out of bounds", ast->index.token);
    }

    ast->index.position = (size_t)value;
    TupleElement element = type.tuple->elements[value];
    ast->index.type_id = element.type;

    if (!analyzer->tuple_projection || element.reference != RefNone || element.type.kind != TypeTuple) {
        validate_tuple_projection(ast);
    }

    size_t slots = get_value_slot_count(element.type);

    copy_tuple_references(analyzer, ast, ast->index.array, element.offset, 0, slots);

    const Vector* ast_tuple_references = get_tuple_references(analyzer, ast);

    for (size_t i = 0; element.reference != RefNone && i < ast_tuple_references->count; i++) {
        TupleReference* access = ast_tuple_references->data[i];

        add_reference_origin(&ast->index.reference_origins, access->origin);
    }
}

static bool tuple_references_conflict(const TupleReference* previous, TupleReference access)
{
    bool exclusive = previous->reference == RefExclusive || access.reference == RefExclusive;

    return previous->origin == access.origin && exclusive;
}

static void validate_tuple_reference(Analyzer* analyzer, ASTNode* ast, TupleReference access)
{
    const Vector* ast_tuple_references = get_tuple_references(analyzer, ast);
    size_t index = 0;

    while (index < ast_tuple_references->count
        && !tuple_references_conflict(ast_tuple_references->data[index], access)) {
        index++;
    }

    if (index == ast_tuple_references->count) {
        return;
    }

    Token token = ast->tuple.token;

    if (is_variable_definition(ast)) {
        token = ast->variable_definition.token;
    }

    semantic_error("Conflicting references in tuple", token);
}

static void transfer_tuple_reference_variable(Analyzer* analyzer, ASTNode* expression)
{
    ASTNode* source = expression->variable.symbol;
    bool active = is_variable_definition(source) && source->variable_definition.reference_access_active;

    if (active) {
        release_reference_access(analyzer, source);
    }

    transfer_exclusive_reference(expression);
}

static void transfer_tuple_reference(Analyzer* analyzer, ASTNode* expression, ReferenceType reference)
{
    if (reference != RefExclusive) {
        return;
    }

    if (expression->type == ASTVariable) {
        transfer_tuple_reference_variable(analyzer, expression);

        return;
    }

    if (expression->type == ASTIndex) {
        consume_tuple_element(analyzer, expression);
    }
}

void collect_tuple_element_references(Analyzer* analyzer, ASTNode* tuple, ASTNode* expression, TupleElement element)
{
    if (element.reference == RefNone) {
        size_t slots = get_value_slot_count(element.type);

        copy_tuple_references(analyzer, tuple, expression, 0, element.offset, slots);

        return;
    }

    transfer_tuple_reference(analyzer, expression, element.reference);

    const Vector* carried = get_tuple_references(analyzer, expression);

    if (carried->count) {
        size_t slots = get_tuple_element_slot_count(element);

        copy_tuple_references(analyzer, tuple, expression, 0, element.offset, slots);

        return;
    }

    Vector* origins = get_reference_origins_from_expression(expression);

    for (size_t i = 0; i < origins->count; i++) {
        TupleReference access = {origins->data[i], element.reference, element.offset, SIZE_MAX};

        validate_tuple_reference(analyzer, tuple, access);
        add_tuple_reference(analyzer, tuple, access);
    }

}

void set_tuple_binding_references(Analyzer* analyzer, ASTNode* binding, ASTNode* expression)
{
    Type type = get_node_data_type(binding);

    ReferenceType reference = get_reference_type(binding);
    const Vector* carried = get_tuple_references(analyzer, expression);

    if (type.kind != TypeTuple && (reference == RefNone || !carried->count)) {
        return;
    }

    size_t slots = get_value_slot_count(type);

    clear_tuple_references(analyzer, binding);
    copy_tuple_references(analyzer, binding, expression, 0, 0, slots);
}

static void activate_tuple_element_access(ASTNode* binding, TupleReference* access)
{
    Scope* origin_scope = get_scope(access->origin);
    Scope* scope = get_scope(binding);

    if (origin_scope && scope && origin_scope->level > scope->level) {
        semantic_error("Tuple reference cannot outlive its underlying storage", binding->variable_definition.token);
    }

    validate_reference_binding_access(access->origin, access->reference, binding->variable_definition.token);

    if (access->reference == RefShared) {
        (*get_shared_access_count(access->origin))++;

        return;
    }

    set_exclusive_access(access->origin, true);
}

void activate_tuple_access(Analyzer* analyzer, ASTNode* binding)
{
    const Vector* binding_tuple_references = get_tuple_references(analyzer, binding);

    if (!binding_tuple_references->count) {
        return;
    }

    for (size_t i = 0; i < binding_tuple_references->count; i++) {
        activate_tuple_element_access(binding, binding_tuple_references->data[i]);
    }

    binding->variable_definition.reference_access_active = true;
}

static void release_tuple_element_access(TupleReference* access)
{
    if (access->reference == RefShared) {
        (*get_shared_access_count(access->origin))--;

        return;
    }

    set_exclusive_access(access->origin, false);
}

void release_tuple_access(Analyzer* analyzer, ASTNode* binding)
{
    const Vector* binding_tuple_references = get_tuple_references(analyzer, binding);

    for (size_t i = 0; i < binding_tuple_references->count; i++) {
        release_tuple_element_access(binding_tuple_references->data[i]);
    }

    binding->variable_definition.reference_access_active = false;
}

static void initialize_tuple_parameter_element(Analyzer* analyzer, ASTNode* parameter, TupleElement element,
    size_t offset)
{
    size_t position = offset + element.offset;

    if (element.reference != RefNone) {
        TupleReference access = {parameter, element.reference, position, position};

        add_tuple_reference(analyzer, parameter, access);

        return;
    }

    initialize_tuple_parameter(analyzer, parameter, element.type, position);
}

void initialize_tuple_parameter(Analyzer* analyzer, ASTNode* parameter, Type type, size_t offset)
{
    if (type.kind != TypeTuple) {
        return;
    }

    for (size_t i = 0; i < type.tuple->count; i++) {
        initialize_tuple_parameter_element(analyzer, parameter, type.tuple->elements[i], offset);
    }
}

static bool is_tuple_return_reference(TupleReference access)
{
    if (get_reference_type(access.origin) != RefNone) {
        return true;
    }

    Type type = get_node_data_type(access.origin);

    return type.kind == TypeTuple && access.origin_offset != SIZE_MAX;
}

static void validate_tuple_return_reference(TupleReference access, Token token)
{
    Scope* scope = get_scope(access.origin);
    bool parameter = is_parameter(access.origin);
    bool reference = is_tuple_return_reference(access);
    bool global = scope && is_top_level_scope(scope);

    if (!global && !(parameter && reference)) {
        semantic_error("Cannot return tuple containing a reference to local storage", token);
    }
}

void track_tuple_return(Analyzer* analyzer, ASTNode* ast)
{
    ASTNode* expression = ast->return_statement.expr;
    const Vector* references = get_tuple_references(analyzer, expression);
    ASTNode* function = analyzer->function;

    for (size_t i = 0; i < references->count; i++) {
        TupleReference access = *(TupleReference*)references->data[i];

        validate_tuple_return_reference(access, ast->return_statement.token);
        add_tuple_reference(analyzer, function, access);
    }
}

static ASTNode* find_tuple_origin_argument(ASTNode* caller, ASTNode* callee, ASTNode* origin)
{
    Vector* params = &callee->function_definition.params;
    size_t index = 0;

    while (index < params->count && params->data[index] != origin) {
        index++;
    }

    if (index == params->count) {
        return NULL;
    }

    return caller->function_call.args.data[index];
}

static void resolve_tuple_call_reference(Analyzer* analyzer, ASTNode* caller, ASTNode* callee, TupleReference access)
{
    ASTNode* argument = find_tuple_origin_argument(caller, callee, access.origin);

    if (!argument) {
        add_tuple_reference(analyzer, caller, access);

        return;
    }

    Type type = get_node_data_type(argument);

    if (type.kind == TypeTuple && get_reference_type(argument) == RefNone) {
        copy_tuple_references(analyzer, caller, argument, access.origin_offset, access.offset, 1);

        return;
    }

    access.origin = get_argument_reference_origin(argument);

    if (access.origin) {
        add_tuple_reference(analyzer, caller, access);
    }
}

static void set_tuple_call_reference_origins(Analyzer* analyzer, ASTNode* caller)
{
    const Vector* caller_tuple_references = get_tuple_references(analyzer, caller);

    if (get_reference_type(caller) == RefNone) {
        return;
    }

    Vector* origins = get_reference_origins(caller);

    for (size_t i = 0; i < caller_tuple_references->count; i++) {
        TupleReference* access = caller_tuple_references->data[i];

        add_reference_origin(origins, access->origin);
    }
}

void set_tuple_call_references(Analyzer* analyzer, ASTNode* caller, ASTNode* callee)
{
    const Vector* callee_tuple_references = get_tuple_references(analyzer, callee);

    for (size_t i = 0; i < callee_tuple_references->count; i++) {
        TupleReference access = *(TupleReference*)callee_tuple_references->data[i];

        resolve_tuple_call_reference(analyzer, caller, callee, access);
    }

    set_tuple_call_reference_origins(analyzer, caller);
}

static size_t get_tuple_binding_offset(ASTNode* ast)
{
    if (ast->type != ASTIndex && ast->type != ASTIndexAssignment) {
        return 0;
    }

    Type type = get_node_data_type(ast->index.array);

    if (type.kind != TypeTuple || get_reference_type(ast->index.array) != RefNone) {
        semantic_error("Cannot change reference origins through a tuple reference", ast->index.token);
    }

    size_t offset = get_tuple_binding_offset(ast->index.array);

    return offset + type.tuple->elements[ast->index.position].offset;
}

static void update_tuple_index_references(Analyzer* analyzer, ASTNode* ast)
{
    if (ast->index.operator.type != TokenEqual) {
        return;
    }

    ASTNode* owner = get_root_binding(ast->index.array);
    const Vector* replacement = get_tuple_references(analyzer, ast->index.value);
    const Vector* previous = get_tuple_references(analyzer, ast->index.array);

    if (!previous->count && !replacement->count && get_reference_type(ast) == RefNone) {
        return;
    }

    Type owner_type = get_node_data_type(owner);

    if (!is_variable_definition(owner) || owner_type.kind != TypeTuple || get_reference_type(owner) != RefNone) {
        semantic_error("Cannot change reference origins through a tuple reference", ast->index.token);
    }

    size_t offset = get_tuple_binding_offset(ast);
    Type type = get_node_data_type(ast->index.array);
    TupleElement element = type.tuple->elements[ast->index.position];
    size_t slots = get_tuple_element_slot_count(element);
    element.offset = offset;

    if (owner->variable_definition.reference_access_active) {
        release_reference_access(analyzer, owner);
    }

    remove_tuple_references(analyzer, owner, offset, slots);
    collect_tuple_element_references(analyzer, owner, ast->index.value, element);
    activate_tuple_access(analyzer, owner);
}

static void restore_tuple_element(ASTNode* ast)
{
    if (ast->index.operator.type != TokenEqual) {
        return;
    }

    ASTNode* owner = get_root_binding(ast->index.array);
    Vector* moves = get_tuple_moves(owner);

    if (!moves->count) {
        return;
    }

    size_t offset = get_tuple_binding_offset(ast);
    Type type = get_node_data_type(ast->index.array);
    TupleElement element = type.tuple->elements[ast->index.position];
    size_t slots = get_tuple_element_slot_count(element);

    forget_tuple_moves(owner, offset, slots);
}

void analyze_tuple_index_value(Analyzer* analyzer, ASTNode* ast)
{
    Type type = ast->index.type_id;
    ReferenceType reference = get_reference_type(ast);
    bool compound = ast->index.operator.type != TokenEqual;

    if (compound && reference == RefShared) {
        semantic_error("Cannot mutate through a shared tuple reference", ast->index.token);
    }

    if (compound) {
        reference = RefNone;
    }

    apply_declared_type(ast->index.value, type, reference);
    analyze_node(analyzer, ast->index.value);

    Type actual = get_node_data_type(ast->index.value);
    bool same_reference = get_reference_type(ast->index.value) == reference;
    bool compatible = types_equal(actual, type);
    compatible = compatible || (reference == RefNone && can_implicitly_widen_type(actual.kind, type.kind));

    if (!same_reference || !compatible) {
        semantic_error("Tuple element assignment type does not match", ast->index.token);
    }

    consume_array(analyzer, ast->index.value);
    update_tuple_index_references(analyzer, ast);
    restore_tuple_element(ast);
}

void validate_tuple_projection(ASTNode* ast)
{
    ASTNode* owner = get_root_binding(ast->index.array);

    if (!owner) {
        return;
    }

    Vector* moves = get_tuple_moves(owner);

    if (!moves->count || (ast->type == ASTIndexAssignment && ast->index.operator.type == TokenEqual)) {
        return;
    }

    size_t offset = get_tuple_binding_offset(ast);
    Type type = get_node_data_type(ast->index.array);
    TupleElement element = type.tuple->elements[ast->index.position];
    size_t slots = get_tuple_element_slot_count(element);
    bool moved = tuple_moves_overlap(moves, offset, slots);

    if (moved) {
        semantic_error("Tuple element is moved", ast->index.token);
    }
}

static void consume_tuple_region(Analyzer* analyzer, ASTNode* owner, size_t offset, size_t slots, Token token)
{
    bool has_reference_access = *get_shared_access_count(owner) || has_exclusive_access(owner);

    if (has_reference_access) {
        semantic_error("Cannot move an element while the tuple has active references", token);
    }

    bool active = is_variable_definition(owner) && owner->variable_definition.reference_access_active;

    if (active) {
        release_reference_access(analyzer, owner);
    }

    remove_tuple_references(analyzer, owner, offset, slots);
    record_tuple_move(owner, offset, slots);

    if (active) {
        activate_tuple_access(analyzer, owner);
    }
}

bool consume_tuple_element(Analyzer* analyzer, ASTNode* ast)
{
    Type source = get_node_data_type(ast->index.array);
    ASTNode* owner = get_root_binding(ast->index.array);

    if (source.kind != TypeTuple || !owner || get_reference_type(owner) != RefNone) {
        return false;
    }

    validate_tuple_projection(ast);

    size_t offset = get_tuple_binding_offset(ast);
    TupleElement element = source.tuple->elements[ast->index.position];
    size_t slots = get_tuple_element_slot_count(element);

    consume_tuple_region(analyzer, owner, offset, slots, ast->index.token);

    return true;
}

static void consume_destructured_element(Analyzer* analyzer, ASTNode* owner, TupleElement element, size_t offset,
    Token token)
{
    bool owned = element.reference == RefNone && is_owned_type(element.type);

    if (!owned && element.reference != RefExclusive) {
        return;
    }

    size_t slots = get_tuple_element_slot_count(element);

    consume_tuple_region(analyzer, owner, offset + element.offset, slots, token);
}

static bool can_destructure_source(ASTNode* binding, ASTNode* expression, ASTNode* owner)
{
    if (!binding->variable_definition.destructure_count || !is_tuple_value(expression)) {
        return false;
    }

    return is_tuple_value(owner);
}

static void consume_destructured_elements(Analyzer* analyzer, ASTNode* owner, ASTNode* expression, Token token)
{
    Type type = get_node_data_type(expression);
    size_t offset = get_tuple_binding_offset(expression);

    for (size_t i = 0; i < type.tuple->count; i++) {
        consume_destructured_element(analyzer, owner, type.tuple->elements[i], offset, token);
    }
}

bool consume_destructuring_source(Analyzer* analyzer, ASTNode* binding, ASTNode* expression)
{
    ASTNode* owner = get_root_binding(expression);
    bool destructuring = can_destructure_source(binding, expression, owner);

    if (!destructuring) {
        return false;
    }

    Token token = binding->variable_definition.token;

    set_reference_origins_from_expression(analyzer, binding, expression);
    consume_destructured_elements(analyzer, owner, expression, token);

    return true;
}
