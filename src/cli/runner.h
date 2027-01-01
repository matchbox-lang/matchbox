#ifndef RUNNER_H
#define RUNNER_H

#include "common/memory.h"
#include "compiler/ast/ast.h"
#include "runtime/module_object.h"
#include <stdbool.h>

typedef bool (*RunnerAction)(const void* data, MemoryGroup* result_memory);
ASTNode* analyze_source(const char* source, const char* path);
bool configure_package(const char* path, ModuleObject* module);
char* read_source(const char* path);
bool run_isolated(RunnerAction action, const void* data);
bool validate_source_path(const char* path);

#endif
