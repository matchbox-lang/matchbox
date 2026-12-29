#ifndef TOKEN_H
#define TOKEN_H

#include "common/type.h"
#include <stdbool.h>
#include <stddef.h>

typedef enum TokenType
{
    TokenKeywordIf,
    TokenKeywordElse,
    TokenKeywordIn,
    TokenKeywordIs,
    TokenKeywordAlias,
    TokenKeywordType,
    TokenKeywordTypeof,
    TokenKeywordSizeof,
    TokenKeywordAlignof,
    TokenKeywordFor,
    TokenKeywordWhile,
    TokenKeywordMatch,
    TokenKeywordCase,
    TokenKeywordBreak,
    TokenKeywordContinue,
    TokenKeywordReturn,
    TokenKeywordYield,
    TokenKeywordAs,
    TokenKeywordVar,
    TokenKeywordLet,
    TokenKeywordStatic,
    TokenKeywordConst,
    TokenKeywordUse,
    TokenKeywordFrom,
    TokenKeywordClass,
    TokenKeywordProtocol,
    TokenKeywordEnum,
    TokenKeywordGet,
    TokenKeywordSet,
    TokenKeywordFunc,
    TokenKeywordTest,
    TokenKeywordInternal,
    TokenKeywordExternal,
    TokenKeywordPublic,
    TokenKeywordPrivate,
    TokenKeywordReadonly,
    TokenKeywordTransparent,
    TokenKeywordSelf,
    TokenKeywordSpawn,
    TokenKeywordAwait,
    TokenKeywordDefer,
    TokenKeywordTry,
    TokenKeywordVoid,
    TokenKeywordI8,
    TokenKeywordI16,
    TokenKeywordI32,
    TokenKeywordI64,
    TokenKeywordU8,
    TokenKeywordU16,
    TokenKeywordU32,
    TokenKeywordU64,
    TokenKeywordIsize,
    TokenKeywordUsize,
    TokenKeywordF32,
    TokenKeywordF64,
    TokenKeywordChar,
    TokenKeywordString,
    TokenKeywordBool,
    TokenKeywordTrue,
    TokenKeywordFalse,
    TokenKeywordAnd,
    TokenKeywordOr,
    TokenKeywordNot,
    TokenPlus,
    TokenMinus,
    TokenStar,
    TokenSlash,
    TokenPercent,
    TokenPower,
    TokenCoalesce,
    TokenEqual,
    TokenPlusEqual,
    TokenMinusEqual,
    TokenStarEqual,
    TokenSlashEqual,
    TokenPercentEqual,
    TokenPowerEqual,
    TokenCoalesceEqual,
    TokenEqualEqual,
    TokenNotEqual,
    TokenEqualEqualEqual,
    TokenNotEqualEqual,
    TokenEqualTilde,
    TokenNotTilde,
    TokenGreater,
    TokenGreaterEqual,
    TokenLess,
    TokenLessEqual,
    TokenSpaceship,
    TokenAmpersand,
    TokenPipe,
    TokenCircumflex,
    TokenLshift,
    TokenRshift,
    TokenTilde,
    TokenQuestion,
    TokenColon,
    TokenAndEqual,
    TokenOrEqual,
    TokenCircumflexEqual,
    TokenLshiftEqual,
    TokenRshiftEqual,
    TokenArrow,
    TokenSafeAccess,
    TokenPipeForward,
    TokenPipeBackward,
    TokenDollar,
    TokenRange,
    TokenRangeFromEnd,
    TokenSpread,
    TokenAt,
    TokenHash,
    TokenDot,
    TokenLparen,
    TokenRparen,
    TokenLsquare,
    TokenRsquare,
    TokenLbrace,
    TokenRbrace,
    TokenSemicolon,
    TokenComma,
    TokenIntegerLiteral,
    TokenFloatLiteral,
    TokenOctalLiteral,
    TokenHexadecimalLiteral,
    TokenBinaryLiteral,
    TokenCharacterLiteral,
    TokenStringLiteral,
    TokenIdentifier,
    TokenIncompleteInput,
    TokenEof,
    TokenUnknown
} TokenType;

typedef struct Token
{
    TokenType type;
    const char* chars;
    size_t length;
    int line;
    int column;
} Token;

TokenType get_assignment_binary_token(TokenType type);
TypeKind get_token_data_type(TokenType type);
const char* get_token_type_name(TokenType type);
bool is_assignment_token(TokenType type);
bool is_bool_operator_token(TokenType type);
bool is_character_comparison_token(TokenType type);
bool is_comparison_token(TokenType type);
bool is_equality_token(TokenType type);
bool is_factor_token(TokenType type);
bool is_float_assignment_token(TokenType type);
bool is_logical_token(TokenType type);
bool is_match_arm_end_token(TokenType type);
bool is_prefix_token(TokenType type);
bool is_shift_token(TokenType type);
bool is_term_token(TokenType type);
bool is_type_token(TokenType type);
bool is_wildcard_token(Token token);
void print_token_value(Token token);
bool token_texts_equal(const Token* left, const Token* right);

#endif
