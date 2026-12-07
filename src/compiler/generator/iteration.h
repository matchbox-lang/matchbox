#ifndef GENERATOR_ITERATION_H
#define GENERATOR_ITERATION_H

typedef struct ASTNode ASTNode;
typedef struct Compiler Compiler;

void compile_for(Compiler* compiler, ASTNode* ast);

#endif
