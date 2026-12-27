#ifndef VM_H
#define VM_H

#include "common/random.h"
#include "runtime/module_object.h"
#include "vm/opcode.h"

#define STACK_MAX 1024

typedef struct VM
{
    Value stack[STACK_MAX];
    Instruction* ip;
    Value* fp;
    ValueArray globals;
    Random random;
    ModuleObject* module;
    bool exit_requested;
    int exit_status;
} VM;

void free_vm(VM* vm);
void init_vm(VM* vm, ModuleObject* module);
int interpret(VM* vm);

#endif
