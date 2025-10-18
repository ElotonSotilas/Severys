#include "Severys/Frontend/Lexer.h"
#include <Severys/Frontend/AST.h>
#include <Severys/Frontend/ASTBuilder.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdbool.h>

// ==============================
// === Builder Initialization
// ==============================
void astbuilder_init(ASTBuilder* builder, AST* ast, Lexer* lexer) {
    builder->ast = ast;
    builder->lexer = lexer;
}

// ==============================
// === Incremental AST
// ==============================
void astbuilder_build(ASTBuilder* builder) {
    TokenList tokens;
    tokenlist_init(&tokens);

    lex_line(builder->lexer, 0, builder->lexer->length, &tokens);

    size_t idx = 0;
    while (idx < tokens.count) {
        ASTNode* stmt = parse_statement(builder, &tokens, &idx);
        if (stmt) ast_add_child(builder->ast->root, stmt);
    }
}

void astbuilder_rebuild_line(ASTBuilder* builder, size_t line_index) {
    if (line_index >= builder->lexer->line_count) return;

    size_t line_start = builder->lexer->line_starts[line_index];
    size_t line_end;
    if (line_index + 1 < builder->lexer->line_count)
        line_end = builder->lexer->line_starts[line_index + 1] - 1;
    else
        line_end = builder->lexer->length;

    TokenList tokens;
    tokenlist_init(&tokens);
    lex_line(builder->lexer, line_start, line_end, &tokens);

    for (size_t i = 0; i < builder->ast->root->child_count; i++) {
        ASTNode* child = builder->ast->root->children[i];
        if (child->token_start.start >= line_start && child->token_start.start < line_end) {
            ast_remove_child(builder->ast->root, child);
            i--;
        }
    }

    size_t idx = 0;
    while (idx < tokens.count) {
        ASTNode* stmt = parse_statement(builder, &tokens, &idx);
        if (stmt) ast_add_child(builder->ast->root, stmt);
    }
}

// ==============================
// === Parsing helpers
// ==============================
static bool token_is_keyword(Token* tok, const char* src, const char* kw, size_t next_start, size_t src_len) {
    size_t tok_len = next_start > tok->start ? next_start - tok->start : src_len - tok->start;
    size_t kw_len = strlen(kw);
    if (tok_len != kw_len) return false;
    return memcmp(&src[tok->start], kw, kw_len) == 0;
}

static const char* get_token_text(Token* tok, const char* src, size_t next_start, size_t src_len) {
    size_t len = next_start > tok->start ? next_start - tok->start : src_len - tok->start;
    char* buf = malloc(len+1);
    memcpy(buf, &src[tok->start], len);
    buf[len] = '\0';
    return buf;
}

// ==============================
// === Parsing types
// ==============================
ASTNode* parse_type(ASTBuilder* builder, TokenList* tokens, size_t* idx) {
    if (*idx >= tokens->count) return NULL;

    Token* tok = &tokens->data[*idx];
    ASTNode* node = NULL;
    const char* src = builder->lexer->src;
    size_t next_start = (*idx + 1 < tokens->count) ? tokens->data[*idx + 1].start : builder->lexer->length;

    if (tok->type == TOK_IDENTIFIER) {
        const char* name = get_token_text(tok, src, next_start, builder->lexer->length);
        if (strncmp(name,"int",3) == 0 || strncmp(name,"uint",4) == 0 || strncmp(name,"float",5) == 0) {
            node = ast_create_node(AST_TYPE, *tok);
        } else {
            node = ast_create_node(AST_UNKNOWN, *tok);
        }
        free((void*)name);
        (*idx)++;
    } else {
        node = ast_create_node(AST_UNKNOWN, *tok);
        (*idx)++;
    }

    return node;
}

// ==============================
// === Right-associative assignment parsing
// ==============================
ASTNode* parse_assignment_chain(ASTBuilder* builder, TokenList* tokens, size_t* idx) {
    ASTNode* left = parse_expression(builder, tokens, idx);
    if (!left) return NULL;

    while (*idx < tokens->count &&
           tokens->data[*idx].type == TOK_OPERATOR &&
           builder->lexer->src[tokens->data[*idx].start] == '=') {

        Token eq_tok = tokens->data[*idx];
        (*idx)++;

        ASTNode* right = parse_assignment_chain(builder, tokens, idx);
        if (!right) right = ast_create_node(AST_UNKNOWN, eq_tok);

        ASTNode* assign = ast_create_node(AST_ASSIGNMENT, eq_tok);
        ast_add_child(assign, left);
        ast_add_child(assign, right);
        left = assign;  // right-associative
    }

    return left;
}

// ==============================
// === Parsing type initialisers
// ==============================
ASTNode* parse_type_initialiser(ASTBuilder* builder, TokenList* tokens, size_t* idx) {
    if (*idx >= tokens->count || tokens->data[*idx].type != TOK_LBRACE)
        return NULL;

    Token lbrace = tokens->data[*idx];
    (*idx)++;
    ASTNode* node = ast_create_node(AST_TYPE_INIT, lbrace);

    while (*idx < tokens->count && tokens->data[*idx].type != TOK_RBRACE) {
        Token tok = tokens->data[*idx];

        if (tok.type == TOK_DOT) {
            (*idx)++;
            if (*idx >= tokens->count || tokens->data[*idx].type != TOK_IDENTIFIER)
                return ast_create_node(AST_ERROR, tok);

            ASTNode* field = ast_create_node(AST_FIELD_ACCESS, tokens->data[*idx]);
            (*idx)++;

            if (*idx < tokens->count && tokens->data[*idx].type == TOK_OPERATOR &&
                builder->lexer->src[tokens->data[*idx].start] == '=') {
                (*idx)++;
                ASTNode* value = parse_assignment_chain(builder, tokens, idx);
                ASTNode* assign = ast_create_node(AST_ASSIGNMENT, tok);
                ast_add_child(assign, field);
                ast_add_child(assign, value);
                ast_add_child(node, assign);
            } else {
                return ast_create_node(AST_ERROR, tok);
            }

            // optional comma
            if (*idx < tokens->count && tokens->data[*idx].type == TOK_COMMA) (*idx)++;
        } else {
            return ast_create_node(AST_ERROR, tok);
        }
    }

    if (*idx < tokens->count && tokens->data[*idx].type == TOK_RBRACE) (*idx)++;
    return node;
}

// ==============================
// === Parsing lambdas
// ==============================
ASTNode* parse_lambda(ASTBuilder* builder, TokenList* tokens, size_t* idx) {
    if (*idx >= tokens->count) return NULL;
    Token* tok = &tokens->data[*idx];

    (*idx)++;
    if (*idx >= tokens->count || tokens->data[*idx].type != TOK_LPAREN)
        return ast_create_node(AST_ERROR, *tok);

    (*idx)++; // skip '('
    ASTNode* lambda = ast_create_node(AST_LAMBDA, *tok);

    while (*idx < tokens->count && tokens->data[*idx].type != TOK_RPAREN) {
        if (tokens->data[*idx].type == TOK_IDENTIFIER) {
            ASTNode* param = ast_create_node(AST_PARAM, tokens->data[*idx]);
            ast_add_child(lambda, param);
        }
        (*idx)++;
    }

    if (*idx < tokens->count && tokens->data[*idx].type == TOK_RPAREN)
        (*idx)++;

    // Capture mode
    if (*idx < tokens->count) {
        Token* cap_tok = &tokens->data[*idx];
        size_t next_start = (*idx + 1 < tokens->count) ? tokens->data[*idx + 1].start : builder->lexer->length;
        if (token_is_keyword(cap_tok, builder->lexer->src, "ref", next_start, builder->lexer->length) ||
            token_is_keyword(cap_tok, builder->lexer->src, "copy", next_start, builder->lexer->length) ||
            token_is_keyword(cap_tok, builder->lexer->src, "move", next_start, builder->lexer->length)) {
            ASTNode* cap = ast_create_node(AST_CAPTURE_MODE, *cap_tok);
            ast_add_child(lambda, cap);
            (*idx)++;
        }
    }

    // Body
    if (*idx < tokens->count && tokens->data[*idx].type == TOK_LBRACE) {
        (*idx)++;
        ASTNode* body = ast_create_node(AST_BLOCK, tokens->data[*idx]);
        while (*idx < tokens->count && tokens->data[*idx].type != TOK_RBRACE) {
            ASTNode* stmt = parse_statement(builder, tokens, idx);
            if (stmt) ast_add_child(body, stmt);
            else (*idx)++;
        }
        if (*idx < tokens->count && tokens->data[*idx].type == TOK_RBRACE)
            (*idx)++;
        ast_add_child(lambda, body);
    }

    return lambda;
}

// ==============================
// === Parsing expressions (with lambdas, operators)
// ==============================
ASTNode* parse_expression(ASTBuilder* builder, TokenList* tokens, size_t* idx) {
    if (*idx >= tokens->count) return NULL;

    Token* tok = &tokens->data[*idx];
    ASTNode* node = NULL;

    if (tok->type == TOK_BACKSLASH) {
        node = parse_lambda(builder, tokens, idx);
    } else if (tok->type == TOK_NUMBER || tok->type == TOK_STRING) {
        node = ast_create_node(AST_LITERAL, *tok);
        (*idx)++;
    } else if (tok->type == TOK_IDENTIFIER) {
        node = ast_create_node(AST_UNKNOWN, *tok);
        (*idx)++;
    } else {
        return NULL;
    }

    // Operator chains except '='
    while (*idx < tokens->count &&
           tokens->data[*idx].type == TOK_OPERATOR &&
           builder->lexer->src[tokens->data[*idx].start] != '=') {

        Token op_tok = tokens->data[*idx];
        (*idx)++;
        ASTNode* right = parse_expression(builder, tokens, idx);
        if (!right) break;

        ASTNode* op_node = ast_create_node(AST_OPERATOR_CALL, op_tok);
        ast_add_child(op_node, node);
        ast_add_child(op_node, right);
        node = op_node;
    }

    return node;
}

// ==============================
// === Parsing statements
// ==============================
ASTNode* parse_statement(ASTBuilder* builder, TokenList* tokens, size_t* idx) {
    if (*idx >= tokens->count) return NULL;

    Token* tok = &tokens->data[*idx];
    ASTNode* node = NULL;
    const char* src = builder->lexer->src;
    size_t next_start = (*idx + 1 < tokens->count) ? tokens->data[*idx + 1].start : builder->lexer->length;

    bool pub_mod = false;
    if (token_is_keyword(tok, src, "pub", next_start, builder->lexer->length)) {
        pub_mod = true;
        (*idx)++;
        tok = (*idx < tokens->count) ? &tokens->data[*idx] : tok;
        next_start = (*idx + 1 < tokens->count) ? tokens->data[*idx + 1].start : builder->lexer->length;
    }

    // --- Var/Const declaration with optional type and initializer
    if (token_is_keyword(tok, src, "var", next_start, builder->lexer->length) ||
        token_is_keyword(tok, src, "const", next_start, builder->lexer->length)) {

        bool is_const = token_is_keyword(tok, src, "const", next_start, builder->lexer->length);
        (*idx)++;

        if (*idx >= tokens->count || tokens->data[*idx].type != TOK_IDENTIFIER)
            return ast_create_node(AST_ERROR, tokens->data[*idx-1]);

        Token var_tok = tokens->data[*idx];
        (*idx)++;

        ASTNode* var_node = ast_create_node(is_const ? AST_CONST_DECL : AST_VAR_DECL, var_tok);

        // optional type
        if (*idx < tokens->count && tokens->data[*idx].type == TOK_COLON) {
            (*idx)++;
            ASTNode* type_node = parse_type(builder, tokens, idx);
            if (type_node) ast_add_child(var_node, type_node);
        }

        // optional initializer
        if (*idx < tokens->count && tokens->data[*idx].type == TOK_EQUALS) {
            (*idx)++;
            ASTNode* rhs = parse_assignment_chain(builder, tokens, idx);
            if (!rhs) rhs = ast_create_node(AST_UNKNOWN, tokens->data[*idx-1]);
            ASTNode* assign_node = ast_create_node(AST_ASSIGNMENT, tokens->data[*idx-1]);
            ast_add_child(assign_node, var_node);
            ast_add_child(assign_node, rhs);
            return assign_node;
        }

        return var_node;
    }

    // --- Operator definition
    if (token_is_keyword(tok, src, "infix", next_start, builder->lexer->length) ||
        token_is_keyword(tok, src, "infixl", next_start, builder->lexer->length) ||
        token_is_keyword(tok, src, "infixr", next_start, builder->lexer->length) ||
        token_is_keyword(tok, src, "prefix", next_start, builder->lexer->length) ||
        token_is_keyword(tok, src, "suffix", next_start, builder->lexer->length)) {

        ASTNode* op_def = ast_create_node(AST_OPERATOR_DEF, *tok);
        if (pub_mod) {
            ASTNode* pub_node = ast_create_node(AST_MODIFIER_PUB, tokens->data[*idx-1]);
            ast_add_child(op_def, pub_node);
        }

        (*idx)++;
        uint16_t z_index = 0;
        if (*idx < tokens->count && tokens->data[*idx].type == TOK_LPAREN) {
            (*idx)++;
            if (*idx < tokens->count && tokens->data[*idx].type == TOK_NUMBER) {
                z_index = (uint16_t) atoi(get_token_text(&tokens->data[*idx], src, next_start, builder->lexer->length));
                (*idx)++;
            }
            if (*idx < tokens->count && tokens->data[*idx].type == TOK_RPAREN) (*idx)++;
        }

        op_def->z_index = z_index;

        if (*idx < tokens->count && token_is_keyword(&tokens->data[*idx], src, "operator", next_start, builder->lexer->length))
            (*idx)++;
        else
            return ast_create_node(AST_ERROR, tokens->data[*idx]);

        if (*idx >= tokens->count) return ast_create_node(AST_ERROR, tokens->data[*idx-1]);
        Token op_symbol_tok = tokens->data[*idx];
        (*idx)++;

        if (*idx < tokens->count && tokens->data[*idx].type == TOK_LPAREN) {
            (*idx)++;
            ASTNode* param_list = ast_create_node(AST_PARAM_LIST, op_symbol_tok);
            while (*idx < tokens->count && tokens->data[*idx].type != TOK_RPAREN) {
                if (tokens->data[*idx].type == TOK_IDENTIFIER) {
                    ASTNode* param = ast_create_node(AST_PARAM, tokens->data[*idx]);
                    ast_add_child(param_list, param);
                }
                (*idx)++;
            }
            if (*idx < tokens->count && tokens->data[*idx].type == TOK_RPAREN) (*idx)++;
            ast_add_child(op_def, param_list);
        }

        if (*idx < tokens->count && tokens->data[*idx].type == TOK_COLON) {
            (*idx)++;
            ASTNode* ret_type = parse_type(builder, tokens, idx);
            if (ret_type) ast_add_child(op_def, ret_type);
        }

        if (*idx < tokens->count && tokens->data[*idx].type == TOK_LBRACE) {
            (*idx)++;
            ASTNode* body = ast_create_node(AST_BLOCK, tokens->data[*idx]);
            while (*idx < tokens->count && tokens->data[*idx].type != TOK_RBRACE) {
                ASTNode* stmt = parse_statement(builder, tokens, idx);
                if (stmt) ast_add_child(body, stmt);
                else (*idx)++;
            }
            if (*idx < tokens->count && tokens->data[*idx].type == TOK_RBRACE) (*idx)++;
            ast_add_child(op_def, body);
        }

        node = op_def;
    }
    // --- Function definition
    else if (tok->type == TOK_IDENTIFIER && token_is_keyword(tok, src, "fn", next_start, builder->lexer->length)) {
        (*idx)++;
        ASTNode* fn = ast_create_node(AST_FUNCTION_DEF, *tok);
        if (pub_mod) {
            ASTNode* pub_node = ast_create_node(AST_MODIFIER_PUB, tokens->data[*idx-1]);
            ast_add_child(fn, pub_node);
        }

        if (*idx < tokens->count && tokens->data[*idx].type == TOK_IDENTIFIER) {
            ASTNode* name = ast_create_node(AST_IDENTIFIER, tokens->data[*idx]);
            ast_add_child(fn, name);
            (*idx)++;
        }

        if (*idx < tokens->count && tokens->data[*idx].type == TOK_LPAREN) {
            (*idx)++;
            while (*idx < tokens->count && tokens->data[*idx].type != TOK_RPAREN) {
                if (tokens->data[*idx].type == TOK_IDENTIFIER) {
                    ASTNode* param = ast_create_node(AST_PARAM, tokens->data[*idx]);
                    ast_add_child(fn, param);
                }
                (*idx)++;
            }
            if (*idx < tokens->count && tokens->data[*idx].type == TOK_RPAREN) (*idx)++;
        }

        if (*idx < tokens->count && tokens->data[*idx].type == TOK_COLON) {
            (*idx)++;
            ASTNode* ret_type = parse_type(builder, tokens, idx);
            if (ret_type) ast_add_child(fn, ret_type);
        }

        if (*idx < tokens->count && tokens->data[*idx].type == TOK_LBRACE) {
            (*idx)++;
            ASTNode* body = ast_create_node(AST_BLOCK, tokens->data[*idx]);
            while (*idx < tokens->count && tokens->data[*idx].type != TOK_RBRACE) {
                ASTNode* stmt = parse_statement(builder, tokens, idx);
                if (stmt) ast_add_child(body, stmt);
                else (*idx)++;
            }
            if (*idx < tokens->count && tokens->data[*idx].type == TOK_RBRACE) (*idx)++;
            ast_add_child(fn, body);
        }

        node = fn;
    }
    // --- Lambda
    else if (tok->type == TOK_BACKSLASH) {
        node = parse_assignment_chain(builder, tokens, idx);
    }
    // --- Fallback expression
    else {
        node = parse_assignment_chain(builder, tokens, idx);
        if (!node) {
            node = ast_create_node(AST_UNKNOWN, *tok);
            (*idx)++;
        }
    }

    return node;
}
