#ifndef ANALYZER_GENERIC_H
#define ANALYZER_GENERIC_H

#include "compiler/analyzer/analyzer.h"

void discard_generic_candidate(ASTNode* ast);
void infer_constructor_type_arguments(ASTNode* call, Type pattern, const GenericBindings* bindings, Vector* types);
bool infer_nominal_arguments(Type pattern, Type actual, size_t count, Vector* types);
ASTNode* prepare_generic_candidate(Analyzer* analyzer, ASTNode* caller, ASTNode* candidate, Token** uninferred);
void register_generic_function(Analyzer* analyzer, ASTNode* ast);
void resolve_generic_constraints(Analyzer* analyzer, const Vector* constraints);
void validate_type_constraint(const Vector* constraints, size_t index, Type argument, Token token);

#endif
