#include "compiler/analyzer/array.h"
#include "common/array_type.h"
#include "common/errors.h"
#include "common/memory.h"
#include "common/slice.h"
#include "common/vector.h"
#include "compiler/analyzer/aggregate.h"
#include "compiler/analyzer/aggregate_reference.h"
#include "compiler/analyzer/expression.h"
#include "compiler/analyzer/ownership.h"
#include "compiler/analyzer/reference.h"
#include "compiler/analyzer/type.h"
#include "compiler/analyzer/variable.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/predicate.h"
#include "compiler/ast/query.h"
#include "compiler/constant.h"
#include "compiler/diagnostics.h"
#include "runtime/string_object.h"
#include <stdint.h>

static void validate_array_nominal_types(Token token, Type left, Type right)
{
    bool left_array = is_array_type(left.kind);
    bool right_array = is_array_type(right.kind);
    bool left_access = left_array && left.array->reference != RefNone;
    bool right_access = right_array && right.array->reference != RefNone;

    if (left_access || right_access) {
        semantic_error("Array binary operators require value elements", token);
    }

    if (left_array || right_array) {
        Type left_element = left_array ? left.array->element_type : left;
        Type right_element = right_array ? right.array->element_type : right;

        validate_array_nominal_types(token, left_element, right_element);

        return;
    }

    bool nominal = left.kind == TypeNominal || right.kind == TypeNominal;

    if (nominal && !types_equal(left, right)) {
        semantic_error("Array operands have incompatible nominal types", token);
    }
}

static Type array_type_with_leaf(Analyzer* analyzer, Type shape, Type leaf)
{
    if (shape.kind == TypeNominal || !is_array_type(shape.kind)) {
        return leaf;
    }

    Type element = array_type_with_leaf(analyzer, shape.array->element_type, leaf);
    Type result = find_array_type(&analyzer->array_types, element, shape.array->count, RefNone);

    if (result.kind != TypeUnknown) {
        return result;
    }

    return add_array_type(&analyzer->array_types, element, shape.array->count, RefNone);
}

static void set_inferred_array_count(Vector* dimensions, size_t index, size_t count, Token token)
{
    if (dimensions->data[index]) {
        return;
    }

    Type count_type = {.kind = TypeUsize};

    dimensions->data[index] = create_integer_node(token, count, count_type);
}

static bool infer_literal_array_counts(ASTNode* initializer, Vector* dimensions, size_t index, size_t depth, Token token)
{
    if (index == depth) {
        return true;
    }

    if (initializer->type != ASTArray || initializer->array.fill) {
        return false;
    }

    size_t count = initializer->array.elements.count;

    if (!count) {
        semantic_error("Cannot infer array length from empty array initializer", token);
    }

    set_inferred_array_count(dimensions, index, count, token);

    ASTNode* first = initializer->array.elements.data[0];

    return infer_literal_array_counts(first, dimensions, index + 1, depth, token);
}

static void infer_typed_array_counts(Type type, Vector* dimensions, size_t index, size_t depth, Token token)
{
    type = get_type_representation(type);

    if (index == depth) {
        return;
    }

    if (type.kind != TypeArray) {
        semantic_error("Cannot infer array length from a non-array initializer", token);
    }

    set_inferred_array_count(dimensions, index, type.array->count, token);
    infer_typed_array_counts(type.array->element_type, dimensions, index + 1, depth, token);
}

static size_t resolve_array_count(Analyzer* analyzer, ASTNode* expression)
{
    if (!expression) {
        fatal_error("Array count must be explicit outside an array declaration");
    }

    analyze_node(analyzer, expression);

    Type type = get_node_representation(expression);
    uint64_t value = 0;
    bool constant = evaluate_integer_constant(expression, &value);

    if (!constant || !is_integer_type(type.kind) || value > SIZE_MAX || (int64_t)value < 0) {
        fatal_error("Array count must be a nonnegative compile-time integer");
    }

    return (size_t)value;
}

static void resolve_array_dimension(Analyzer* analyzer, Type* type, size_t count, bool slice, ReferenceType reference)
{
    Type element_type = *type;

    if (slice) {
        *type = get_slice_type(&analyzer->array_types, element_type, reference);

        return;
    }

    *type = find_array_type(&analyzer->array_types, element_type, count, reference);

    if (type->kind == TypeUnknown) {
        *type = add_array_type(&analyzer->array_types, element_type, count, reference);
    }
}

static size_t resolve_declared_array_count(Analyzer* analyzer, Type type, size_t index)
{
    type = get_type_representation(type);

    if (!index && type.kind == TypeArraySlice) {
        return SIZE_MAX;
    }

    return resolve_array_count(analyzer, type.array->dimensions->data[index]);
}

static void resolve_dimension_counts(Analyzer* analyzer, Type type, Vector* counts)
{
    Type type_base = get_type_representation(type);
    Vector* dimensions = type_base.array->dimensions;

    init_vector(counts);

    for (size_t i = 0; i < dimensions->count; i++) {
        size_t count = resolve_declared_array_count(analyzer, type, i);

        push_vector_item(counts, (void*)(uintptr_t)count);
    }
}

static Type resolve_dimension_types(Analyzer* analyzer, Type type, Vector* counts)
{
    Type type_base = get_type_representation(type);
    Type resolved_type = type_base.array->element_type;
    Type resolved_type_base = get_type_representation(resolved_type);

    resolve_type(analyzer, &resolved_type);

    if (resolved_type_base.kind == TypeVoid) {
        fatal_error("Invalid array element type");
    }

    for (size_t i = counts->count; i > 0; i--) {
        size_t count = (size_t)(uintptr_t)counts->data[i - 1];
        bool slice = type_base.kind == TypeArraySlice && i == 1;
        ReferenceType reference = i == counts->count ? type_base.array->reference : RefNone;

        resolve_array_dimension(analyzer, &resolved_type, count, slice, reference);
    }

    return resolved_type;
}

static void free_array_dimensions(const ArrayType* array_type)
{
    Vector* dimensions = array_type->dimensions;

    for (size_t i = 0; i < dimensions->count; i++) {
        free_ast_node(dimensions->data[i]);
    }

    free_vector(dimensions);
    free_memory(dimensions);
    free_memory((void*)array_type);
}

static bool array_has_nested_elements(Analyzer* analyzer, ASTNode* ast)
{
    if (!ast->array.elements.count) {
        return false;
    }

    ASTNode* element = ast->array.elements.data[0];

    while (element->type == ASTPrefix && element->prefix.operator.type == TokenKeywordConst) {
        element = element->prefix.expr;
    }

    if (element->type == ASTArray) {
        return true;
    }

    if (element->type == ASTFunctionCall) {
        ASTNode* symbol = find_symbol(analyzer, element->function_call.token);
        Type type = get_node_data_type(symbol);
        Type type_base = get_type_representation(type);

        return is_array_type(type_base.kind);
    }

    if (element->type != ASTIdentifier) {
        return false;
    }

    ASTNode* symbol = find_symbol(analyzer, element->identifier.token);
    Type type = get_node_data_type(symbol);
    Type type_base = get_type_representation(type);

    return is_array_type(type_base.kind);
}

static Type resolve_array_initializer_type(Analyzer* analyzer, ASTNode* ast, size_t* count)
{
    Type declared = ast->array.type_id;
    declared = get_type_representation(declared);

    if (!is_array_type(declared.kind)) {
        return (Type){.kind = TypeUnknown};
    }

    const ArrayType* info = declared.array;
    Type type = info->element_type;
    Type type_base = get_type_representation(type);
    bool nested = array_has_nested_elements(analyzer, ast);
    bool inline_array = info->reference == RefNone && is_array_type(type_base.kind);
    ast->array.flat = inline_array && !nested;
    *count = info->count;

    if (!ast->array.flat) {
        return type;
    }

    type = get_array_leaf_type(declared);
    *count = count_array_leaves(declared);

    return type;
}

static void validate_array_element(Analyzer* analyzer, ASTNode* element, Type expected, Token token, bool copies_arrays)
{
    Type actual = get_node_data_type(element);
    bool references = has_value_references(analyzer, element);
    bool compatible = can_assign_type(actual, expected, RefNone, RefNone);

    if (actual.kind == TypeUnknown) {
        semantic_error("Array element requires an explicit type", token);
    }

    bool mismatched = expected.kind != TypeUnknown && !compatible;
    if (references || mismatched || actual.kind == TypeVoid) {
        semantic_error("Array element type does not match", token);
    }

    Type type = get_type_representation(actual);

    if (copies_arrays && is_array_type(type.kind)) {
        consume_transferred_value(analyzer, element);

        return;
    }

    consume_owned_value(analyzer, element);
}

static ValueMember analyze_array_elements(Analyzer* analyzer, ASTNode* ast, Type expected, bool compound)
{
    Type declared = get_node_representation(ast);
    const ArrayType* dimension = ast->array.flat ? get_array_leaf_dimension(declared) : declared.array;
    ReferenceType reference = declared.kind == TypeArray ? dimension->reference : RefNone;
    ValueMember member = {expected, reference, 0};
    Token token = ast->array.token;
    MemberAnalysis mode = compound && expected.kind != TypeUnknown ? MemberCompoundOperand : MemberUnanalyzed;

    clear_aggregate_references(analyzer, ast);

    for (size_t i = 0; i < ast->array.elements.count; i++) {
        ASTNode* item = ast->array.elements.data[i];
        member = analyze_member_initializer(analyzer, item, member.type, member.reference, token, mode);
        size_t leaves = count_member_leaves(member);
        member.leaf_offset = i * leaves;
        collect_member_references(analyzer, ast, item, member, token);
        mode = MemberUnanalyzed;
    }

    return member;
}

static void analyze_array_fill(Analyzer* analyzer, ASTNode* ast)
{
    Token token = ast->array.token;

    resolve_type(analyzer, &ast->array.type_id);

    if (ast->array.elements.count != 1) {
        semantic_error("Array initializer requires exactly one argument", token);
    }

    if (has_reference_members(ast->array.type_id)) {
        semantic_error("Array fill requires value elements", token);
    }

    Type leaf = get_array_leaf_type(ast->array.type_id);

    analyze_array_element(analyzer, ast->array.elements.data[0], leaf, token, false);
}

static void analyze_array_literal(Analyzer* analyzer, ASTNode* ast, bool compound_operand)
{
    size_t count = ast->array.elements.count;
    size_t expected_count = count;
    Type expected = resolve_array_initializer_type(analyzer, ast, &expected_count);
    Type expected_base = get_type_representation(expected);

    if (count != expected_count || (!count && expected_base.kind == TypeUnknown)) {
        semantic_error("Array initializer count does not match its type", ast->array.token);
    }

    ValueMember member = analyze_array_elements(analyzer, ast, expected, compound_operand);
    Type element = member.type;
    bool inferred_element = compound_operand && !types_equal(element, expected);

    if (ast->array.type_id.kind != TypeUnknown && !inferred_element) {
        return;
    }

    if (inferred_element && ast->array.flat) {
        Type shape = get_type_representation(ast->array.type_id);
        ast->array.type_id = array_type_with_leaf(analyzer, shape, element);

        return;
    }

    ast->array.type_id = element;
    resolve_array_dimension(analyzer, &ast->array.type_id, count, false, member.reference);
}

void analyze_array(Analyzer* analyzer, ASTNode* ast)
{
    if (ast->array.fill) {
        analyze_array_fill(analyzer, ast);

        return;
    }

    analyze_array_literal(analyzer, ast, false);
}

Type analyze_array_binary_types(Analyzer* analyzer, Token operator, Type left, Type right, Type* operand_type)
{
    Type right_base = get_type_representation(right);
    Type left_base = get_type_representation(left);
    bool equality = is_equality_token(operator.type);
    bool broadcast = is_array_type(left_base.kind) != is_array_type(right_base.kind);
    bool same_shape = broadcast || array_shapes_equal(left, right);

    if (broadcast && equality) {
        semantic_error("Array binary operators require two arrays", operator);
    }

    if (!same_shape && !equality) {
        semantic_error("Array binary operators require matching shapes", operator);
    }

    if (!same_shape) {
        *operand_type = (Type){.kind = TypeUnknown};

        return (Type){.kind = TypeBool};
    }

    Type left_shape = is_array_type(left_base.kind) ? left_base : left;
    Type right_shape = is_array_type(right_base.kind) ? right_base : right;

    validate_array_nominal_types(operator, left_shape, right_shape);

    Type left_leaf = get_array_operand_type(left_shape);
    Type right_leaf = get_array_operand_type(right_shape);
    Type result = analyze_value_binary_types(analyzer, operator, left_leaf, right_leaf, operand_type);

    if (equality) {
        return (Type){.kind = TypeBool};
    }

    Type shape = is_array_type(left_base.kind) ? left_shape : right_shape;

    return array_type_with_leaf(analyzer, shape, result);
}

void analyze_array_compound_operand(Analyzer* analyzer, ASTNode* ast)
{
    analyze_array_literal(analyzer, ast, true);
}

void analyze_array_element(Analyzer* analyzer, ASTNode* element, Type expected, Token token, bool copies_arrays)
{
    analyze_node_as(analyzer, element, expected, RefNone);

    validate_array_element(analyzer, element, expected, token, copies_arrays);
}

static bool merge_array_annotation(Analyzer* analyzer, size_t index, ASTNode* value, ValueMember* element)
{
    ValueMember target = resolve_destructuring_target(analyzer, index, value);

    if (target.type.kind == TypeUnknown) {
        return true;
    }

    bool matches = element->reference == target.reference && types_equal(element->type, target.type);

    if (element->type.kind != TypeUnknown && !matches) {
        return false;
    }

    *element = target;

    return true;
}

void apply_array_annotations(Analyzer* analyzer, ASTNode* array, size_t count)
{
    Vector elements = array->array.elements;
    bool inferred = !array->array.fill && array->array.type_id.kind == TypeUnknown;

    if (!inferred || elements.count != count) {
        return;
    }

    ValueMember element = {.reference = RefNone};
    size_t index = 0;

    while (index < count && merge_array_annotation(analyzer, index, elements.data[index], &element)) {
        index++;
    }

    if (index != count || element.type.kind == TypeUnknown) {
        return;
    }

    array->array.type_id = element.type;
    resolve_array_dimension(analyzer, &array->array.type_id, count, false, element.reference);
}

static size_t inferred_dimension_depth(Vector* dimensions)
{
    size_t depth = dimensions->count;

    while (depth && dimensions->data[depth - 1]) {
        depth--;
    }

    return depth;
}

bool infer_literal_dimensions(ASTNode* binding, ASTNode* initializer)
{
    Type type = get_type_representation(binding->binding.type_id);
    Vector* dimensions = type.array->dimensions;
    size_t depth = inferred_dimension_depth(dimensions);

    return infer_literal_array_counts(initializer, dimensions, 0, depth, binding->binding.token);
}

bool infer_variable_array_count(Analyzer* analyzer, ASTNode* ast)
{
    Type type = ast->binding.type_id;

    if (!has_inferred_dimensions(type)) {
        return false;
    }

    ASTNode* initializer = ast->binding.expr;
    Token token = ast->binding.token;

    if (!initializer || is_none(initializer)) {
        semantic_error("Cannot infer array length without an initializer", token);
    }

    bool inferred = infer_literal_dimensions(ast, initializer);

    if (inferred) {
        return false;
    }

    analyze_node(analyzer, initializer);

    Type type_base = get_type_representation(type);
    Vector* dimensions = type_base.array->dimensions;
    size_t depth = inferred_dimension_depth(dimensions);
    type = get_node_data_type(initializer);

    infer_typed_array_counts(type, dimensions, 0, depth, token);

    return true;
}

void resolve_array_dimensions(Analyzer* analyzer, Type* type)
{
    if (!is_contiguous_type(type->kind) || !type->array->dimensions) {
        return;
    }

    Vector counts;

    resolve_dimension_counts(analyzer, *type, &counts);

    Type resolved_type = resolve_dimension_types(analyzer, *type, &counts);

    free_vector(&counts);
    free_array_dimensions(type->array);

    *type = resolved_type;
}
