#include "compiler/ast/control_flow.h"
#include "common/vector.h"
#include "compiler/ast/match.h"

static bool visit_statement_returns(Vector* statements, VisitReturn visit, void* context)
{
    bool complete = true;

    for (size_t i = 0; i < statements->count && complete; i++) {
        complete = visit_node_returns(statements->data[i], visit, context);
    }

    return complete;
}

static bool visit_match_returns(ASTNode* ast, VisitReturn visit, void* context)
{
    Vector* arms = &ast->match.arms;
    bool complete = true;

    for (size_t i = 0; i < arms->count && complete; i++) {
        MatchArm* arm = arms->data[i];
        complete = visit_node_returns(arm->branch, visit, context);
    }

    return complete;
}

static bool record_first_return(ASTNode* ast, void* context)
{
    ASTNode** result = context;
    *result = ast;

    return false;
}

ASTNode* find_node_return(ASTNode* ast)
{
    ASTNode* result = NULL;

    visit_node_returns(ast, record_first_return, &result);

    return result;
}

ASTNode* get_branch_result(ASTNode* branch)
{
    if (branch->type == ASTConditional) {
        return branch;
    }

    Vector* statements = &branch->compound.statements;
    size_t count = count_vector(statements);

    if (!count) {
        return NULL;
    }

    return get_vector_at(statements, count - 1);
}

static bool visit_conditional_returns(ASTNode* ast, VisitReturn visit, void* context)
{
    if (!visit_node_returns(ast->conditional.then_branch, visit, context)) {
        return false;
    }

    return visit_node_returns(ast->conditional.else_branch, visit, context);
}

bool visit_node_returns(ASTNode* ast, VisitReturn visit, void* context)
{
    if (!ast) {
        return true;
    }

    switch (ast->type) {
        case ASTReturn:
            return visit(ast, context);
        case ASTCompound:
            return visit_statement_returns(&ast->compound.statements, visit, context);
        case ASTFor:
            return visit_node_returns(ast->for_statement.body, visit, context);
        case ASTWhile:
            return visit_node_returns(ast->while_statement.body, visit, context);
        case ASTConditional:
            return visit_conditional_returns(ast, visit, context);
        case ASTMatch:
            return visit_match_returns(ast, visit, context);
        default:
            return true;
    }
}
