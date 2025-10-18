#pragma once
#include <Severys/Frontend/Lexer.h>
#include <Severys/Frontend/AST.h>

typedef struct {
    const char *name;
    const char *extension;
    void (*process_file)(const char *src, Lexer *lx, ASTNode *root);
} LanguagePlugin;
