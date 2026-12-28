#include "compiler/ast/match.h"
#include "common/memory.h"
#include "common/vector.h"

static bool are_simple_match_values(const Vector* values)
{
    size_t index = 0;

    while (index < values->count && is_simple_match_value(values->data[index])) {
        index++;
    }

    return index == values->count;
}

MatchArm* create_match_arm(ASTNode* ast)
{
    MatchArm* arm = allocate_zeroed_memory(1, sizeof(MatchArm));

    push_vector_item(&ast->match.arms, arm);

    return arm;
}

ASTNode* finish_conditional_match(ASTNode* ast, ASTNode* then_branch, ASTNode* fallback)
{
    MatchArm* arm = ast->match.arms.data[0];
    arm->branch = then_branch;

    if (fallback) {
        MatchArm* other = create_match_arm(ast);
        other->branch = fallback;
    }

    return ast;
}

void free_match_arm(MatchArm* arm)
{
    free_ast_node(arm->pattern);
    free_ast_node(arm->binding);
    free_ast_node(arm->guard);
    free_ast_node(arm->branch);
    free_memory(arm);
}

void free_match_arms(Vector* arms)
{
    size_t count = count_vector(arms);

    for (size_t i = 0; i < count; i++) {
        free_match_arm(arms->data[i]);
    }

    free_vector(arms);
}

bool is_literal_match_pattern(ASTNode* pattern)
{
    if (pattern->type == ASTInteger || pattern->type == ASTBoolean) {
        return true;
    }

    if (!is_match_alternative(pattern)) {
        return false;
    }

    bool left_literal = is_literal_match_pattern(pattern->binary.left_expr);

    return left_literal && is_literal_match_pattern(pattern->binary.right_expr);
}

bool is_match_alternative(ASTNode* pattern)
{
    return pattern->type == ASTBinary && pattern->binary.operator.type == TokenPipe;
}

bool is_simple_match_value(const ASTNode* ast)
{
    if (!ast) {
        return false;
    }

    switch (ast->type) {
        case ASTBoolean:
        case ASTCharacter:
        case ASTInteger:
        case ASTFloat:
        case ASTIdentifier:
            return true;
        case ASTBuiltinCall:
            return are_simple_match_values(&ast->builtin_call.args);
        default:
            return false;
    }
}

bool match_binds_payload(const MatchArm* arm)
{
    return arm->binding && arm->pattern && arm->pattern->type == ASTEnumValue;
}

bool match_has_wildcard(ASTNode* ast)
{
    size_t count = count_vector(&ast->match.arms);
    size_t index = 0;
    bool wildcard = false;

    while (index < count && !wildcard) {
        MatchArm* arm = get_vector_at(&ast->match.arms, index);

        wildcard = !arm->pattern && !arm->guard;
        index++;
    }

    return wildcard;
}
