#ifndef RUNNER_H
#define RUNNER_H

#include "common/memory.h"
#include "compiler/ast/ast.h"
#include <stdbool.h>

typedef bool (*RunnerAction)(const void* data, MemoryGroup* result_memory);
ASTNode* analyze_source(const char* source, const char* path);
char* read_source(const char* path);
bool run_isolated(RunnerAction action, const void* data);
bool validate_source_path(const char* path);

#endif
