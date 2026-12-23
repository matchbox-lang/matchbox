#ifndef COMPILER_H
#define COMPILER_H

#include "common/vector.h"
#include "compiler/analyzer/analyzer.h"
#include "compiler/ast/ast.h"
#include "compiler/generator/storage_layout.h"
#include "compiler/parser/parser.h"
#include "runtime/function_object.h"
#include "runtime/module_object.h"
#include <stddef.h>

typedef struct BlockCleanup BlockCleanup;
typedef struct LoopJumps LoopJumps;

typedef enum CompileResult
{
    CompileError,
    CompileIncomplete,
    CompileSuccess
} CompileResult;

typedef struct Compiler
{
    Parser parser;
    Analyzer analyzer;
    Vector function_references;
    Vector omitted_statements;
    Vector repl_submission_boundaries;
    StorageLayout layout;
    CodeObject initializers;
    ModuleObject* module;
    FunctionObject* function;
    ASTNode* ast;
    LoopJumps* loop_jumps;
    const BlockCleanup* block_cleanup;
    size_t statement_index;
    size_t peephole_barrier;
    int register_count;
    int frame_base_count;
    bool repl_mode;
    OwnedMembers result_owned_members;
    bool test_mode;
    size_t test_index;
} Compiler;

bool compile(Compiler* compiler, const char* source);
CompileResult compile_repl(Compiler* compiler, const char* source);
void compile_repl_cleanup(Compiler* compiler);
bool compile_test(Compiler* compiler, const char* source, size_t test_index);
void free_compiler(Compiler* compiler);
void init_compiler(Compiler* compiler, ModuleObject* module);

#endif
