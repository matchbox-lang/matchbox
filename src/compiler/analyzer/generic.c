#include "compiler/analyzer/generic.h"
#include "common/array_type.h"
#include "common/memory.h"
#include "common/nominal_type.h"
#include "common/tuple_type.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/function.h"
#include "compiler/analyzer/type_declaration.h"
#include "compiler/ast/generic.h"
#include "compiler/ast/literal.h"
#include "compiler/ast/query.h"
#include "compiler/parser/function.h"
#include "compiler/diagnostics.h"
#include "compiler/scope.h"
#include "runtime/string_object.h"

static bool has_unbound_type_argument(Type pattern, const Vector* types);
static bool infer_type_argument(Type pattern, Type actual, Vector* types, size_t explicit_count);

static bool has_named_generic_parameter(ASTNode* ast)
{
    Vector* names = &ast->function_definition.generics->bindings.names;
    bool named = false;

    for (size_t i = 0; i < names->count; i++) {
        Token* name = names->data[i];
        named |= name->length != 0;
    }

    return named;
}

static void analyze_generic_default(Analyzer* analyzer, ASTNode* parameter, bool defer_defaults)
{
    if (defer_defaults || !parameter->parameter.default_value) {
        return;
    }

    analyze_node(analyzer, parameter->parameter.default_value);
}

static void validate_generic_parameter(ASTNode* parameter, Scope* scope, bool* has_default)
{
    StringView id = get_string_view(parameter->parameter.id);

    if (get_local_symbol(scope, id)) {
        redefinition_error("Parameter", parameter->parameter.token);
    }

    if (*has_default && !parameter->parameter.default_value && !parameter->parameter.variadic) {
        semantic_token_error("Required parameter cannot follow a default parameter: ", parameter->parameter.token);
    }

    *has_default |= parameter->parameter.default_value != NULL;

    set_local_symbol(scope, id, parameter);
}

static bool bind_type_argument(Type actual, Type* type)
{
    if (type->kind == TypeUnknown) {
        *type = actual;
    }

    return types_equal(*type, actual);
}

static bool can_infer_element_type(Type pattern, Type actual)
{
    return is_contiguous_type(pattern.kind) && is_contiguous_type(actual.kind) && pattern.array && actual.array;
}

static bool infer_tuple_type_argument(Type pattern, Type actual, Vector* types, size_t explicit_count)
{
    actual = get_type_representation(actual);

    if (actual.kind != TypeTuple || pattern.tuple->count != actual.tuple->count) {
        return false;
    }

    bool valid = true;

    for (size_t i = 0; i < pattern.tuple->count && valid; i++) {
        valid = infer_type_argument(pattern.tuple->elements[i].type, actual.tuple->elements[i].type,
            types, explicit_count);
    }

    return valid;
}

static bool infer_nominal_type_argument(Type pattern, Type actual, Vector* types, size_t explicit_count)
{
    if (actual.kind != TypeNominal || pattern.nominal->declaration != actual.nominal->declaration) {
        return false;
    }

    bool valid = true;

    for (size_t i = 0; i < pattern.nominal->argument_count && valid; i++) {
        valid = infer_type_argument(pattern.nominal->arguments[i], actual.nominal->arguments[i], types, explicit_count);
    }

    return valid;
}

static bool infer_type_argument(Type pattern, Type actual, Vector* types, size_t explicit_count)
{
    if (pattern.kind == TypeNominal) {
        return infer_nominal_type_argument(pattern, actual, types, explicit_count);
    }

    if (pattern.kind == TypeGeneric && pattern.generic_index < explicit_count) {
        return true;
    }

    if (pattern.kind == TypeGeneric) {
        return bind_type_argument(actual, types->data[pattern.generic_index]);
    }

    if (pattern.kind == TypeTuple) {
        return infer_tuple_type_argument(pattern, actual, types, explicit_count);
    }

    Type actual_base = get_type_representation(actual);

    if (!can_infer_element_type(pattern, actual_base)) {
        return true;
    }

    Type pattern_element = pattern.array->element_type;
    Type actual_element = actual_base.array->element_type;

    return infer_type_argument(pattern_element, actual_element, types, explicit_count);
}

static Type* copy_call_type_argument(const Vector* explicit, size_t index)
{
    Type* type = allocate_zeroed_memory(1, sizeof(Type));

    if (index < explicit->count) {
        *type = *(Type*)explicit->data[index];
    }

    return type;
}

static void create_type_arguments(const Vector* explicit, size_t count, Vector* types)
{
    init_vector(types);

    for (size_t i = 0; i < count; i++) {
        Type* type = copy_call_type_argument(explicit, i);

        push_vector_item(types, type);
    }
}

static bool is_inferred_value_parameter(ASTNode* parameter, Type pattern, size_t explicit_count)
{
    if (pattern.kind != TypeGeneric || pattern.generic_index < explicit_count) {
        return false;
    }

    return get_parameter_argument_reference(parameter) == RefNone;
}

static bool infer_argument(ASTNode* caller, ASTNode* candidate, size_t index, Vector* types, Vector* numbers)
{
    ASTNode* parameter = get_call_parameter(&candidate->function_definition.params, index);

    if (!parameter) {
        return false;
    }

    ASTNode* argument = caller->function_call.args.data[index];
    Type actual = get_node_data_type(argument);
    Type pattern = get_parameter_argument_type(parameter);
    size_t explicit_count = caller->function_call.type_args.count;
    bool numeric = is_integer_type(actual.kind) || is_float_type(actual.kind);
    bool deferred = numeric || (actual.kind == TypeUnknown && is_numeric_literal(argument));

    if (deferred && is_inferred_value_parameter(parameter, pattern, explicit_count)) {
        push_vector_item(&numbers[pattern.generic_index], argument);

        return true;
    }

    return infer_type_argument(pattern, actual, types, explicit_count);
}

static bool accepts_numeric_argument(ASTNode* argument, Type destination)
{
    Type actual = get_node_data_type(argument);

    if (actual.kind == TypeF64 && destination.kind == TypeF32) {
        return false;
    }

    return get_argument_conversion_cost(argument, destination) != SIZE_MAX;
}

static bool accepts_numeric_arguments(const Vector* arguments, TypeKind kind)
{
    Type destination = {.kind = kind};
    bool fits = kind != TypeUnknown;

    for (size_t i = 0; i < arguments->count && fits; i++) {
        fits = accepts_numeric_argument(arguments->data[i], destination);
    }

    return fits;
}

static TypeKind find_numeric_destination(const Vector* arguments)
{
    size_t count;
    const TypeKind* candidates = get_numeric_candidates(&count);
    size_t index = 0;

    while (index < count && !accepts_numeric_arguments(arguments, candidates[index])) {
        index++;
    }

    return index < count ? candidates[index] : TypeUnknown;
}

static TypeKind preferred_numeric_kind(TypeKind current, TypeKind next)
{
    if (current == TypeUnknown || current == next) {
        return next;
    }
    
    if (current == TypeF64 || next == TypeF64) {
        return TypeF64;
    }

    if (current == TypeF32 || next == TypeF32) {
        return TypeF32;
    }

    if (current == TypeU64 || next == TypeU64) {
        return TypeU64;
    }

    return get_common_numeric_type(current, next);
}

static void collect_numeric_kind(ASTNode* argument, TypeKind* typed, TypeKind* literals)
{
    Type actual = get_node_data_type(argument);

    if (is_numeric_literal(argument)) {
        TypeKind kind = actual.kind == TypeUnknown ? TypeU64 : actual.kind;
        *literals = preferred_numeric_kind(*literals, kind);

        return;
    }

    *typed = preferred_numeric_kind(*typed, actual.kind);
}

static bool satisfies_constraint(const GenericConstraint* constraint, Type type)
{
    return !constraint || type_set_contains(&constraint->declaration->type_declaration.terms, type);
}

static TypeKind unique_numeric_member(const Vector* arguments, const GenericConstraint* constraint)
{
    const Vector* members = &constraint->declaration->type_declaration.terms;
    TypeKind match = TypeUnknown;
    size_t matches = 0;

    for (size_t i = 0; i < members->count && matches < 2; i++) {
        const Type* member = members->data[i];
        bool numeric = is_integer_type(member->kind) || is_float_type(member->kind);
        bool fits = numeric && accepts_numeric_arguments(arguments, member->kind);
        matches += fits;
        match = fits ? member->kind : match;
    }

    return matches == 1 ? match : TypeUnknown;
}

static TypeKind constrained_literal_kind(const Vector* arguments, const GenericConstraint* constraint, TypeKind kind)
{
    Type preferred = {.kind = kind};

    if (satisfies_constraint(constraint, preferred) && accepts_numeric_arguments(arguments, kind)) {
        return kind;
    }

    return unique_numeric_member(arguments, constraint);
}

static TypeKind infer_numeric_kind(const Vector* arguments, const GenericConstraint* constraint)
{
    TypeKind typed = TypeUnknown;
    TypeKind literals = TypeUnknown;

    for (size_t i = 0; i < arguments->count; i++) {
        collect_numeric_kind(arguments->data[i], &typed, &literals);
    }

    if (constraint && typed == TypeUnknown) {
        return constrained_literal_kind(arguments, constraint, literals);
    }

    if (constraint && literals != TypeUnknown) {
        return accepts_numeric_arguments(arguments, typed) ? typed : TypeUnknown;
    }

    TypeKind preferred = typed == TypeUnknown ? literals : typed;

    if (accepts_numeric_arguments(arguments, preferred)) {
        return preferred;
    }

    return find_numeric_destination(arguments);
}

static bool finish_numeric_argument(Type* type, Vector* arguments, const GenericConstraint* constraint)
{
    if (!arguments->count) {
        return true;
    }

    if (type->kind == TypeUnknown) {
        type->kind = infer_numeric_kind(arguments, constraint);
    }

    return is_integer_type(type->kind) || is_float_type(type->kind);
}

static bool finish_numeric_arguments(Vector* types, Vector* numbers, const Vector* constraints, bool valid)
{
    for (size_t i = 0; i < types->count; i++) {
        const GenericConstraint* constraint = get_vector_at(constraints, i);
        valid = valid && finish_numeric_argument(types->data[i], &numbers[i], constraint);
        free_vector(&numbers[i]);
    }

    free_memory(numbers);

    return valid;
}

static bool infer_call_arguments(ASTNode* caller, ASTNode* candidate, Vector* types)
{
    Vector* numbers = allocate_zeroed_memory(types->count, sizeof(Vector));
    bool valid = true;

    for (size_t i = 0; i < caller->function_call.args.count && valid; i++) {
        valid = infer_argument(caller, candidate, i, types, numbers);
    }

    const Vector* constraints = &candidate->function_definition.generics->bindings.constraints;

    return finish_numeric_arguments(types, numbers, constraints, valid);
}

static bool has_unbound_nominal_argument(const NominalType* nominal, const Vector* types)
{
    bool unbound = false;

    for (size_t i = 0; i < nominal->argument_count && !unbound; i++) {
        unbound = has_unbound_type_argument(nominal->arguments[i], types);
    }

    return unbound;
}

static bool has_unbound_tuple_argument(const TupleType* tuple, const Vector* types)
{
    size_t index = 0;

    while (index < tuple->count && !has_unbound_type_argument(tuple->elements[index].type, types)) {
        index++;
    }

    return index < tuple->count;
}

static bool has_unbound_type_argument(Type pattern, const Vector* types)
{
    if (pattern.kind == TypeNominal) {
        return has_unbound_nominal_argument(pattern.nominal, types);
    }

    if (pattern.kind == TypeGeneric) {
        const Type* type = get_vector_at(types, pattern.generic_index);

        return !type || type->kind == TypeUnknown;
    }

    if (pattern.kind == TypeTuple) {
        return has_unbound_tuple_argument(pattern.tuple, types);
    }

    if (is_contiguous_type(pattern.kind) && pattern.array) {
        return has_unbound_type_argument(pattern.array->element_type, types);
    }

    return false;
}

static bool infer_constrained_argument(Type field, ASTNode* argument, size_t explicit_count, Vector* types,
    const Vector* constraints, Vector* numbers)
{
    bool constrained = field.kind == TypeGeneric && get_vector_at(constraints, field.generic_index);

    if (constrained && is_numeric_literal(argument)) {
        push_vector_item(&numbers[field.generic_index], argument);

        return true;
    }

    Type actual = get_node_data_type(argument);

    return infer_type_argument(field, actual, types, explicit_count);
}

static void analyze_default_value(Analyzer* analyzer, ASTNode* candidate, ASTNode* value)
{
    Scope* previous = analyzer->current_scope;
    analyzer->current_scope = candidate->function_definition.generics->declaration_scope;

    analyze_node(analyzer, value);

    analyzer->current_scope = previous;
}

static bool infer_default_argument(Analyzer* analyzer, ASTNode* candidate, size_t index, Vector* types, Vector* numbers)
{
    ASTNode* parameter = candidate->function_definition.params.data[index];
    ASTNode* value = parameter->parameter.default_value;

    if (!value) {
        return true;
    }

    Type pattern = get_parameter_argument_type(parameter);

    if (!has_unbound_type_argument(pattern, types)) {
        return true;
    }

    analyze_default_value(analyzer, candidate, value);

    const Vector* constraints = &candidate->function_definition.generics->bindings.constraints;

    bool wrapped = value->type == ASTPrefix && value->prefix.operator.type == TokenKeywordConst;
    ASTNode* expression = wrapped ? value->prefix.expr : value;

    return infer_constrained_argument(pattern, expression, 0, types, constraints, numbers);
}

static bool infer_default_arguments(Analyzer* analyzer, ASTNode* candidate, size_t index, Vector* types)
{
    size_t count = candidate->function_definition.params.count;

    if (index >= count) {
        return true;
    }

    Vector* numbers = allocate_zeroed_memory(types->count, sizeof(Vector));
    bool valid = true;

    while (index < count && valid) {
        valid = infer_default_argument(analyzer, candidate, index, types, numbers);
        index++;
    }

    const Vector* constraints = &candidate->function_definition.generics->bindings.constraints;

    return finish_numeric_arguments(types, numbers, constraints, valid);
}

static bool is_concrete_type_argument(Type* type)
{
    Type representation = get_type_representation(*type);
    bool value = representation.kind != TypeUnknown && representation.kind != TypeVoid;

    return value && representation.kind != TypeGeneric;
}

static bool validate_inferred_type_argument(ASTNode* candidate, Vector* types, size_t index, Token** uninferred)
{
    Type* type = types->data[index];

    if (type->kind == TypeUnknown && !*uninferred) {
        *uninferred = candidate->function_definition.generics->bindings.names.data[index];
    }

    Vector* constraints = &candidate->function_definition.generics->bindings.constraints;
    GenericConstraint* constraint = get_vector_at(constraints, index);

    if (!satisfies_constraint(constraint, *type)) {
        return false;
    }

    return is_concrete_type_argument(type);
}

static bool infer_result_arguments(const ASTNode* caller, const ASTNode* candidate, Vector* types)
{
    Type expected = caller->function_call.expected_result;

    if (expected.kind == TypeUnknown || expected.kind == TypeVoid) {
        return true;
    }

    Type pattern = candidate->function_definition.return_type_id;

    if (!has_unbound_type_argument(pattern, types)) {
        return true;
    }

    return infer_type_argument(pattern, expected, types, caller->function_call.type_args.count);
}

static bool infer_type_arguments(Analyzer* analyzer, ASTNode* caller, ASTNode* candidate, Vector* types,
    Token** uninferred)
{
    bool valid = infer_call_arguments(caller, candidate, types);
    valid = valid && infer_default_arguments(analyzer, candidate, caller->function_call.args.count, types);
    valid = valid && infer_result_arguments(caller, candidate, types);

    size_t index = 0;

    while (index < types->count && valid) {
        valid = validate_inferred_type_argument(candidate, types, index, uninferred);
        index++;
    }

    return valid;
}

static bool type_arguments_equal(Type* left, Type* right)
{
    return types_equal(*left, *right);
}

static bool specialization_matches(ASTNode* specialization, Vector* types)
{
    Vector* previous = &specialization->function_definition.generics->bindings.arguments;
    size_t index = 0;

    while (index < types->count && type_arguments_equal(previous->data[index], types->data[index])) {
        index++;
    }

    return index == types->count;
}

static ASTNode* find_specialization(ASTNode* candidate, Vector* types)
{
    Vector* specializations = &candidate->function_definition.generics->specializations->compound.statements;
    size_t index = 0;

    while (index < specializations->count && !specialization_matches(specializations->data[index], types)) {
        index++;
    }

    return get_vector_at(specializations, index);
}

static bool infer_constructor_arguments(ASTNode* call, Type pattern, Vector* types, const Vector* constraints)
{
    Vector* args = &call->function_call.args;
    const Vector* explicit = &call->function_call.type_args;
    bool tuple = pattern.kind == TypeTuple;
    bool accepts = tuple ? tuple_accepts_argument_count(pattern.tuple, args->count) : args->count == 1;

    if (args->count == 1 && !accepts) {
        Type actual = get_node_data_type(args->data[0]);

        return infer_type_argument(pattern, actual, types, explicit->count);
    }

    if (!accepts) {
        return false;
    }

    Vector* numbers = allocate_zeroed_memory(types->count, sizeof(Vector));
    bool valid = true;
    size_t count = tuple ? pattern.tuple->count : args->count;

    for (size_t i = 0; i < count && valid; i++) {
        Type field = tuple ? pattern.tuple->elements[i].type : pattern;
        bool supplied = i < args->count;
        bool unbound = has_unbound_type_argument(field, supplied ? explicit : types);
        ASTNode* argument = supplied ? args->data[i] : pattern.tuple->elements[i].default_value->prefix.expr;

        valid = !unbound || infer_constrained_argument(field, argument, explicit->count, types, constraints, numbers);
    }

    return finish_numeric_arguments(types, numbers, constraints, valid);
}

static bool constructor_types_are_concrete(Vector* types)
{
    size_t index = 0;

    while (index < types->count && is_concrete_type_argument(types->data[index])) {
        index++;
    }

    return index == types->count;
}

static bool infer_single_tuple_constructor(ASTNode* call, Type pattern, size_t count, Vector* types)
{
    if (pattern.kind != TypeTuple || call->function_call.args.count != 1) {
        return false;
    }

    if (!tuple_accepts_argument_count(pattern.tuple, 1)) {
        return false;
    }

    Type actual = get_node_data_type(call->function_call.args.data[0]);
    const Vector* explicit = &call->function_call.type_args;

    free_type_argument_vector(types);
    create_type_arguments(explicit, count, types);

    bool inferred = infer_type_argument(pattern, actual, types, explicit->count);

    return inferred && constructor_types_are_concrete(types);
}

void discard_generic_candidate(ASTNode* ast)
{
    if (!ast || !is_function_specialization(ast) || ast->function_definition.generics->cached) {
        return;
    }

    free_ast_node(ast);
}

void infer_constructor_type_arguments(ASTNode* call, Type pattern, const GenericBindings* bindings, Vector* types)
{
    Vector* explicit = &call->function_call.type_args;
    size_t count = bindings->names.count;

    create_type_arguments(explicit, count, types);

    bool inferred = infer_constructor_arguments(call, pattern, types, &bindings->constraints);

    if (inferred && constructor_types_are_concrete(types)) {
        return;
    }

    if (infer_single_tuple_constructor(call, pattern, count, types)) {
        return;
    }

    free_type_argument_vector(types);
    semantic_token_error("Cannot infer type arguments for type ", call->function_call.token);
}

bool infer_nominal_arguments(Type pattern, Type actual, size_t count, Vector* types)
{
    Vector explicit = {0};
    create_type_arguments(&explicit, count, types);
    bool inferred = infer_nominal_type_argument(pattern, actual, types, 0);

    return inferred && constructor_types_are_concrete(types);
}

ASTNode* prepare_generic_candidate(Analyzer* analyzer, ASTNode* caller, ASTNode* candidate, Token** uninferred)
{
    if (!is_generic_function(candidate)) {
        return caller->function_call.type_args.count ? NULL : candidate;
    }

    if (caller->function_call.type_args.count > candidate->function_definition.generics->bindings.names.count) {
        return NULL;
    }

    if (!function_accepts_argument_count(candidate, caller->function_call.args.count)) {
        return NULL;
    }

    Vector types;
    size_t count = candidate->function_definition.generics->bindings.names.count;

    create_type_arguments(&caller->function_call.type_args, count, &types);

    if (!infer_type_arguments(analyzer, caller, candidate, &types, uninferred)) {
        free_type_argument_vector(&types);

        return NULL;
    }

    ASTNode* specialization = find_specialization(candidate, &types);

    if (specialization) {
        free_type_argument_vector(&types);

        return specialization;
    }

    specialization = parse_function_specialization(candidate, &types);

    Scope* previous = analyzer->current_scope;

    analyzer->current_scope = candidate->function_definition.generics->declaration_scope;
    resolve_function_signature(analyzer, specialization);
    analyzer->current_scope = previous;

    return specialization;
}

void register_generic_function(Analyzer* analyzer, ASTNode* ast)
{
    Scope* parameters = create_scope(NULL);
    Vector* params = &ast->function_definition.params;
    bool has_default = false;
    bool defer_defaults = has_named_generic_parameter(ast);

    resolve_generic_constraints(analyzer, &ast->function_definition.generics->bindings.constraints);

    for (size_t i = 0; i < params->count; i++) {
        ASTNode* parameter = params->data[i];

        validate_generic_parameter(parameter, parameters, &has_default);
        analyze_generic_default(analyzer, parameter, defer_defaults);
    }

    free_scope(parameters);
    register_function_overload(analyzer->current_scope, ast);

    Scope* declaration_scope = copy_scope_chain(analyzer->current_scope);

    ast->function_definition.generics->declaration_scope = declaration_scope;
}

static void resolve_constraint(Analyzer* analyzer, GenericConstraint* constraint)
{
    if (constraint) {
        constraint->declaration = resolve_type_set(analyzer, constraint->name);
    }
}

void resolve_generic_constraints(Analyzer* analyzer, const Vector* constraints)
{
    for (size_t i = 0; i < constraints->count; i++) {
        resolve_constraint(analyzer, constraints->data[i]);
    }
}

void validate_type_constraint(const Vector* constraints, size_t index, Type argument, Token token)
{
    GenericConstraint* constraint = get_vector_at(constraints, index);

    if (satisfies_constraint(constraint, argument)) {
        return;
    }

    Vector unbound = {0};

    if (has_unbound_type_argument(argument, &unbound)) {
        return;
    }

    const char* name = get_data_type_name(argument);
    const char* set = constraint->declaration->type_declaration.id->chars;

    fatal_source_error(token.line, token.column, "Type %s does not satisfy constraint %s", name, set);
}
