#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

// === CHARACTERS ===
typedef enum {
    CC_NONE = 0,
    CC_ALPHA,
    CC_DIGIT,
    CC_WHITESPACE,
    CC_OPERATOR,
    CC_PUNCT,
    CC_STRING,
    CC_UNICODE
} CharClass;


// === TOKENS ===
typedef enum {
    TOK_UNKNOWN = 0,
    TOK_IDENTIFIER,
    TOK_NUMBER,
    TOK_OPERATOR,
    TOK_WHITESPACE,
    TOK_KEYWORD,
    TOK_STRING,
    TOK_EOF,

    // Special chars
    TOK_AT,         // @
    TOK_SEMICOLON,  // ;
    TOK_COMMA,      // ,
    TOK_DOT,        // .
    TOK_DOLLAR,     // $
    TOK_COLON,      // :
    TOK_QUOTE,      // '
    TOK_DQUOTE,     // "
    TOK_BACKTICK,   // `
    TOK_LPAREN,     // (
    TOK_RPAREN,     // )
    TOK_LBRACKET,   // [
    TOK_RBRACKET,   // ]
    TOK_LBRACE,     // {
    TOK_RBRACE,     // }
    TOK_BACKSLASH,
    TOK_EQUALS      // =
} TokenType;


typedef struct {
    TokenType type : 5;
    unsigned start : 27;
} Token;


// === LEXER ===
typedef struct {
    const char *src;                        // pointer to the source string
    size_t length;                          // total length of the string
    size_t pos;                             // current position in the buffer
    size_t line_start;                      // first line character location
    TokenType special_char_token[128];      // a list of all special char tokens, ASCII only (0-127)
    size_t line_count;                      // total line count
    size_t* line_starts;                    // array of line start offsets
} Lexer;

typedef struct {
    Token *data;
    size_t count;
    size_t cap;
} TokenList;

typedef struct {
    TokenList tokens;
    uint64_t *line_hashes;
    size_t line_count;
} TokenCache;

// === Lexer interface ===
void lexer_init(Lexer *lx, const char *src, size_t len, const TokenType special_char_tokens[128]);
void lexer_compute_lines(Lexer* lx);
void lex_line(Lexer *lx, size_t line_start, size_t line_end, TokenList *out);
void relex_region(Lexer *lx, TokenCache *cache, size_t edit_pos);

// === Token helpers ===
void tokenlist_init(TokenList *list);
void tokenlist_push(TokenList *list, Token tok);
void tokenlist_clear(TokenList *list);

// === Cache management ===
void cache_init(TokenCache *cache, size_t line_count);
void cache_remove_range(TokenCache *cache, size_t start, size_t end);
void cache_insert_tokens(TokenCache *cache, const TokenList *tokens);

// === Utility ===
uint32_t utf8_next(const char **s);
uint64_t fnv64(const char *s, size_t len);
size_t find_line_start(const char *src, size_t pos);
size_t find_line_end(const char *src, size_t pos, size_t len);

// === Char classification ===
extern const CharClass char_table[256];
CharClass classify_unicode(uint32_t cp);