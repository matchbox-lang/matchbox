#ifndef GENERATOR_CONVERSION_H
#define GENERATOR_CONVERSION_H

#include "compiler/generator/operand.h"

Operand compile_bitcast(Compiler* compiler, ASTNode* ast, bool discard);
Operand compile_converted_expression(Compiler* compiler, ASTNode* ast, Type destination, bool reference);
Operand compile_explicitly_converted_expression(Compiler* compiler, ASTNode* expression, Type destination);
Operand convert_operand(Compiler* compiler, Operand operand, Type source, Type destination);

#endif
