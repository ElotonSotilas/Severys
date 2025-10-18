// Lexer.c (refactored, single-file, modular helpers)
// --------------------------------------------------
// Integrates: reserved single-char specials, composite operator runs,
// full numeric literal support, comments, string (including backtick multiline),
// and line indexing for incremental relex.

#include <Severys/Frontend/Lexer.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdbool.h>

// ==============================
// Char classification (unchanged)
const CharClass char_table[256] = {
    [0  ...  8]   = CC_NONE,
    [14 ... 31]   = CC_NONE,
    ['\t']        = CC_WHITESPACE,
    ['\n']        = CC_WHITESPACE,
    ['\v']        = CC_WHITESPACE,
    ['\f']        = CC_WHITESPACE,
    ['\r']        = CC_WHITESPACE,
    [' ']         = CC_WHITESPACE,

    ['0' ... '9'] = CC_DIGIT,
    ['A' ... 'Z'] = CC_ALPHA,
    ['a' ... 'z'] = CC_ALPHA,
    ['_'] = CC_ALPHA,

    ['+'] = CC_OPERATOR, ['-'] = CC_OPERATOR,
    ['*'] = CC_OPERATOR, ['/'] = CC_OPERATOR,
    ['%'] = CC_OPERATOR, ['='] = CC_OPERATOR,
    ['<'] = CC_OPERATOR, ['>'] = CC_OPERATOR,
    ['!'] = CC_OPERATOR, ['&'] = CC_OPERATOR,
    ['|'] = CC_OPERATOR, ['^'] = CC_OPERATOR,
    ['~'] = CC_OPERATOR, ['?'] = CC_OPERATOR,
    [':'] = CC_OPERATOR,

    ['('] = CC_PUNCT, [')'] = CC_PUNCT,
    ['['] = CC_PUNCT, [']'] = CC_PUNCT,
    ['{'] = CC_PUNCT, ['}'] = CC_PUNCT,
    [','] = CC_PUNCT, [';'] = CC_PUNCT,
    ['.'] = CC_PUNCT,

    ['"'] = CC_STRING,
    ['\''] = CC_STRING,

    [127] = CC_NONE,
    [128 ... 255] = CC_UNICODE
};

static const TokenType SEVERYS_DEFAULT_SPECIALS[128] = {
    ['@']  = TOK_AT,
    [';']  = TOK_SEMICOLON,
    [',']  = TOK_COMMA,
    ['.']  = TOK_DOT,
    ['$']  = TOK_DOLLAR,
    [':']  = TOK_COLON,
    ['\''] = TOK_QUOTE,
    ['"']  = TOK_DQUOTE,
    ['`']  = TOK_BACKTICK,
    ['(']  = TOK_LPAREN,
    [')']  = TOK_RPAREN,
    ['[']  = TOK_LBRACKET,
    [']']  = TOK_RBRACKET,
    ['{']  = TOK_LBRACE,
    ['}']  = TOK_RBRACE,
    ['\\'] = TOK_BACKSLASH,
    ['=']  = TOK_EQUALS
};

// ==============================
// UTF-8 helpers & Unicode classification
inline uint32_t utf8_next(const char **s) {
    const unsigned char *p = (const unsigned char*)*s;
    uint32_t cp;
    if (p[0] < 0x80) cp = p[0], (*s)++;
    else if ((p[0] & 0xE0) == 0xC0) cp = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F), (*s) += 2;
    else if ((p[0] & 0xF0) == 0xE0) cp = ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F), (*s) += 3;
    else cp = ((p[0] & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F), (*s) += 4;
    return cp;
}

static inline bool unicode_is_letter(uint32_t cp) {
    if (cp < 0x80) return false;
    if ((cp >= 0x00C0 && cp <= 0x02AF) ||
        (cp >= 0x0370 && cp <= 0x04FF) ||
        (cp >= 0x0530 && cp <= 0x1FFF) ||
        (cp >= 0x2C00 && cp <= 0x2FFF) ||
        (cp >= 0xA000 && cp <= 0xABFF) ||
        (cp >= 0x1100 && cp <= 0x11FF) ||
        (cp >= 0x3040 && cp <= 0x30FF) ||
        (cp >= 0xAC00 && cp <= 0xD7AF)) return true;
    if (cp == 0x200C || cp == 0x200D) return true;
    return false;
}

static inline bool unicode_is_digit(uint32_t cp) {
    if (cp >= '0' && cp <= '9') return true;
    if ((cp >= 0x0660 && cp <= 0x0669) ||
        (cp >= 0x06F0 && cp <= 0x06F9) ||
        (cp >= 0x0966 && cp <= 0x096F) ||
        (cp >= 0xFF10 && cp <= 0xFF19)) return true;
    return false;
}

static inline bool unicode_is_identifier_continue(uint32_t cp) {
    return unicode_is_letter(cp) || unicode_is_digit(cp) || cp == 0x005F;
}

static inline bool unicode_is_operator(uint32_t cp) {
    if ((cp >= 0x2200 && cp <= 0x22FF) ||
        (cp >= 0x2600 && cp <= 0x26FF) ||
        (cp >= 0x1F300 && cp <= 0x1F6FF) ||
        (cp >= 0x1F700 && cp <= 0x1F77F)) return true;
    return false;
}

// ==============================
// Utility functions
uint64_t fnv64(const char *s, size_t len) {
    uint64_t hash = 1469598103934665603ULL;
    for (size_t i = 0; i < len; i++) {
        hash ^= (unsigned char)s[i];
        hash *= 1099511628211ULL;
    }
    return hash;
}

size_t find_line_start(const char *src, size_t pos) {
    while (pos > 0 && src[pos - 1] != '\n') pos--;
    return pos;
}

size_t find_line_end(const char *src, size_t pos, size_t len) {
    while (pos < len && src[pos] != '\n') pos++;
    return pos;
}

// ==============================
// TokenList management
void tokenlist_init(TokenList *list) { list->data = NULL; list->count = 0; list->cap = 0; }

void tokenlist_push(TokenList *list, Token tok) {
    if (list->count >= list->cap) {
        size_t new_cap = list->cap ? list->cap * 2 : 32;
        list->data = realloc(list->data, new_cap * sizeof(Token));
        list->cap = new_cap;
    }
    list->data[list->count++] = tok;
}

void tokenlist_clear(TokenList *list) { list->count = 0; }

// ==============================
// Lexer initialization & line map
void lexer_init(Lexer *lx, const char *src, size_t len, const TokenType specials[128]) {
    lx->src = src;
    lx->length = len;
    lx->pos = 0;
    lx->line_start = 0;
    lx->line_starts = NULL;
    lx->line_count = 0;
    memcpy(lx->special_char_token, specials ? specials : SEVERYS_DEFAULT_SPECIALS, sizeof(TokenType) * 128);
}

void lexer_compute_lines(Lexer *lx) {
    size_t count = 1;
    for (size_t i = 0; i < lx->length; i++) if (lx->src[i] == '\n') count++;

    free(lx->line_starts);
    lx->line_starts = malloc(sizeof(size_t) * count);
    if (!lx->line_starts) { lx->line_count = 0; return; }

    lx->line_count = count;
    lx->line_starts[0] = 0;
    size_t idx = 1;
    for (size_t i = 0; i < lx->length && idx < count; i++)
        if (lx->src[i] == '\n') lx->line_starts[idx++] = i + 1;
}

// ==============================
// Helpers (punctuation, base digits)
static inline bool is_punct_char(char c) {
    return ispunct((unsigned char)c) && c != '"' && c != '\'' && c != '`' && c != '#';
}

static inline bool is_digit_base(char c, int base) {
    if (base <= 10) return c >= '0' && c < '0' + base;
    char lc = tolower((unsigned char)c);
    return (c >= '0' && c <= '9') || (lc >= 'a' && lc < 'a' + base - 10);
}

// ==============================
// Comment scanning
static void skip_single_line_comment(Lexer* lx, size_t line_end) {
    while (lx->pos < line_end && lx->src[lx->pos] != '\n') lx->pos++;
}

static void skip_multiline_comment(Lexer* lx) {
    while (lx->pos < lx->length) {
        if (lx->src[lx->pos] == '*' && lx->pos + 1 < lx->length && lx->src[lx->pos + 1] == '/') {
            lx->pos += 2; return;
        }
        lx->pos++;
    }
}


// ==============================
// Incremental re-lexing
void relex_region(Lexer *lx, TokenCache *cache, size_t edit_pos) {
    // Remove cached tokens for affected line
    if (!cache || !cache->tokens.data) return;
    size_t start = 0, end = cache->line_count;
    cache_remove_range(cache, start, end);

    // Re-lex affected region
    TokenList tmp; tokenlist_init(&tmp);
    size_t line_start = find_line_start(lx->src, edit_pos);
    size_t line_end = find_line_end(lx->src, edit_pos, lx->length);
    lex_line(lx, line_start, line_end, &tmp);
    cache_insert_tokens(cache, &tmp);
    tokenlist_clear(&tmp);
}

// ------------------------------
// Lex a number literal
// Handles: decimal, hex, binary, octal, underscores, optional minus, floats with dot, exponent
static TokenType lex_number(Lexer* lx, size_t line_end) {
    // optional leading '-'
    if (lx->src[lx->pos] == '-') {
        if (lx->pos + 1 < lx->length && isdigit((unsigned char)lx->src[lx->pos + 1]))
            lx->pos++;
        else
            return TOK_OPERATOR; // '-' alone is operator
    }

    int base = 10;
    if (lx->pos + 1 < lx->length && lx->src[lx->pos] == '0') {
        char n = tolower((unsigned char)lx->src[lx->pos + 1]);
        if (n == 'x') { base = 16; lx->pos += 2; }
        else if (n == 'b') { base = 2; lx->pos += 2; }
        else if (n == 'o') { base = 8; lx->pos += 2; }
    }

    bool has_dot = false, has_exp = false;
    while (lx->pos < lx->length && lx->pos < line_end) {
        char c = lx->src[lx->pos];
        if (c == '_') { lx->pos++; continue; }
        if (is_digit_base(c, base)) { lx->pos++; continue; }

        if (base == 10) {
            if (c == '.' && !has_dot && lx->pos + 1 < lx->length && lx->src[lx->pos + 1] != '\n' &&
                isdigit((unsigned char)lx->src[lx->pos + 1])) {
                has_dot = true; lx->pos++; continue;
            }
            if ((c == 'e' || c == 'E') && !has_exp) {
                size_t p = lx->pos + 1;
                if (p < lx->length && (lx->src[p] == '+' || lx->src[p] == '-')) p++;
                if (p < lx->length && isdigit((unsigned char)lx->src[p])) {
                    has_exp = true;
                    lx->pos++;
                    if (lx->src[lx->pos] == '+' || lx->src[lx->pos] == '-') lx->pos++;
                    while (lx->pos < lx->length && lx->pos < line_end && isdigit((unsigned char)lx->src[lx->pos])) lx->pos++;
                }
                continue;
            }
        }
        break;
    }

    return TOK_NUMBER;
}

// ------------------------------
// Lex an identifier (ASCII + Unicode)
// [A-Za-z_][A-Za-z0-9_]* plus Unicode continuation
static TokenType lex_identifier(Lexer* lx, size_t line_end) {
    while (lx->pos < lx->length && lx->pos < line_end) {
        unsigned char c = lx->src[lx->pos];
        if (char_table[c] == CC_ALPHA || isdigit(c)) { lx->pos++; continue; }

        // Unicode continuation
        if ((unsigned char)c >= 0x80) {
            const char *s = &lx->src[lx->pos];
            uint32_t cp = utf8_next(&s);
            if (unicode_is_identifier_continue(cp)) {
                lx->pos = (size_t)(s - lx->src);
                continue;
            }
        }
        break;
    }
    return TOK_IDENTIFIER;
}

// ------------------------------
// Lex operators or reserved single characters
// Handles composite operators, reserved tokens, and comments
static TokenType lex_operator_or_special(Lexer* lx, size_t line_end) {
    // Check for comment starts
    if (lx->src[lx->pos] == '/' && lx->pos + 1 < lx->length) {
        if (lx->src[lx->pos + 1] == '/') { skip_single_line_comment(lx, line_end); return TOK_WHITESPACE; }
        if (lx->src[lx->pos + 1] == '*') { lx->pos += 2; skip_multiline_comment(lx); return TOK_WHITESPACE; }
    }

    size_t start = lx->pos;
    while (lx->pos < lx->length && is_punct_char(lx->src[lx->pos])) lx->pos++;
    size_t len = lx->pos - start;

    if (len == 0) {
        unsigned char c = lx->src[lx->pos];
        TokenType reserved = (c < 128) ? lx->special_char_token[c] : TOK_UNKNOWN;
        lx->pos++;
        return (reserved != TOK_UNKNOWN) ? reserved : TOK_OPERATOR;
    }
    if (len == 1) {
        unsigned char c = lx->src[start];
        TokenType reserved = (c < 128) ? lx->special_char_token[c] : TOK_UNKNOWN;
        return (reserved != TOK_UNKNOWN) ? reserved : TOK_OPERATOR;
    }

    return TOK_OPERATOR; // composite operator
}

// ------------------------------
// Lex whitespace (except newline)
static TokenType lex_whitespace(Lexer* lx, size_t line_end) {
    while (lx->pos < lx->length &&
           isspace((unsigned char)lx->src[lx->pos]) &&
           lx->src[lx->pos] != '\n' &&
           lx->pos < line_end)
        lx->pos++;
    return TOK_WHITESPACE;
}

// ------------------------------
// Parses \uXXXX or \UXXXXXXXX sequences, returns codepoint, advances pos.
// Returns 0 on invalid escape.
static uint32_t parse_unicode_escape(Lexer *lx) {
    size_t start = lx->pos;
    if (lx->src[lx->pos] == 'u' && lx->pos + 4 < lx->length) {
        lx->pos++; // skip 'u'
        uint32_t cp = 0;
        for (int i = 0; i < 4; i++) {
            char c = lx->src[lx->pos++];
            if (c >= '0' && c <= '9') cp = (cp << 4) | (c - '0');
            else if (c >= 'a' && c <= 'f') cp = (cp << 4) | (c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') cp = (cp << 4) | (c - 'A' + 10);
            else { lx->pos = start; return 0; } // invalid
        }
        return cp;
    }
    else if (lx->src[lx->pos] == 'U' && lx->pos + 8 < lx->length) {
        lx->pos++; // skip 'U'
        uint32_t cp = 0;
        for (int i = 0; i < 8; i++) {
            char c = lx->src[lx->pos++];
            if (c >= '0' && c <= '9') cp = (cp << 4) | (c - '0');
            else if (c >= 'a' && c <= 'f') cp = (cp << 4) | (c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') cp = (cp << 4) | (c - 'A' + 10);
            else { lx->pos = start; return 0; } // invalid
        }
        return cp;
    }
    return 0;
}


// ------------------------------
// Lex char (UTF-8)
static TokenType lex_char(Lexer* lx, size_t line_end) {
    if (lx->src[lx->pos] != '\'') return TOK_UNKNOWN;
    lx->pos++; // skip opening '

    bool got_codepoint = false;

    while (lx->pos < lx->length && lx->src[lx->pos] != '\'' && lx->pos < line_end) {
        if (lx->src[lx->pos] == '\\') {
            lx->pos++; // skip backslash
            if (lx->pos >= lx->length) break;

            // skip escape character (you could validate here if needed)
            lx->pos++;
        } else {
            const char* s = &lx->src[lx->pos];
            utf8_next(&s); // advance past UTF-8 codepoint
            lx->pos = (size_t)(s - lx->src);
        }

        if (got_codepoint) {
            // more than one codepoint → invalid char literal
            while (lx->pos < lx->length && lx->src[lx->pos] != '\'') lx->pos++;
            if (lx->pos < lx->length) lx->pos++; // skip closing '
            return TOK_UNKNOWN;
        }
        got_codepoint = true;
    }

    if (lx->pos < lx->length && lx->src[lx->pos] == '\'') lx->pos++; // skip closing '
    return got_codepoint ? TOK_STRING : TOK_UNKNOWN;
}



// ------------------------------
// Lex a string literal "..." or `...` (backtick for multiline)
// Handles UTF-8 and simple escapes
static TokenType lex_string(Lexer* lx, size_t line_end) {
    char quote = lx->src[lx->pos++];
    bool is_multiline = (quote == '`');

    while (lx->pos < lx->length && (is_multiline || lx->pos < line_end)) {
        if (lx->src[lx->pos] == quote) {
            lx->pos++;
            break;
        } else if (lx->src[lx->pos] == '\\') {
            lx->pos++;
            if (lx->pos >= lx->length) break;

            char esc = lx->src[lx->pos];
            lx->pos++;

            switch (esc) {
                case 'n': case 't': case 'r': case '\\': case '\'': case '"': case '`': break;
                case 'u': case 'U': lx->pos--; parse_unicode_escape(lx); break;
                default: break;
            }
        } else if (!is_multiline && lx->src[lx->pos] == '\n') {
            break;
        } else {
            lx->pos++;
        }
    }

    return TOK_STRING;
}



// ==============================
// Lex a single line
void lex_line(Lexer *lx, size_t line_start, size_t line_end, TokenList *out) {
    lx->pos = line_start;

    while (lx->pos < line_end && lx->pos < lx->length) {
        char c = lx->src[lx->pos];
        Token tok = { .start = lx->pos, .type = TOK_UNKNOWN };

        // ==========================
        // Comments
        if (c == '/' && lx->pos + 1 < lx->length) {
            if (lx->src[lx->pos + 1] == '/') {
                lx->pos += 2;
                skip_single_line_comment(lx, line_end);
                continue;
            } else if (lx->src[lx->pos + 1] == '*') {
                lx->pos += 2;
                skip_multiline_comment(lx);
                continue;
            }
        }

        // ==========================
        // Numbers
        if (isdigit((unsigned char)c) || 
            (c == '-' && lx->pos + 1 < lx->length && isdigit((unsigned char)lx->src[lx->pos + 1]))) {
            tok.type = lex_number(lx, line_end);
            tokenlist_push(out, tok);
            continue;
        }

        // ==========================
        // Identifiers (ASCII + Unicode letters)
        if (isalpha((unsigned char)c) || c == '_' || ((unsigned char)c >= 0x80 && unicode_is_letter((uint32_t)(unsigned char)c))) {
            tok.type = lex_identifier(lx, line_end);
            tokenlist_push(out, tok);
            continue;
        }

        // ==========================
        // Operators / special punctuation
        if (is_punct_char(c) || ((unsigned char)c >= 0x80 && unicode_is_operator((uint32_t)(unsigned char)c)) ||
            ((unsigned char)c < 128 && lx->special_char_token[(unsigned char)c] != TOK_UNKNOWN)) {

            TokenType tt = lex_operator_or_special(lx, line_end);

            if (tt != TOK_WHITESPACE) { // skip comment tokens
                tok.type = tt;
                tokenlist_push(out, tok);
            }
            continue;
        }

        // ==========================
        // Whitespace (excluding newline)
        if (isspace((unsigned char)c) && c != '\n') {
            tok.type = lex_whitespace(lx, line_end);
            tokenlist_push(out, tok);
            continue;
        }

        // ==========================
        // String / Char literals
        if (c == '"') {
            tok.type = lex_string(lx, line_end); // "..." string
            tokenlist_push(out, tok);
            continue;
        } else if (c == '\'') {
            tok.type = lex_char(lx, line_end); // 'c' char
            tokenlist_push(out, tok);
            continue;
        } else if (c == '`') {
            tok.type = lex_string(lx, line_end); // `...` multiline string
            tokenlist_push(out, tok);
            continue;
        }

        // ==========================
        // Fallback unknown byte
        lx->pos++;
        tok.type = TOK_UNKNOWN;
        tokenlist_push(out, tok);
    }

    // Optionally push newline as a token
    if (line_end <= lx->length && line_end > 0 && lx->src[line_end - 1] == '\n') {
        tokenlist_push(out, (Token){ .start = line_end - 1, .type = TOK_WHITESPACE });
    }
}
