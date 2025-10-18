#include <Severys/Frontend/AST.h>
#include <stdlib.h>
#include <string.h>

// ==============================
// === AST Creation
// ==============================
void ast_init(AST* ast) {
    ast->root = ast_create_node(AST_ROOT, (Token){0});
    ast->build_version = 1;
}

ASTNode* ast_create_node(ASTNodeType type, Token start) {
    ASTNode* node = (ASTNode*)malloc(sizeof(ASTNode));
    node->type = type;
    node->token_start = start;
    node->parent = NULL;
    node->children = NULL;
    node->child_count = 0;
    node->child_cap = 0;
    node->declared_type = NULL;
    node->inferred_type = NULL;
    node->version = 0;
    node->line_start = 0;
    node->line_end = 0;
    node->dirty = false;
    return node;
}

void ast_add_child(ASTNode* parent, ASTNode* child) {
    if (!parent || !child) return;
    if (parent->child_count >= parent->child_cap) {
        size_t new_cap = parent->child_cap ? parent->child_cap * 2 : 4;
        parent->children = (ASTNode**)realloc(parent->children, new_cap * sizeof(ASTNode*));
        parent->child_cap = new_cap;
    }
    parent->children[parent->child_count++] = child;
    child->parent = parent;
    child->version = parent->version; // Inherit version at creation
}

// ==============================
// === AST Mutation
// ==============================
void ast_remove_child(ASTNode* parent, ASTNode* child) {
    if (!parent || !child || !parent->children) return;

    for (size_t i = 0; i < parent->child_count; i++) {
        if (parent->children[i] == child) {
            // Shift remaining elements left
            memmove(&parent->children[i], &parent->children[i + 1],
                    (parent->child_count - i - 1) * sizeof(ASTNode*));
            parent->child_count--;
            break;
        }
    }
    child->parent = NULL;
}

// ==============================
// === AST Cleanup
// ==============================
void ast_free(ASTNode* node) {
    if (!node) return;

    for (size_t i = 0; i < node->child_count; i++) {
        ast_free(node->children[i]);
    }

    if (node->declared_type) typeinfo_free(node->declared_type);
    if (node->inferred_type) typeinfo_free(node->inferred_type);

    free(node->children);
    free(node);
}

void ast_free_all(AST* ast) {
    if (!ast || !ast->root) return;
    ast_free(ast->root);
    ast->root = NULL;
}

// ==============================
// === TypeInfo Management
// ==============================
TypeInfo* typeinfo_create(const char* name) {
    TypeInfo* t = (TypeInfo*)malloc(sizeof(TypeInfo));
    t->name = name ? strdup(name) : NULL;
    t->generics = NULL;
    t->flags = 0;
    return t;
}

void typeinfo_add_generic(TypeInfo* type, TypeInfo* generic) {
    if (!type || !generic) return;

    type->generics = (TypeInfo**)realloc(
        type->generics,
        (type->generic_count + 1) * sizeof(TypeInfo*)
    );

    type->generics[type->generic_count++] = generic;

    // Cap generics to 13 bits (8191 max)
    if (type->generic_count > 8191)
        type->generic_count = 8191;
}


void typeinfo_free(TypeInfo* type) {
    if (!type) return;
    for (size_t i = 0; i < type->generic_count; i++) {
        typeinfo_free(type->generics[i]);
    }
    free(type->generics);
    free(type->name);
    free(type);
}
