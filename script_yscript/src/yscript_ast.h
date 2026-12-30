#pragma once
// Lossless structured AST, forgiving Recursive Descent + Pratt parser, and canonical formatter
// for YScript (.yscript).
//
// All AST buffers are owned by a single ALLOCATOR (with a growable LINEAR_ALLOCATOR for source
// copy & arena storage) and released in one yscript_ast_destroy() call. Trivia (comments,
// blank lines, # @layout metadata) and raw spans of recovered STMT_ERROR/EXPR_ERROR nodes
// are preserved so text <-> visual graph round-trips never drop user code.

#include "defines.h"
#include "memory/allocator.h"
#include "memory/linear_allocator.h"

#define YSCRIPT_AST_NONE 0xFFFFFFFFU

typedef struct YSCRIPT_SPAN {
    u32 offset;
    u32 length;
    u32 line;
    u32 column;
} YSCRIPT_SPAN;

typedef enum E_YSCRIPT_TRIVIA_KIND {
    YSCRIPT_TRIVIA_COMMENT = 0,
    YSCRIPT_TRIVIA_BLANK,
} E_YSCRIPT_TRIVIA_KIND;

typedef struct YSCRIPT_TRIVIA {
    E_YSCRIPT_TRIVIA_KIND kind;
    YSCRIPT_SPAN span;
} YSCRIPT_TRIVIA;

typedef struct YSCRIPT_DIAG {
    YSCRIPT_SPAN span;
    char message[160];
} YSCRIPT_DIAG;

typedef struct YSCRIPT_ATTR {
    YSCRIPT_SPAN name;
    u32 arg_start;
    u32 arg_count;
} YSCRIPT_ATTR;

typedef enum E_YSCRIPT_NODE_KIND {
    YNODE_PROGRAM = 0,
    // Declarations & statements
    YNODE_VAR_DECL,
    YNODE_CONST_DECL,
    YNODE_FUNC_DECL,
    YNODE_PARAM,
    YNODE_BLOCK,
    YNODE_IF,
    YNODE_WHILE,
    YNODE_FOR,
    YNODE_RETURN,
    YNODE_BREAK,
    YNODE_CONTINUE,
    YNODE_EXPR_STMT,
    YNODE_ASSIGN,
    YNODE_STMT_ERROR,
    // Expressions
    YNODE_LIT_INT,
    YNODE_LIT_FLOAT,
    YNODE_LIT_BOOL,
    YNODE_LIT_STRING,
    YNODE_ARRAY_LIT,
    YNODE_IDENT,
    YNODE_UNARY,
    YNODE_BINARY,
    YNODE_CALL,
    YNODE_FIELD,
    YNODE_INDEX,
    YNODE_GROUP,
    YNODE_EXPR_ERROR,
} E_YSCRIPT_NODE_KIND;

typedef enum E_YSCRIPT_AST_OP {
    YOP_NONE = 0,
    // Unary
    YOP_NEG,
    YOP_NOT,
    // Binary
    YOP_ADD,
    YOP_SUB,
    YOP_MUL,
    YOP_DIV,
    YOP_MOD,
    YOP_EQ,
    YOP_NE,
    YOP_LT,
    YOP_LE,
    YOP_GT,
    YOP_GE,
    YOP_AND,
    YOP_OR,
    // Assignment
    YOP_ASSIGN,
    YOP_ADD_ASSIGN,
    YOP_SUB_ASSIGN,
    YOP_MUL_ASSIGN,
    YOP_DIV_ASSIGN,
} E_YSCRIPT_AST_OP;

typedef struct YSCRIPT_NODE {
    E_YSCRIPT_NODE_KIND kind;
    YSCRIPT_SPAN span;
    YSCRIPT_SPAN name;
    YSCRIPT_SPAN type_name;
    YSCRIPT_SPAN raw;
    u32 op;
    u32 child_start;
    u32 child_count;
    u32 attr_start;
    u32 attr_count;
    u32 leading_trivia_start;
    u32 leading_trivia_count;
    u32 trailing_comment;
    u32 end_trivia_start;
    u32 end_trivia_count;
    b8 bool_val;
    b8 has_semicolon;
    i64 int_val;
    f64 float_val;
} YSCRIPT_NODE;

typedef struct YSCRIPT_AST {
    ALLOCATOR allocator;
    LINEAR_ALLOCATOR arena;
    char* source;
    u64 source_len;

    u32 root;

    YSCRIPT_NODE* nodes;
    u32 node_count;
    u32 node_cap;

    u32* children;
    u32 child_count;
    u32 child_cap;

    YSCRIPT_TRIVIA* trivia;
    u32 trivia_count;
    u32 trivia_cap;

    YSCRIPT_ATTR* attrs;
    u32 attr_count;
    u32 attr_cap;

    YSCRIPT_DIAG* diagnostics;
    u32 diagnostic_count;
    u32 diagnostic_cap;
} YSCRIPT_AST;

struct YSCRIPT_IR;

YAPI YSCRIPT_AST* yscript_parse(const char* source, u64 length, const ALLOCATOR* alloc);
YAPI void yscript_ast_destroy(YSCRIPT_AST* ast);

YAPI char* yscript_ast_format(const YSCRIPT_AST* ast, const ALLOCATOR* alloc, u64* out_length);

YAPI b8 yscript_ir_lower_ast(const YSCRIPT_AST* ast, const ALLOCATOR* alloc, struct YSCRIPT_IR** out_ir, char* err_buf, u32 err_cap);
