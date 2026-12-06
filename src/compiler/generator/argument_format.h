#ifndef GENERATOR_ARGUMENT_FORMAT_H
#define GENERATOR_ARGUMENT_FORMAT_H

#include "runtime/argument_format.h"
#include "runtime/module_object.h"

ArgumentFormat compile_argument_format(ModuleObject* module, Type type);
bool matches_argument_format(const ArgumentFormat* format, Type type);

#endif
