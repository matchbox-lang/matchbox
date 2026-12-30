#include "compiler/analyzer/tuple.h"
#include "common/nominal_type.h"
#include "common/tuple_type.h"
#include "compiler/analyzer/aggregate.h"
#include "compiler/analyzer/aggregate_reference.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/expression.h"
#include "compiler/analyzer/index.h"
#include "compiler/analyzer/ownership.h"
#include "compiler/analyzer/type.h"
#include "compiler/analyzer/type_declaration.h"
#include "compiler/analyzer/variable.h"
#include "compiler/ast/binding.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/ast/reference.h"
#include "compiler/diagnostics.h"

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

static const char* get_element_prefix_error(Token operator, TupleElement element)
{
    if (element.reference != RefNone) {
        return "Tuple prefix operators require value elements";
    }

    return get_prefix_error(operator, element.type);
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
    size_t index, MemberAnalysis analysis)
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
        tuple->elements[index] = expected;
    }

    ASTNode* expression = ast->tuple.elements.data[index];
    ValueMember member = analyze_member_initializer(analyzer, expression, expected.type, expected.reference,
        ast->tuple.token, analysis);
    tuple->elements[index].type = member.type;
    tuple->elements[index].reference = member.reference;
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
    const Vector* replacement = get_aggregate_references(analyzer, ast->index.value);
    const Vector* previous = get_aggregate_references(analyzer, ast);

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

    remove_aggregate_references(analyzer, owner, offset, leaves);
    ValueMember member = {element.type, element.reference, offset};
    collect_member_references(analyzer, owner, ast->index.value, member, owner->binding.token);

    if (owner->binding.reference_access_active) {
        activate_aggregate_region_access(analyzer, owner, offset, leaves);

        return;
    }

    activate_merged_aggregate_access(analyzer, owner);
}

static void analyze_tuple_value(Analyzer* analyzer, ASTNode* ast, MemberAnalysis analysis)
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
    push_vector_item(&analyzer->aggregate_types, tuple);

    if (!tuple_field_names_valid(tuple)) {
        semantic_error("Tuple fields must have unique field names", ast->tuple.token);
    }

    Type inferred = {.kind = TypeTuple, .tuple = tuple};
    bool preserves_type = analysis != MemberCompoundOperand || types_equal(inferred, declared_base);
    ast->tuple.type_id = declared.kind == TypeNominal && preserves_type ? declared : inferred;

    for (size_t i = 0; i < count; i++) {
        ValueMember member = get_value_member(inferred, i);
        collect_member_references(analyzer, ast, ast->tuple.elements.data[i], member, ast->tuple.token);
    }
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
    analyze_tuple_value(analyzer, ast, MemberUnanalyzed);
}

void analyze_tuple_arguments(Analyzer* analyzer, ASTNode* ast, bool arguments_moved)
{
    MemberAnalysis analysis = arguments_moved ? MemberMoved : MemberAnalyzed;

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

    push_vector_item(&analyzer->aggregate_types, tuple);
    push_vector_item(&analyzer->aggregate_types, operands);

    for (size_t i = 0; i < tuple->count; i++) {
        TupleElement left_element = get_tuple_operand_element(left, i);
        TupleElement right_element = get_tuple_operand_element(right, i);
        tuple->elements[i] = shape.tuple->elements[i];
        tuple->elements[i].type = analyze_tuple_binary_element(
            analyzer, operator, left_element, right_element, &operands->elements[i].type);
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
    clear_aggregate_references(analyzer, ast);
    analyze_tuple_value(analyzer, ast, MemberCompoundOperand);
}

void analyze_tuple_index(Analyzer* analyzer, ASTNode* ast, Type type, uint64_t value)
{
    bool is_block = type.kind == TypeNominal && type.nominal->declaration->is_block;

    if (is_block && ast->index.bracket_access) {
        semantic_error("Type block fields must be accessed by name", ast->index.token);
    }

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

    copy_aggregate_references(analyzer, ast, ast->index.target, element.leaf_offset, 0, leaves);

    const Vector* references = get_aggregate_references(analyzer, ast);

    for (size_t i = 0; element.reference != RefNone && i < references->count; i++) {
        AggregateReference* access = references->data[i];

        add_reference_origin(&ast->index.reference_origins, access->origin);
    }
}

void analyze_tuple_index_value(Analyzer* analyzer, ASTNode* ast, bool analyzed)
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

    if (analyzed) {
        apply_literal_type(ast->index.value, type);
    } else {
        analyze_node_as(analyzer, ast->index.value, type, reference);
    }

    if (compound) {
        forward_operand(analyzer, ast->index.value, ast->index.token, type);
    }

    Type actual = get_node_data_type(ast->index.value);
    bool same_reference = get_reference_type(ast->index.value) == reference;
    bool compatible = can_assign_type(actual, type, reference, reference);

    if (!same_reference || !compatible) {
        semantic_error("Tuple element assignment type does not match", ast->index.token);
    }

    consume_owned_value(analyzer, ast->index.value);
    update_tuple_index_references(analyzer, ast);
}

void apply_tuple_annotations(Analyzer* analyzer, ASTNode* tuple, size_t count)
{
    if (tuple->tuple.elements.count != count || tuple->tuple.type_id.kind != TypeUnknown) {
        return;
    }

    TupleType* context = create_tuple_type(count);
    push_vector_item(&analyzer->aggregate_types, context);

    for (size_t i = 0; i < count; i++) {
        ASTNode* value = tuple->tuple.elements.data[i];
        ASTNode* target = resolve_destructuring_target(analyzer, i, value);

        TupleElement* field = &context->elements[i];
        field->name = get_tuple_literal_field_name(tuple, i);
        field->type = target ? target->binding.type_id : (Type){.kind = TypeUnknown};
        field->reference = target ? target->binding.reference_type : RefNone;
    }

    resolve_tuple_fields(context);
    tuple->tuple.type_id = (Type){.kind = TypeTuple, .tuple = context};
}

const char* get_tuple_prefix_error(Token operator, Type type)
{
    const char* error = NULL;

    for (size_t i = 0; !error && i < type.tuple->count; i++) {
        error = get_element_prefix_error(operator, type.tuple->elements[i]);
    }

    return error;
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
    push_vector_item(&analyzer->aggregate_types, tuple);
}

static bool supports_element_binary(Token operator, Type left, Type right, size_t index)
{
    TupleElement a = get_tuple_operand_element(left, index);
    TupleElement b = get_tuple_operand_element(right, index);

    if (a.reference != RefNone || b.reference != RefNone) {
        return false;
    }

    return supports_binary(operator, a.type, b.type);
}

bool supports_tuple_binary(Token operator, Type left, Type right)
{
    bool equality = is_equality_token(operator.type);
    bool broadcast = left.kind != TypeTuple || right.kind != TypeTuple;

    if (broadcast && equality) {
        return false;
    }

    if (!broadcast && !tuple_shapes_equal(left, right)) {
        return equality;
    }

    const TupleType* tuple = left.kind == TypeTuple ? left.tuple : right.tuple;
    size_t index = 0;

    while (index < tuple->count && supports_element_binary(operator, left, right, index)) {
        index++;
    }

    return index == tuple->count;
}
