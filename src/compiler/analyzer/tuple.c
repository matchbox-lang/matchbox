#include "compiler/analyzer/tuple.h"
#include "common/nominal_type.h"
#include "common/slice.h"
#include "common/tuple_type.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/expression.h"
#include "compiler/analyzer/ownership.h"
#include "compiler/analyzer/reference.h"
#include "compiler/analyzer/slice.h"
#include "compiler/analyzer/tuple_reference.h"
#include "compiler/analyzer/type.h"
#include "compiler/analyzer/type_declaration.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"

typedef enum TupleElementAnalysis
{
    TupleElementAnalyzed,
    TupleElementCompoundOperand,
    TupleElementMoved,
    TupleElementUnanalyzed
} TupleElementAnalysis;

static Type analyze_tuple_binary_element(Analyzer* analyzer, Token operator, TupleElement left, TupleElement right,
    Type* operand_type)
{
    if (left.reference != RefNone || right.reference != RefNone) {
        semantic_error("Tuple binary operators require value elements", operator);
    }

    if (is_slice_type(left.type.kind) || is_slice_type(right.type.kind)) {
        semantic_error("Tuple binary operators do not support slice elements", operator);
    }

    return analyze_value_binary_types(analyzer, operator, left.type, right.type, operand_type);
}

static void validate_tuple_prefix_element(Token operator, TupleElement element)
{
    if (element.reference != RefNone) {
        semantic_error("Tuple prefix operators require value elements", operator);
    }

    validate_prefix_operand_type(operator, element.type);
}

static void prepare_tuple_element(Analyzer* analyzer, ASTNode* ast, Type expected, ReferenceType reference,
    TupleElementAnalysis analysis)
{
    if (analysis == TupleElementCompoundOperand) {
        analyze_compound_operand(analyzer, ast, expected, reference);

        return;
    }

    if (analysis == TupleElementUnanalyzed) {
        apply_declared_type(ast, expected, reference);
        analyze_node(analyzer, ast);
        
        return;
    }

    Type actual = get_node_data_type(ast);

    if (types_equal(actual, expected) || expected.kind == TypeUnknown) {
        return;
    }

    Type base = get_type_representation(expected);

    if (is_slice_type(base.kind) && can_slice_type(actual, expected)) {
        apply_slice_type(ast, expected, reference);
        analyze_slice_argument(analyzer, ast);
        return;
    }

    Type target = get_reference_target_type(expected);
    bool nominal_reference = expected.kind == TypeNominal && expected.nominal->reference != RefNone;
    bool reference_prefix = ast->type == ASTPrefix && get_reference_type(ast) != RefNone;

    if (nominal_reference && reference_prefix && types_equal(actual, target)) {
        apply_declared_type(ast, expected, reference);
        return;
    }

    size_t cost = get_argument_conversion_cost(ast, expected);

    if (cost != SIZE_MAX) {
        apply_analyzed_argument_type(ast, expected);
    }
}

static void analyze_tuple_element(Analyzer* analyzer, ASTNode* ast, TupleElement* element, Type expected,
    ReferenceType reference, Token token, TupleElementAnalysis analysis)
{
    prepare_tuple_element(analyzer, ast, expected, reference, analysis);

    element->type = get_node_data_type(ast);
    element->reference = get_reference_type(ast);
    bool compatible = can_assign_type(element->type, expected, RefNone, RefNone);

    if (element->type.kind == TypeVoid || element->type.kind == TypeUnknown) {
        semantic_error("Invalid tuple element type", token);
    }

    bool accepts_operand_type = analysis == TupleElementCompoundOperand;
    bool mismatch = (!compatible && !accepts_operand_type) || element->reference != reference;
    
    if (expected.kind != TypeUnknown && mismatch) {
        semantic_error("Tuple element type does not match", token);
    }

    if (expected.kind != TypeUnknown && compatible) {
        element->type = expected;
    }

    if (analysis == TupleElementMoved) {
        return;
    }

    Type type = get_type_representation(element->type);

    if (is_array_type(type.kind)) {
        consume_transferred_value(analyzer, ast);

        return;
    }

    consume_owned_value(analyzer, ast);
}

static TupleElement get_expected_tuple_element(Type type, size_t index)
{
    Type type_base = get_type_representation(type);

    if (type_base.kind == TypeTuple) {
        return type_base.tuple->elements[index];
    }

    return (TupleElement){.type = {.kind = TypeUnknown}, .reference = RefNone};
}

static void analyze_named_tuple_element(Analyzer* analyzer, ASTNode* ast, TupleType* tuple, Type declared,
    size_t index, TupleElementAnalysis analysis)
{
    Type declared_base = get_type_representation(declared);

    TupleElement expected = get_expected_tuple_element(declared, index);
    StringView name = get_tuple_literal_field_name(ast, index);
    StringView first = get_tuple_literal_field_name(ast, 0);
    bool same_name = string_views_equal(name, expected.name);

    if ((name.length != 0) != (first.length != 0)) {
        semantic_error("Cannot mix named and positional tuple fields", ast->tuple.token);
    }

    if (declared_base.kind == TypeTuple && name.length && !same_name) {
        semantic_error("Tuple field name does not match its type", ast->tuple.token);
    }

    tuple->elements[index].name = name;

    if (declared_base.kind == TypeTuple) {
        tuple->elements[index].name = expected.name;
        tuple->elements[index].readonly = expected.readonly;
    }

    analyze_tuple_element(analyzer, ast->tuple.elements.data[index], &tuple->elements[index],
        expected.type, expected.reference, ast->tuple.token, analysis);
}

static bool tuple_references_conflict(const TupleReference* previous, TupleReference access)
{
    bool exclusive = previous->reference == RefExclusive || access.reference == RefExclusive;

    return previous->origin == access.origin && exclusive;
}

static void validate_tuple_reference(const Vector* references, size_t count, TupleReference access, Token token)
{
    size_t index = 0;

    while (index < count && !tuple_references_conflict(references->data[index], access)) {
        index++;
    }

    if (index < count) {
        semantic_error("Conflicting references in tuple", token);
    }
}

static bool tuple_value_has_checked_references(const ASTNode* value)
{
    switch (value->type) {
        case ASTConditional:
        case ASTIdentifier:
        case ASTMatch:
        case ASTTuple:
            return true;
        case ASTConstructorCall:
            return tuple_value_has_checked_references(value->constructor_call.expr);
        case ASTIndex:
            return tuple_value_has_checked_references(value->index.target);
        default:
            return false;
    }
}

static void validate_carried_tuple_reference(const Vector* previous, TupleReference access, size_t leaves, Token token)
{
    if (!tuple_reference_in_range(&access, 0, leaves)) {
        return;
    }

    validate_tuple_reference(previous, previous->count, access, token);
}

static void collect_carried_tuple_references(Analyzer* analyzer, ASTNode* tuple, ASTNode* expression,
    TupleElement element, Token token)
{
    const Vector* previous = get_tuple_references(analyzer, tuple);
    const Vector* carried = get_tuple_references(analyzer, expression);
    size_t leaves = count_tuple_element_leaves(element);

    validate_tuple_value_references(analyzer, expression, token);

    for (size_t i = 0; i < carried->count; i++) {
        TupleReference access = *(TupleReference*)carried->data[i];
        validate_carried_tuple_reference(previous, access, leaves, token);
    }

    copy_tuple_references(analyzer, tuple, expression, 0, element.leaf_offset, leaves);
}

static void validate_tuple_element_access(Analyzer* analyzer, ASTNode* binding, const TupleReference* access)
{
    Scope* origin_scope = get_scope(access->origin);
    Scope* scope = get_scope(binding);

    if (analyzer->function && scope && is_top_level_scope(scope)) {
        validate_reference_escape(access->origin, binding->binding.token);
    }

    if (origin_scope && scope && origin_scope->level > scope->level) {
        semantic_error("Tuple reference cannot outlive its underlying storage", binding->binding.token);
    }

    validate_reference_binding_access(access->origin, access->reference, binding->binding.token);
}

static void validate_tuple_access_in_range(Analyzer* analyzer, ASTNode* binding, const TupleReference* access,
    size_t start, size_t leaves)
{
    if (!tuple_reference_in_range(access, start, leaves)) {
        return;
    }

    validate_tuple_element_access(analyzer, binding, access);
}

static void adjust_tuple_access_in_range(const TupleReference* access, size_t start, size_t leaves)
{
    if (!tuple_reference_in_range(access, start, leaves)) {
        return;
    }

    adjust_reference_access_count(access->origin, access->reference, 1);
}

static void activate_tuple_region_access(Analyzer* analyzer, ASTNode* binding, size_t start, size_t leaves)
{
    const Vector* references = get_tuple_references(analyzer, binding);

    for (size_t i = 0; i < references->count; i++) {
        validate_tuple_access_in_range(analyzer, binding, references->data[i], start, leaves);
    }

    for (size_t i = 0; i < references->count; i++) {
        adjust_tuple_access_in_range(references->data[i], start, leaves);
    }
}

static void initialize_tuple_parameter_element(Analyzer* analyzer, ASTNode* parameter, TupleElement element,
    size_t offset)
{
    size_t position = offset + element.leaf_offset;

    if (element.reference != RefNone) {
        TupleReference access = {parameter, element.reference, position, position};

        add_tuple_reference(analyzer, parameter, access);

        return;
    }

    initialize_tuple_parameter(analyzer, parameter, element.type, position);
}

static bool is_tuple_return_reference(TupleReference access)
{
    if (get_reference_type(access.origin) != RefNone) {
        return true;
    }

    Type type = get_node_representation(access.origin);

    return type.kind == TypeTuple && access.origin_leaf_offset != SIZE_MAX;
}

static void validate_tuple_return_reference(TupleReference access, Token token)
{
    validate_reference_escape(access.origin, token);

    Scope* scope = get_scope(access.origin);
    bool parameter = is_parameter(access.origin);
    bool reference = is_tuple_return_reference(access);
    bool global = scope && is_top_level_scope(scope);

    if (!global && !(parameter && reference)) {
        semantic_error("Cannot return tuple containing a reference to local storage", token);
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

    Type type = get_node_representation(argument);

    if (type.kind == TypeTuple && get_reference_type(argument) == RefNone) {
        copy_tuple_references(analyzer, caller, argument, access.origin_leaf_offset, access.leaf_offset, 1);

        return;
    }

    Vector* origins = get_reference_origins_from_expression(argument);

    for (size_t i = 0; i < origins->count; i++) {
        access.origin = origins->data[i];

        add_tuple_reference(analyzer, caller, access);
    }

    if (origins->count) {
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

static size_t get_tuple_binding_offset(ASTNode* ast)
{
    if (ast->type != ASTIndex && ast->type != ASTIndexAssignment) {
        return 0;
    }

    Type type = get_node_data_type(ast->index.target);
    Type type_base = get_type_representation(type);

    if (type_base.kind != TypeTuple || get_reference_type(ast->index.target) != RefNone) {
        semantic_error("Cannot change reference origins through a tuple reference", ast->index.token);
    }

    size_t offset = get_tuple_binding_offset(ast->index.target);

    return offset + type_base.tuple->elements[ast->index.position].leaf_offset;
}

static void update_tuple_index_references(Analyzer* analyzer, ASTNode* ast)
{
    if (ast->index.operator.type != TokenEqual) {
        return;
    }

    ASTNode* owner = get_root_binding(ast->index.target);
    const Vector* replacement = get_tuple_references(analyzer, ast->index.value);
    const Vector* previous = get_tuple_references(analyzer, ast);

    if (!previous->count && !replacement->count && get_reference_type(ast) == RefNone) {
        return;
    }

    Type owner_type = get_node_representation(owner);

    if (!is_binding_node(owner) || owner_type.kind != TypeTuple || get_reference_type(owner) != RefNone) {
        semantic_error("Cannot change reference origins through a tuple reference", ast->index.token);
    }

    size_t offset = get_tuple_binding_offset(ast);
    Type type = get_node_data_type(ast->index.target);
    Type type_base = get_type_representation(type);
    TupleElement element = type_base.tuple->elements[ast->index.position];
    size_t leaves = count_tuple_element_leaves(element);
    element.leaf_offset = offset;

    remove_tuple_references(analyzer, owner, offset, leaves);
    collect_tuple_element_references(analyzer, owner, ast->index.value, element);

    if (owner->binding.reference_access_active) {
        activate_tuple_region_access(analyzer, owner, offset, leaves);

        return;
    }

    activate_merged_tuple_access(analyzer, owner);
}

static void analyze_tuple_value(Analyzer* analyzer, ASTNode* ast, TupleElementAnalysis analysis)
{
    resolve_type(analyzer, &ast->tuple.type_id);

    size_t count = ast->tuple.elements.count;
    Type declared = ast->tuple.type_id;
    Type declared_base = get_type_representation(declared);

    if (declared_base.kind != TypeUnknown && (declared_base.kind != TypeTuple || declared_base.tuple->count != count)) {
        semantic_error("Tuple element count does not match its type", ast->tuple.token);
    }

    TupleType* tuple = create_tuple_type(count);

    for (size_t i = 0; i < count; i++) {
        analyze_named_tuple_element(analyzer, ast, tuple, declared, i, analysis);
    }

    resolve_tuple_fields(tuple);
    push_vector_item(&analyzer->tuple_types, tuple);

    if (!tuple_field_names_valid(tuple)) {
        semantic_error("Tuple fields must have unique field names", ast->tuple.token);
    }

    Type inferred = {.kind = TypeTuple, .tuple = tuple};
    bool preserves_type = analysis != TupleElementCompoundOperand || types_equal(inferred, declared_base);
    ast->tuple.type_id = declared.kind == TypeNominal && preserves_type ? declared : inferred;

    for (size_t i = 0; i < count; i++) {
        collect_tuple_element_references(analyzer, ast, ast->tuple.elements.data[i], tuple->elements[i]);
    }
}

void activate_merged_tuple_access(Analyzer* analyzer, ASTNode* binding)
{
    const Vector* references = get_tuple_references(analyzer, binding);

    if (!references->count) {
        return;
    }

    activate_tuple_region_access(analyzer, binding, 0, SIZE_MAX);
    binding->binding.reference_access_active = true;
}

static void analyze_moving_tuple_argument(Analyzer* analyzer, ASTNode* argument, ReferenceType reference)
{
    analyze_node(analyzer, argument);

    if (reference == RefNone) {
        consume_owned_value(analyzer, argument);
    }
}

void analyze_moving_tuple_arguments(Analyzer* analyzer, Vector* arguments, const TupleType* pattern)
{
    for (size_t i = 0; i < arguments->count; i++) {
        analyze_moving_tuple_argument(analyzer, arguments->data[i], pattern->elements[i].reference);
    }
}

void analyze_tuple(Analyzer* analyzer, ASTNode* ast)
{
    analyze_tuple_value(analyzer, ast, TupleElementUnanalyzed);
}

void analyze_tuple_arguments(Analyzer* analyzer, ASTNode* ast, bool arguments_moved)
{
    TupleElementAnalysis analysis = arguments_moved ? TupleElementMoved : TupleElementAnalyzed;

    analyze_tuple_value(analyzer, ast, analysis);
}

Type analyze_tuple_binary(Analyzer* analyzer, Token operator, Type left, Type right, Type* operand_type)
{
    Type right_base = get_type_representation(right);
    Type left_base = get_type_representation(left);

    bool equality = is_equality_token(operator.type);
    bool broadcast = left_base.kind != TypeTuple || right_base.kind != TypeTuple;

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

    Type shape = left_base.kind == TypeTuple ? left_base : right_base;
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
        tuple->elements[i].readonly = shape.tuple->elements[i].readonly;
        operands->elements[i].name = shape.tuple->elements[i].name;
        tuple->elements[i].reference = RefNone;
        operands->elements[i].reference = RefNone;
    }

    resolve_tuple_fields(tuple);
    resolve_tuple_fields(operands);

    *operand_type = (Type){.kind = TypeTuple, .tuple = operands};

    if (equality) {
        return (Type){.kind = TypeBool};
    }

    return (Type){.kind = TypeTuple, .tuple = tuple};
}

void analyze_tuple_compound_operand(Analyzer* analyzer, ASTNode* ast)
{
    clear_tuple_references(analyzer, ast);
    analyze_tuple_value(analyzer, ast, TupleElementCompoundOperand);
}

void analyze_tuple_copy(Analyzer* analyzer, ASTNode* ast, ASTNode* argument, Token token)
{
    Type type = get_node_data_type(argument);
    size_t leaves = count_type_leaves(type);

    if (has_exclusive_tuple_reference(type)) {
        semantic_error("Cannot copy a tuple containing an exclusive reference", token);
    }

    copy_tuple_references(analyzer, ast, argument, 0, 0, leaves);
}

void analyze_tuple_index(Analyzer* analyzer, ASTNode* ast, Type type, uint64_t value)
{
    Type type_base = get_type_representation(type);

    Type index_type = get_node_representation(ast->index.index);
    bool integer = is_integer_type(index_type.kind);

    if (!integer || get_reference_type(ast->index.index) != RefNone) {
        semantic_error("Tuple index requires a compile-time integer", ast->index.token);
    }

    if (!ast->index.constant) {
        semantic_error("Tuple index must be a compile-time constant", ast->index.token);
    }

    if (value >= type_base.tuple->count) {
        semantic_error("Tuple index is out of bounds", ast->index.token);
    }

    ast->index.position = (size_t)value;
    TupleElement element = type_base.tuple->elements[value];
    ast->index.type_id = element.type;

    Type element_base = get_type_representation(element.type);
    bool aggregate = is_aggregate_type(element_base.kind);

    if (!analyzer->aggregate_projection || element.reference != RefNone || !aggregate) {
        validate_aggregate_projection(ast);
    }

    size_t leaves = count_tuple_element_leaves(element);

    copy_tuple_references(analyzer, ast, ast->index.target, element.leaf_offset, 0, leaves);

    const Vector* ast_tuple_references = get_tuple_references(analyzer, ast);

    for (size_t i = 0; element.reference != RefNone && i < ast_tuple_references->count; i++) {
        TupleReference* access = ast_tuple_references->data[i];

        add_reference_origin(&ast->index.reference_origins, access->origin);
    }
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
    bool compatible = can_assign_type(actual, type, reference, reference);

    if (!same_reference || !compatible) {
        semantic_error("Tuple element assignment type does not match", ast->index.token);
    }

    Type field = get_type_representation(type);

    if (!compound && is_owned_type(field)) {
        record_escaping_allocation(analyzer, ast->index.target);
    }

    consume_owned_value(analyzer, ast->index.value);
    update_tuple_index_references(analyzer, ast);
}

void collect_tuple_element_references(Analyzer* analyzer, ASTNode* tuple, ASTNode* expression, TupleElement element)
{
    Token token = is_binding_node(tuple) ? tuple->binding.token : tuple->tuple.token;

    if (element.reference == RefExclusive) {
        consume_exclusive_reference(analyzer, expression);
    }

    const Vector* carried = get_tuple_references(analyzer, expression);

    if (carried->count) {
        collect_carried_tuple_references(analyzer, tuple, expression, element, token);

        return;
    }

    if (element.reference == RefNone) {
        return;
    }

    Vector* origins = get_reference_origins_from_expression(expression);

    for (size_t i = 0; i < origins->count; i++) {
        TupleReference access = {origins->data[i], element.reference, element.leaf_offset, SIZE_MAX};
        const Vector* previous = get_tuple_references(analyzer, tuple);

        validate_tuple_reference(previous, previous->count, access, token);
        add_tuple_reference(analyzer, tuple, access);
    }
}

void initialize_tuple_parameter(Analyzer* analyzer, ASTNode* parameter, Type type, size_t offset)
{
    type = get_type_representation(type);

    if (type.kind != TypeTuple) {
        return;
    }

    for (size_t i = 0; i < type.tuple->count; i++) {
        initialize_tuple_parameter_element(analyzer, parameter, type.tuple->elements[i], offset);
    }
}

void release_tuple_access(Analyzer* analyzer, ASTNode* binding)
{
    const Vector* binding_tuple_references = get_tuple_references(analyzer, binding);

    for (size_t i = 0; i < binding_tuple_references->count; i++) {
        const TupleReference* access = binding_tuple_references->data[i];

        adjust_reference_access_count(access->origin, access->reference, -1);
    }

    binding->binding.reference_access_active = false;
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

    resolve_tuple_fields(tuple);
    push_vector_item(&analyzer->tuple_types, tuple);
}

void set_tuple_binding_references(Analyzer* analyzer, ASTNode* binding, ASTNode* expression)
{
    Type type = get_node_representation(binding);

    ReferenceType reference = get_reference_type(binding);
    const Vector* carried = get_tuple_references(analyzer, expression);

    if (type.kind != TypeTuple && (reference == RefNone || !carried->count)) {
        return;
    }

    size_t leaves = count_type_leaves(type);

    clear_tuple_references(analyzer, binding);
    copy_tuple_references(analyzer, binding, expression, 0, 0, leaves);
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

void validate_tuple_prefix(Token operator, Type type)
{
    type = get_type_representation(type);

    for (size_t i = 0; i < type.tuple->count; i++) {
        validate_tuple_prefix_element(operator, type.tuple->elements[i]);
    }
}

void validate_tuple_value_references(Analyzer* analyzer, ASTNode* value, Token token)
{
    if (tuple_value_has_checked_references(value)) {
        return;
    }

    const Vector* references = get_tuple_references(analyzer, value);

    for (size_t i = 0; i < references->count; i++) {
        TupleReference access = *(TupleReference*)references->data[i];

        validate_tuple_reference(references, i, access, token);
    }
}
