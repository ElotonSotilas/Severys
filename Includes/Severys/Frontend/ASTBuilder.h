#pragma once
#include <Severys/Frontend/AST.h>
#include <Severys/Frontend/Lexer.h>
#include <stdbool.h>
#include <stddef.h>

typedef struct ASTBuilder {
    AST* ast;
    Lexer* lexer;
} ASTBuilder;

// Initialization
void astbuilder_init(ASTBuilder* builder, AST* ast, Lexer* lexer);

// Full AST rebuild
void astbuilder_build(ASTBuilder* builder);

// Incremental AST for a single line
void astbuilder_rebuild_line(ASTBuilder* builder, size_t line_index);

// Parsing helpers
ASTNode* parse_statement(ASTBuilder* builder, TokenList* tokens, size_t* idx);
ASTNode* parse_expression(ASTBuilder* builder, TokenList* tokens, size_t* idx);
ASTNode* parse_type(ASTBuilder* builder, TokenList* tokens, size_t* idx);