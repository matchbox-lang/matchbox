#include "compiler/generator/constructor.h"
#include "compiler/ast/ast.h"
#include "compiler/ast/query.h"
#include "compiler/generator/conversion.h"
#include "compiler/generator/generator.h"
#include "compiler/generator/value_ownership.h"

static Operand compile_reference_conversion(Compiler* compiler, ASTNode* ast)
{
    Type type = get_node_representation(ast);
    Operand reference = compile_reference_expression(compiler, ast->constructor_call.expr);

    if (is_slice_type(type.kind)) {
        return reference;
    }

    return dereference_operand(compiler, reference, type);
}

Operand compile_constructor_call(Compiler* compiler, ASTNode* ast)
{
    if (ast->constructor_call.reference_type != RefNone) {
        return compile_reference_conversion(compiler, ast);
    }

    Type type = get_node_representation(ast);

    if (type.kind == TypeTuple) {
        return compile_owned_expression(compiler, ast->constructor_call.expr, type);
    }

    return compile_explicitly_converted_expression(compiler, ast->constructor_call.expr,
        ast->constructor_call.type_id);
}
