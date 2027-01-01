#ifndef AST_H
#define AST_H

#include "common/string_view.h"
#include "common/type.h"
#include "common/vector.h"
#include "compiler/ast/binding.h"
#include "compiler/lexer/token.h"
#include "compiler/generic_bindings.h"
#include <stdint.h>

typedef struct Builtin Builtin;
typedef struct GenericFunction GenericFunction;
typedef struct FunctionEffects FunctionEffects;
typedef struct Scope Scope;
typedef struct StringObject StringObject;

typedef enum ASTNodeType
{
    ASTArray,
    ASTAssignment,
    ASTBinary,
    ASTBinding,
    ASTBoolean,
    ASTBreak,
    ASTBuiltinCall,
    ASTBuiltinConstant,
    ASTCharacter,
    ASTCompound,
    ASTConditional,
    ASTConstructorCall,
    ASTContinue,
    ASTEnumDeclaration,
    ASTEnumValue,
    ASTEnumVariant,
    ASTFloat,
    ASTFor,
    ASTFunctionCall,
    ASTFunctionDefinition,
    ASTIdentifier,
    ASTIndex,
    ASTIndexAssignment,
    ASTInteger,
    ASTMatch,
    ASTNone,
    ASTParameter,
    ASTPrefix,
    ASTReturn,
    ASTSlice,
    ASTString,
    ASTStringInterpolation,
    ASTTestBlock,
    ASTTuple,
    ASTTypeDeclaration,
    ASTUse,
    ASTWhile
} ASTNodeType;

typedef struct ASTNode
{
    ASTNodeType type;

    union {
        struct {
            Token name;
            Vector names;
            ASTNode* file;
            char* source;
            char* path;
            ASTNode* previous;
            ASTNode* previous_file;
            bool stdlib;
        } use;

        struct {
            Token token;
            Vector elements;
            Type type_id;
            bool flat;
            bool fill;
        } array;

        struct {
            Scope* scope;
            Token operator;
            Token token;
            ASTNode* expr;
            ASTNode* symbol;
            ASTNode* static_field;
            Type operand_type;
            bool initializes_binding;
            bool grouped;
        } assignment;

        struct {
            Token operator;
            ASTNode* left_expr;
            ASTNode* right_expr;
            Type type_id;
            Type operand_type;
        } binary;

        struct {
            Scope* scope;
            StringObject* id;
            Token token;
            size_t destructure_count;
            BindingType binding_type;
            BindingState binding_state;
            Type type_id;
            ReferenceType reference_type;
            Vector reference_origins;
            size_t shared_access_count;
            size_t exclusive_access_count;
            bool moved;
            Vector missing_leaves;
            bool reference_access_active;
            size_t read_count;
            size_t non_escaping_read_count;
            size_t discarded_read_count;
            bool discarded_reads_analyzed;
            bool address_taken;
            bool references_payload;
            bool is_private;
            bool is_static;
            ASTNode* expr;
        } binding;

        struct {
            bool value;
            Token token;
            Type type_id;
        } boolean_literal;

        struct {
            Token token;
        } loop_control;

        struct {
            Vector args;
            const Builtin* builtin;
            Token token;
            Type result;
        } builtin_call;

        struct {
            ASTNode* literal;
        } builtin_constant;

        struct {
            uint32_t value;
            Token token;
            Type type_id;
        } character_literal;

        struct {
            Scope* scope;
            Vector statements;
            bool flatten;
        } compound;

        struct {
            Token token;
            ASTNode* condition;
            ASTNode* then_branch;
            ASTNode* else_branch;
            Type type_id;
            ReferenceType reference_type;
            Vector reference_origins;
            bool expression;
        } conditional;

        struct {
            ASTNode* expr;
            Token token;
            Type type_id;
            ReferenceType reference_type;
            size_t variant;
        } constructor_call;

        struct {
            double value;
            Token token;
            Type type_id;
        } float_literal;

        struct {
            Token token;
            ASTNode* array;
            ASTNode* end;
            TypeKind range_kind;
            ASTNode* index;
            ASTNode* value;
            ASTNode* body;
        } for_statement;

        struct {
            Scope* scope;
            ASTNode* callee;
            Vector args;
            Vector type_args;
            StringObject* id;
            Token token;
            ASTNode* symbol;
            Vector reference_origins;
            Vector exclusive_argument_origins;
            Vector shared_argument_origins;
            Type constructor_type;
            Type expected_result;
        } function_call;

        struct {
            Scope* scope;
            StringObject* id;
            Token token;
            Vector params;
            FunctionEffects* effects;
            GenericFunction* generics;
            bool has_explicit_return_type;
            bool signature_resolved;
            bool is_private;
            Type return_type_id;
            ReferenceType return_reference_type;
            ASTNode* return_reference_origin;
            ASTNode* body;
            ASTNode* next_overload;
            size_t call_count;
        } function_definition;

        struct {
            Scope* scope;
            StringObject* id;
            Token token;
            ASTNode* symbol;
            ASTNode* static_field;
            Vector reference_origins;
        } identifier;

        struct {
            Token token;
            ASTNode* target;
            ASTNode* index;
            StringView field_name;
            ASTNode* value;
            Token operator;
            Type type_id;
            size_t position;
            bool constant;
            bool bracket_access;
            bool moves_value;
            Vector reference_origins;
        } index;

        struct {
            uint64_t value;
            Token token;
            Type type_id;
        } integer_literal;

        struct {
            Token token;
            ASTNode* subject;
            Vector arms;
            Type type_id;
            ReferenceType reference_type;
            Vector reference_origins;
            bool expression;
        } match;

        struct {
            Scope* scope;
            StringObject* id;
            Token token;
            Type type_id;
            ReferenceType reference_type;
            Vector reference_origins;
            size_t shared_access_count;
            size_t exclusive_access_count;
            bool moved;
            Vector missing_leaves;
            ASTNode* default_value;
            bool variable;
            bool variadic;
        } parameter;

        struct {
            Token operator;
            ASTNode* expr;
            Vector reference_origins;
            size_t constant_position;
            bool evaluated;
            Type type_id;
        } prefix;

        struct {
            Token token;
            ASTNode* expr;
        } return_statement;

        struct {
            Token token;
            ASTNode* expr;
            ASTNode* start;
            ASTNode* end;
            Type type_id;
            ReferenceType reference_type;
            Vector reference_origins;
        } slice;

        struct {
            StringObject* value;
            Token token;
            Type type_id;
        } string_literal;

        struct {
            Vector parts;
            Token token;
        } string_interpolation;

        struct {
            Token token;
            Token name;
            bool skipped;
            ASTNode* function;
        } test_block;

        struct {
            Token token;
            Vector elements;
            Type type_id;
            Vector field_names;
            bool initializer;
        } tuple;

        struct {
            Token token;
            StringObject* id;
            Type type_id;
            GenericBindings bindings;
            ReferenceType reference_type;
            Scope* scope;
            Vector terms;
            Vector variants;
            bool resolving;
            bool resolved;
            bool nominal;
            bool is_block;
            bool is_private;
        } type_declaration;

        struct {
            ASTNode* owner;
            Token token;
            Type payload;
            ReferenceType reference;
            ASTNode* previous;
        } enum_variant;

        struct {
            Token token;
            ASTNode* condition;
            ASTNode* body;
        } while_statement;
    };
} ASTNode;

Type add_implicit_generic_parameter(ASTNode* function, Token token);
void append_tuple_element(ASTNode* ast, ASTNode* element, StringView name);
void apply_tuple_defaults(ASTNode* ast, const TupleType* tuple);
void convert_call_to_builtin_call(ASTNode* ast, const Builtin* builtin, Type result);
void convert_call_to_constructor_call(ASTNode* ast, Type type, ReferenceType reference_type);
void convert_static_field(ASTNode* ast, ASTNode* field);
void convert_string_interpolation_to_builtin_call(ASTNode* ast, const Builtin* builtin);
void convert_tuple_initializer(ASTNode* ast, Type type);
void convert_variant(ASTNode* ast, Token token, Type type, size_t variant, bool pack);
ASTNode* copy_default_literal(const ASTNode* value);
ASTNode* create_array_node(Token token, Type type, bool flat);
ASTNode* create_assignment_node(Token operator, Token token, ASTNode* expr);
ASTNode* create_ast_node(ASTNodeType type);
ASTNode* create_binding_node(Token token, StringObject* id, BindingType binding_type);
ASTNode* create_binary_node(ASTNode* left_expr, ASTNode* right_expr, Token token);
ASTNode* create_boolean_node(Token token, bool value);
ASTNode* create_builtin_constant_node(ASTNode* literal);
ASTNode* create_character_node(Token token, uint32_t value);
ASTNode* create_compound_node(Scope* scope);
ASTNode* create_conditional_node(Token token, ASTNode* condition, ASTNode* then_branch, ASTNode* else_branch);
ASTNode* create_enum_value_node(Token token, Type type, size_t variant);
ASTNode* create_float_node(Token token, double value, Type type_id);
ASTNode* create_for_node(Token token);
ASTNode* create_function_call_node(Token token);
ASTNode* create_function_definition_node(Token token, StringObject* id);
ASTNode* create_identifier_node(Token token);
ASTNode* create_index_node(Token token, ASTNode* target, ASTNode* index);
ASTNode* create_integer_node(Token token, uint64_t value, Type type_id);
ASTNode* create_loop_control_node(Token token);
ASTNode* create_match_node(Token token);
ASTNode* create_member_access_node(Token token, ASTNode* target, bool call);
ASTNode* create_parameter_node(Token token, StringObject* id);
ASTNode* create_prefix_node(Token token, ASTNode* expr);
ASTNode* create_return_node(Token token, ASTNode* expr);
ASTNode* create_slice_node(Token token, ASTNode* expr, ASTNode* start);
ASTNode* create_string_interpolation_node(Token token);
ASTNode* create_string_node(Token token, StringObject* value);
ASTNode* create_test_block_node(Token token, StringObject* id);
ASTNode* create_tuple_node(Token token, bool initializer);
ASTNode* create_type_declaration_node(Token token, StringObject* id, TokenType keyword);
ASTNode* create_typed_binary_node(ASTNode* left, ASTNode* right, Token token, Type operand_type, Type result_type);
ASTNode* create_typed_boolean_node(Token token, bool value, Type type);
ASTNode* create_typed_character_node(Token token, uint32_t value, Type type);
ASTNode* create_while_node(Token token, ASTNode* condition, ASTNode* body);
void finish_function_generics(ASTNode* function);
void free_ast_node(ASTNode* ast);
void free_tuple_types(Vector* tuples);
void free_type_argument_vector(Vector* types);
bool function_accepts_argument_count(const ASTNode* function, size_t count);
bool function_signatures_equal(ASTNode* left, ASTNode* right);
ASTNode* get_function_analysis_body(const ASTNode* function);
ReferenceType get_parameter_argument_reference(ASTNode* parameter);
Type get_parameter_argument_type(ASTNode* parameter);
StringView get_tuple_literal_field_name(const ASTNode* ast, size_t index);
bool has_variadic_parameter(const Vector* params);
void initialize_destructuring(ASTNode* group, ASTNode* source, Token operator);
void initialize_function_generics(ASTNode* function, GenericBindings* parent, Vector* types, Token source);
bool is_function_specialization(const ASTNode* function);
bool is_generic_function(const ASTNode* function);
bool parameter_accepts_argument_reference(ASTNode* parameter, ASTNode* argument);
bool parameter_accepts_argument_type(ASTNode* parameter, ASTNode* argument);
void replace_ast_node(ASTNode* ast, ASTNode* replacement);
void set_declaration_private(ASTNode* ast);
bool tuple_field_supplied(const ASTNode* ast, const TupleType* tuple, size_t field, size_t argument);
void wrap_tuple_index(ASTNode* ast, Token token, size_t position);

#endif
