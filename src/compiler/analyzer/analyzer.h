#ifndef ANALYZER_H
#define ANALYZER_H

#include "common/table.h"
#include "compiler/ast/ast.h"
#include <stddef.h>

typedef struct FunctionPath FunctionPath;
typedef struct LoopPath LoopPath;
typedef struct ReferenceLifetimes ReferenceLifetimes;

typedef struct Analyzer
{
    ASTNode* top_level;
    ASTNode* files;
    bool aggregate_projection;
    bool repl_mode;
    Vector array_types;
    Vector escaping_allocations;
    Vector nominal_types;
    Vector enum_types;
    Vector tuple_types;
    Table aggregate_references;
    ASTNode* function;
    Scope* current_scope;
    Scope* constant_scope;
    Vector* current_nodes;
    size_t next_node;
    ReferenceLifetimes* reference_lifetimes;
    FunctionPath* function_path;
    FunctionPath* constant_functions;
    LoopPath* loop_path;
} Analyzer;

bool analyze(Analyzer* analyzer, size_t start, bool repl_mode);
void analyze_branch_nodes(Analyzer* analyzer, Vector* nodes, Type result);
void analyze_expression_nodes(Analyzer* analyzer, Vector* nodes);
void analyze_node(Analyzer* analyzer, ASTNode* ast);
void analyze_node_as(Analyzer* analyzer, ASTNode* ast, Type expected, ReferenceType reference);
void init_analyzer(Analyzer* analyzer, ASTNode* ast);

#endif
