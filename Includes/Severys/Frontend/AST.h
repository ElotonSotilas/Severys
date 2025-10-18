#pragma once
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include <Severys/Frontend/Lexer.h>

// ==============================
// === AST Node Types
// ==============================
typedef enum {
    AST_ROOT = 0,
    AST_UNKNOWN,
    AST_LITERAL,
    AST_IDENTIFIER,
    AST_FUNCTION_DEF,
    AST_TYPE,
    AST_TYPE_INIT,
    AST_VAR_DECL,
    AST_CONST_DECL,
    AST_ASSIGNMENT,
    AST_RETURN,
    AST_BLOCK,
    AST_ENUM,
    AST_VARIANT,
    AST_FIELD_ACCESS,
    AST_USING,
    AST_OPERATOR,
    AST_OPERATOR_CALL,
    AST_OPERATOR_ASSOC,
    AST_OPERATOR_DEF,
    AST_MODIFIER_PUB,
    AST_KEYWORD,
    AST_KEYWORD_DEF,
    AST_LAMBDA,
    AST_PARAM,
    AST_PARAM_LIST,
    AST_ERROR,
    AST_CAPTURE_MODE
} ASTNodeType;

// ==============================
// === TypeInfo (inferred / declared types)
// ==============================
typedef struct TypeInfo {
    char* name;                    // e.g. "int32", "Vec", "MyEnum"

    struct TypeInfo** generics;    // Generic parameters (optional)
    union {
        struct {
            uint16_t generic_count : 13; // Up to 8191 generic params
            uint16_t is_packed     : 1;  // Bit 13
            uint16_t is_variant    : 1;  // Bit 14
            uint16_t is_enum       : 1;  // Bit 15
        };
        uint16_t flags;                  // Raw packed form
    };

} TypeInfo;

#define TYPEINFO_IS_STRUCT(t) (!(t)->is_variant && !(t)->is_enum)
#define TYPEINFO_KIND(t) ((t)->is_enum ? "enum" : (t)->is_variant ? "variant" : "type")
#define TYPEINFO_FLAG_PACKED(t) ((t)->is_packed)

// ==============================
// === AST Node Definition
// ==============================
typedef struct ASTNode {
    ASTNodeType type;
    Token token_start;              // Start token of node
    struct ASTNode* parent;
    struct ASTNode** children;
    size_t child_count;
    size_t child_cap;

    TypeInfo* declared_type;        // Explicit type (for var, const, etc.)
    TypeInfo* inferred_type;        // Inferred type (computed later)
    bool is_returned;               // Is this node returned from a block?
    uint16_t z_index;               // Z-index for operators.

    // Incremental versioning for live updates
    uint64_t version;               // Incremental build version
    uint32_t line_start, line_end;  // Cached line range in source
    bool dirty;                     // Marks node as outdated for rebuild
} ASTNode;

// ==============================
// === AST Root
// ==============================
typedef struct AST {
    ASTNode* root;
    uint64_t build_version;
} AST;

// ==============================
// === API
// ==============================
void ast_init(AST* ast);
ASTNode* ast_create_node(ASTNodeType type, Token start);
void ast_add_child(ASTNode* parent, ASTNode* child);
void ast_remove_child(ASTNode* parent, ASTNode* child);
void ast_free(ASTNode* node);
void ast_free_all(AST* ast);
TypeInfo* typeinfo_create(const char* name);
void typeinfo_add_generic(TypeInfo* type, TypeInfo* generic);
void typeinfo_free(TypeInfo* type);
