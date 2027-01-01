#include "compiler/analyzer/analyzer.h"
#include "common/vector.h"
#include "compiler/analyzer/aggregate_reference.h"
#include "compiler/analyzer/array.h"
#include "compiler/analyzer/builtin.h"
#include "compiler/analyzer/constructor.h"
#include "compiler/analyzer/control_flow.h"
#include "compiler/analyzer/conversion.h"
#include "compiler/analyzer/enum.h"
#include "compiler/analyzer/expression.h"
#include "compiler/analyzer/function.h"
#include "compiler/analyzer/index.h"
#include "compiler/analyzer/lifetime.h"
#include "compiler/analyzer/match.h"
#include "compiler/analyzer/reference.h"
#include "compiler/analyzer/slice.h"
#include "compiler/analyzer/tuple.h"
#include "compiler/analyzer/type_declaration.h"
#include "compiler/analyzer/validation.h"
#include "compiler/analyzer/variable.h"
#include "compiler/namespace.h"

static void release_finished_references(Analyzer* analyzer, ASTNode* ast, size_t position)
{
    ReferenceLifetimes* lifetimes = analyzer->reference_lifetimes;

    if (!lifetimes) {
        return;
    }

    schedule_reference_release(lifetimes, ast, position);
    release_inactive_reference_access(analyzer, &lifetimes->releases[position]);
}

static void analyze_pending_nodes(Analyzer* analyzer, Vector* nodes, size_t start, Type result)
{
    for (size_t i = start; i < nodes->count; i++) {
        ASTNode* ast = get_vector_at(nodes, i);
        analyzer->current_nodes = nodes;
        analyzer->next_node = i + 1;

        Type expected = i + 1 == nodes->count ? result : (Type){0};

        analyze_node_as(analyzer, ast, expected, RefNone);
        release_finished_references(analyzer, ast, i);
    }
}

static void analyze_nodes(Analyzer* analyzer, Vector* nodes, size_t start, bool track_lifetimes, Type result)
{
    size_t count = count_vector(nodes);

    if (start >= count) {
        return;
    }

    register_type_declarations(analyzer, nodes, start);

    ReferenceLifetimes lifetimes;
    ReferenceLifetimes* previous_lifetimes = analyzer->reference_lifetimes;
    Vector* previous_nodes = analyzer->current_nodes;
    size_t previous_next = analyzer->next_node;

    if (track_lifetimes) {
        init_reference_lifetimes(&lifetimes, nodes, start);
    }

    analyzer->reference_lifetimes = track_lifetimes ? &lifetimes : NULL;
    analyze_pending_nodes(analyzer, nodes, start, result);
    analyzer->reference_lifetimes = previous_lifetimes;
    analyzer->current_nodes = previous_nodes;
    analyzer->next_node = previous_next;

    if (track_lifetimes) {
        free_reference_lifetimes(&lifetimes, count);
    }
}

static void analyze_file(Analyzer* analyzer, ASTNode* file, size_t start)
{
    Scope* previous = analyzer->current_scope;
    analyzer->current_scope = file->compound.scope;

    analyze_nodes(analyzer, &file->compound.statements, start, !analyzer->repl_mode, (Type){0});
    validate_constant_expressions(file, start);
    analyzer->current_scope = previous;
}

bool analyze(Analyzer* analyzer, size_t start, bool repl_mode)
{
    analyzer->repl_mode = repl_mode;

    analyze_file(analyzer, analyzer->top_level, start);
    discard_transient_aggregate_references(analyzer);

    return true;
}

void analyze_branch_nodes(Analyzer* analyzer, Vector* nodes, Type result)
{
    analyze_nodes(analyzer, nodes, 0, true, result);
}

void analyze_expression_nodes(Analyzer* analyzer, Vector* nodes)
{
    analyze_nodes(analyzer, nodes, 0, true, (Type){0});
}

void analyze_node(Analyzer* analyzer, ASTNode* ast)
{
    analyze_node_as(analyzer, ast, (Type){0}, RefNone);
}

void analyze_node_as(Analyzer* analyzer, ASTNode* ast, Type expected, ReferenceType reference)
{
    if (expected.kind != TypeUnknown) {
        apply_declared_type(ast, expected, reference);
    }

    clear_aggregate_references(analyzer, ast);

    if (ast->type == ASTIndex || ast->type == ASTIndexAssignment) {
        resolve_type_member(analyzer, ast, expected);
    }

    switch (ast->type) {
        case ASTUse:
            if (ast->use.source) {
                analyze_file(analyzer, ast->use.file, 0);
            }

            register_import(analyzer, ast);
            break;
        case ASTEnumDeclaration:
        case ASTTypeDeclaration:
            resolve_type_declaration(analyzer, ast);
            break;
        case ASTArray:
            analyze_array(analyzer, ast);
            break;
        case ASTEnumValue:
            analyze_enum_value(analyzer, ast, false);
            break;
        case ASTTuple:
            analyze_tuple(analyzer, ast);
            break;
        case ASTSlice:
            return analyze_slice(analyzer, ast);
        case ASTIndex:
            analyze_index(analyzer, ast);
            break;
        case ASTIndexAssignment:
            analyze_index_assignment(analyzer, ast);
            break;
        case ASTAssignment:
            analyze_assignment(analyzer, ast);
            break;
        case ASTBinary:
            analyze_binary(analyzer, ast);
            break;
        case ASTBuiltinCall:
            analyze_builtin_call(analyzer, ast);
            break;
        case ASTStringInterpolation:
            analyze_string_interpolation(analyzer, ast);
            break;
        case ASTFor:
            analyze_for(analyzer, ast);
            break;
        case ASTBreak:
        case ASTContinue:
            analyze_loop_control(analyzer, ast);
            break;
        case ASTWhile:
            analyze_while(analyzer, ast);
            break;
        case ASTConditional:
            analyze_conditional(analyzer, ast);
            break;
        case ASTConstructorCall:
            analyze_constructor_call(analyzer, ast);
            break;
        case ASTFunctionCall:
            analyze_function_call(analyzer, ast);
            break;
        case ASTFunctionDefinition:
            analyze_function(analyzer, ast);
            break;
        case ASTTestBlock:
            analyze_test_block(analyzer, ast);
            break;
        case ASTMatch:
            analyze_match(analyzer, ast);
            break;
        case ASTParameter:
            analyze_parameter(analyzer, ast);
            break;
        case ASTPrefix:
            analyze_prefix(analyzer, ast, expected);
            break;
        case ASTReturn:
            analyze_return(analyzer, ast);
            break;
        case ASTBinding:
            analyze_binding(analyzer, ast);
            break;
        case ASTIdentifier:
            analyze_identifier(analyzer, ast, expected);
            break;
        default:
            break;
    }
}

void init_analyzer(Analyzer* analyzer, ASTNode* ast)
{
    init_vector(&analyzer->array_types);
    init_vector(&analyzer->escaping_allocations);
    init_vector(&analyzer->nominal_types);
    init_vector(&analyzer->enum_types);
    init_vector(&analyzer->tuple_types);
    init_table(&analyzer->aggregate_references, 128);

    analyzer->top_level = ast;
    analyzer->files = NULL;
    analyzer->aggregate_projection = false;
    analyzer->repl_mode = false;
    analyzer->function = NULL;
    analyzer->current_scope = ast->compound.scope;
    analyzer->constant_scope = NULL;
    analyzer->current_nodes = NULL;
    analyzer->next_node = 0;
    analyzer->reference_lifetimes = NULL;
    analyzer->function_path = NULL;
    analyzer->constant_functions = NULL;
    analyzer->loop_path = NULL;
}
