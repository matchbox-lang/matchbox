#ifndef GENERATOR_CONTROL_FLOW_H
#define GENERATOR_CONTROL_FLOW_H

#include "compiler/generator/operand.h"

typedef struct LoopJumps
{
    struct LoopJumps* previous;
    const BlockCleanup* block_cleanup;
    Vector breaks;
    Vector continues;
} LoopJumps;

Operand allocate_branch_result(Compiler* compiler, Type type);
void begin_loop(Compiler* compiler, LoopJumps* loop);
Operand compile_conditional(Compiler* compiler, ASTNode* ast, bool reference);
Operand compile_conditional_branch(Compiler* compiler, ASTNode* branch, Type type, int destination, bool reference);
Operand compile_logical_binary(Compiler* compiler, ASTNode* ast);
void compile_loop_control(Compiler* compiler, ASTNode* ast);
void compile_while(Compiler* compiler, ASTNode* ast);
void end_loop(Compiler* compiler, LoopJumps* loop);
void patch_loop_jumps(Compiler* compiler, Vector* jumps);

#endif
