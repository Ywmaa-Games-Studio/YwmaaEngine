#include "yscript_ast.h"

#include <stdio.h>
#include <string.h>

typedef struct FMT_BUF {
    ALLOCATOR alloc;
    char* data;
    u32 len;
    u32 cap;
} FMT_BUF;

static void fmt_grow(FMT_BUF* fb, u32 extra) {
    u32 needed = fb->len + extra + 1U;
    if (needed <= fb->cap) return;
    u32 new_cap = fb->cap ? (fb->cap * 2U) : 256U;
    while (new_cap < needed) new_cap *= 2U;
    char* next = allocator_reallocate(&fb->alloc, fb->data, fb->cap, new_cap, 1, MEMORY_TAG_GAME);
    if (!next) return;
    fb->data = next;
    fb->cap = new_cap;
}

static void fmt_bytes(FMT_BUF* fb, const char* text, u32 len) {
    if (!text || len == 0) return;
    fmt_grow(fb, len);
    if (!fb->data) return;
    memcpy(fb->data + fb->len, text, len);
    fb->len += len;
    fb->data[fb->len] = '\0';
}

static void fmt_str(FMT_BUF* fb, const char* text) {
    if (!text) return;
    fmt_bytes(fb, text, (u32)strlen(text));
}

static void fmt_span(FMT_BUF* fb, const YSCRIPT_AST* ast, YSCRIPT_SPAN sp) {
    if (sp.length == 0) return;
    fmt_bytes(fb, ast->source + sp.offset, sp.length);
}

static void fmt_indent(FMT_BUF* fb, u32 depth) {
    for (u32 i = 0; i < depth; ++i) fmt_bytes(fb, "    ", 4);
}

static const char* op_str(u32 op) {
    switch ((E_YSCRIPT_AST_OP)op) {
        case YOP_NEG: return "-";
        case YOP_NOT: return "!";
        case YOP_ADD: return "+";
        case YOP_SUB: return "-";
        case YOP_MUL: return "*";
        case YOP_DIV: return "/";
        case YOP_MOD: return "%";
        case YOP_EQ: return "==";
        case YOP_NE: return "!=";
        case YOP_LT: return "<";
        case YOP_LE: return "<=";
        case YOP_GT: return ">";
        case YOP_GE: return ">=";
        case YOP_AND: return "&&";
        case YOP_OR: return "||";
        case YOP_ASSIGN: return "=";
        case YOP_ADD_ASSIGN: return "+=";
        case YOP_SUB_ASSIGN: return "-=";
        case YOP_MUL_ASSIGN: return "*=";
        case YOP_DIV_ASSIGN: return "/=";
        default: return "";
    }
}

static void fmt_expr(FMT_BUF* fb, const YSCRIPT_AST* ast, u32 node_idx) {
    if (node_idx == YSCRIPT_AST_NONE || node_idx >= ast->node_count) return;
    const YSCRIPT_NODE* n = &ast->nodes[node_idx];
    switch (n->kind) {
        case YNODE_LIT_INT:
        case YNODE_LIT_FLOAT:
        case YNODE_LIT_STRING:
        case YNODE_EXPR_ERROR:
            fmt_span(fb, ast, n->raw);
            break;
        case YNODE_LIT_BOOL:
            fmt_str(fb, n->bool_val ? "true" : "false");
            break;
        case YNODE_IDENT:
            fmt_span(fb, ast, n->name);
            break;
        case YNODE_UNARY:
            fmt_str(fb, op_str(n->op));
            if (n->child_count >= 1U) fmt_expr(fb, ast, ast->children[n->child_start]);
            break;
        case YNODE_BINARY:
            if (n->child_count >= 2U) {
                fmt_expr(fb, ast, ast->children[n->child_start]);
                fmt_bytes(fb, " ", 1);
                fmt_str(fb, op_str(n->op));
                fmt_bytes(fb, " ", 1);
                fmt_expr(fb, ast, ast->children[n->child_start + 1U]);
            }
            break;
        case YNODE_GROUP:
            fmt_bytes(fb, "(", 1);
            if (n->child_count >= 1U) fmt_expr(fb, ast, ast->children[n->child_start]);
            fmt_bytes(fb, ")", 1);
            break;
        case YNODE_ARRAY_LIT:
            fmt_bytes(fb, "[", 1);
            for (u32 i = 0; i < n->child_count; ++i) {
                if (i > 0) fmt_bytes(fb, ", ", 2);
                fmt_expr(fb, ast, ast->children[n->child_start + i]);
            }
            fmt_bytes(fb, "]", 1);
            break;
        case YNODE_CALL:
            if (n->child_count >= 1U) {
                fmt_expr(fb, ast, ast->children[n->child_start]);
                fmt_bytes(fb, "(", 1);
                for (u32 i = 1U; i < n->child_count; ++i) {
                    if (i > 1U) fmt_bytes(fb, ", ", 2);
                    fmt_expr(fb, ast, ast->children[n->child_start + i]);
                }
                fmt_bytes(fb, ")", 1);
            }
            break;
        case YNODE_FIELD:
            if (n->child_count >= 1U) {
                fmt_expr(fb, ast, ast->children[n->child_start]);
                fmt_bytes(fb, ".", 1);
                fmt_span(fb, ast, n->name);
            }
            break;
        case YNODE_INDEX:
            if (n->child_count >= 2U) {
                fmt_expr(fb, ast, ast->children[n->child_start]);
                fmt_bytes(fb, "[", 1);
                fmt_expr(fb, ast, ast->children[n->child_start + 1U]);
                fmt_bytes(fb, "]", 1);
            }
            break;
        default:
            break;
    }
}

static void fmt_trivia_list(FMT_BUF* fb, const YSCRIPT_AST* ast, u32 start, u32 count, u32 depth, b8 skip_leading_blank) {
    if (start == YSCRIPT_AST_NONE || count == 0) return;
    b8 prev_blank = skip_leading_blank;
    for (u32 i = 0; i < count; ++i) {
        const YSCRIPT_TRIVIA* tr = &ast->trivia[start + i];
        if (tr->kind == YSCRIPT_TRIVIA_BLANK) {
            if (!prev_blank && fb->len > 0) {
                fmt_bytes(fb, "\n", 1);
                prev_blank = true;
            }
        } else {
            fmt_indent(fb, depth);
            fmt_span(fb, ast, tr->span);
            fmt_bytes(fb, "\n", 1);
            prev_blank = false;
        }
    }
}

static void fmt_trailing(FMT_BUF* fb, const YSCRIPT_AST* ast, const YSCRIPT_NODE* n) {
    if (n->trailing_comment != YSCRIPT_AST_NONE && n->trailing_comment < ast->trivia_count) {
        fmt_bytes(fb, "  ", 2);
        fmt_span(fb, ast, ast->trivia[n->trailing_comment].span);
    }
}

static void fmt_inline_stmt(FMT_BUF* fb, const YSCRIPT_AST* ast, u32 node_idx) {
    if (node_idx == YSCRIPT_AST_NONE || node_idx >= ast->node_count) return;
    const YSCRIPT_NODE* n = &ast->nodes[node_idx];
    switch (n->kind) {
        case YNODE_VAR_DECL:
            fmt_str(fb, "var ");
            fmt_span(fb, ast, n->name);
            if (n->type_name.length > 0) {
                fmt_str(fb, ": ");
                fmt_span(fb, ast, n->type_name);
            }
            if (n->child_count >= 1U) {
                fmt_str(fb, " = ");
                fmt_expr(fb, ast, ast->children[n->child_start]);
            }
            break;
        case YNODE_ASSIGN:
            if (n->child_count >= 2U) {
                fmt_expr(fb, ast, ast->children[n->child_start]);
                fmt_bytes(fb, " ", 1);
                fmt_str(fb, op_str(n->op));
                fmt_bytes(fb, " ", 1);
                fmt_expr(fb, ast, ast->children[n->child_start + 1U]);
            }
            break;
        case YNODE_EXPR_STMT:
            if (n->child_count >= 1U) fmt_expr(fb, ast, ast->children[n->child_start]);
            break;
        default:
            break;
    }
}

static void fmt_stmt(FMT_BUF* fb, const YSCRIPT_AST* ast, u32 node_idx, u32 depth, b8 is_first);

static void fmt_block(FMT_BUF* fb, const YSCRIPT_AST* ast, u32 blk_idx, u32 depth) {
    if (blk_idx == YSCRIPT_AST_NONE || blk_idx >= ast->node_count) {
        fmt_str(fb, "{}");
        return;
    }
    const YSCRIPT_NODE* blk = &ast->nodes[blk_idx];
    fmt_str(fb, "{\n");
    for (u32 i = 0; i < blk->child_count; ++i) {
        fmt_stmt(fb, ast, ast->children[blk->child_start + i], depth + 1U, i == 0);
    }
    fmt_trivia_list(fb, ast, blk->end_trivia_start, blk->end_trivia_count, depth + 1U, blk->child_count == 0);
    fmt_indent(fb, depth);
    fmt_bytes(fb, "}", 1);
}

static void fmt_if(FMT_BUF* fb, const YSCRIPT_AST* ast, const YSCRIPT_NODE* n, u32 depth) {
    fmt_str(fb, "if (");
    if (n->child_count >= 1U) fmt_expr(fb, ast, ast->children[n->child_start]);
    fmt_str(fb, ") ");
    if (n->child_count >= 2U) fmt_block(fb, ast, ast->children[n->child_start + 1U], depth);
    if (n->child_count >= 3U) {
        u32 el = ast->children[n->child_start + 2U];
        fmt_str(fb, " else ");
        if (el != YSCRIPT_AST_NONE && ast->nodes[el].kind == YNODE_IF) {
            fmt_if(fb, ast, &ast->nodes[el], depth);
        } else {
            fmt_block(fb, ast, el, depth);
        }
    }
}

static void fmt_stmt(FMT_BUF* fb, const YSCRIPT_AST* ast, u32 node_idx, u32 depth, b8 is_first) {
    if (node_idx == YSCRIPT_AST_NONE || node_idx >= ast->node_count) return;
    const YSCRIPT_NODE* n = &ast->nodes[node_idx];

    fmt_trivia_list(fb, ast, n->leading_trivia_start, n->leading_trivia_count, depth, is_first);

    for (u32 a = 0; a < n->attr_count; ++a) {
        const YSCRIPT_ATTR* attr = &ast->attrs[n->attr_start + a];
        fmt_indent(fb, depth);
        fmt_bytes(fb, "@", 1);
        fmt_span(fb, ast, attr->name);
        if (attr->arg_count > 0) {
            fmt_bytes(fb, "(", 1);
            for (u32 k = 0; k < attr->arg_count; ++k) {
                if (k > 0) fmt_bytes(fb, ", ", 2);
                fmt_expr(fb, ast, ast->children[attr->arg_start + k]);
            }
            fmt_bytes(fb, ")", 1);
        }
        fmt_bytes(fb, "\n", 1);
    }

    fmt_indent(fb, depth);
    switch (n->kind) {
        case YNODE_VAR_DECL:
        case YNODE_CONST_DECL:
            fmt_str(fb, (n->kind == YNODE_CONST_DECL) ? "const " : "var ");
            fmt_span(fb, ast, n->name);
            if (n->type_name.length > 0) {
                fmt_str(fb, ": ");
                fmt_span(fb, ast, n->type_name);
            }
            if (n->child_count >= 1U) {
                fmt_str(fb, " = ");
                fmt_expr(fb, ast, ast->children[n->child_start]);
            }
            fmt_bytes(fb, ";", 1);
            fmt_trailing(fb, ast, n);
            fmt_bytes(fb, "\n", 1);
            break;
        case YNODE_FUNC_DECL:
            fmt_str(fb, "func ");
            fmt_span(fb, ast, n->name);
            fmt_bytes(fb, "(", 1);
            for (u32 i = 0; i + 1U < n->child_count; ++i) {
                const YSCRIPT_NODE* pr = &ast->nodes[ast->children[n->child_start + i]];
                if (i > 0) fmt_bytes(fb, ", ", 2);
                fmt_span(fb, ast, pr->name);
                if (pr->type_name.length > 0) {
                    fmt_str(fb, ": ");
                    fmt_span(fb, ast, pr->type_name);
                }
            }
            fmt_bytes(fb, ")", 1);
            if (n->type_name.length > 0) {
                fmt_str(fb, " -> ");
                fmt_span(fb, ast, n->type_name);
            }
            fmt_bytes(fb, " ", 1);
            if (n->child_count >= 1U) fmt_block(fb, ast, ast->children[n->child_start + n->child_count - 1U], depth);
            fmt_trailing(fb, ast, n);
            fmt_bytes(fb, "\n", 1);
            break;
        case YNODE_IF:
            fmt_if(fb, ast, n, depth);
            fmt_trailing(fb, ast, n);
            fmt_bytes(fb, "\n", 1);
            break;
        case YNODE_WHILE:
            fmt_str(fb, "while (");
            if (n->child_count >= 1U) fmt_expr(fb, ast, ast->children[n->child_start]);
            fmt_str(fb, ") ");
            if (n->child_count >= 2U) fmt_block(fb, ast, ast->children[n->child_start + 1U], depth);
            fmt_trailing(fb, ast, n);
            fmt_bytes(fb, "\n", 1);
            break;
        case YNODE_FOR:
            fmt_str(fb, "for (");
            if (n->child_count >= 4U) {
                fmt_inline_stmt(fb, ast, ast->children[n->child_start]);
                fmt_str(fb, "; ");
                if (ast->children[n->child_start + 1U] != YSCRIPT_AST_NONE) fmt_expr(fb, ast, ast->children[n->child_start + 1U]);
                fmt_str(fb, "; ");
                fmt_inline_stmt(fb, ast, ast->children[n->child_start + 2U]);
                fmt_str(fb, ") ");
                fmt_block(fb, ast, ast->children[n->child_start + 3U], depth);
            }
            fmt_trailing(fb, ast, n);
            fmt_bytes(fb, "\n", 1);
            break;
        case YNODE_BLOCK:
            fmt_block(fb, ast, node_idx, depth);
            fmt_trailing(fb, ast, n);
            fmt_bytes(fb, "\n", 1);
            break;
        case YNODE_RETURN:
            fmt_str(fb, "return");
            if (n->child_count >= 1U) {
                fmt_bytes(fb, " ", 1);
                fmt_expr(fb, ast, ast->children[n->child_start]);
            }
            fmt_bytes(fb, ";", 1);
            fmt_trailing(fb, ast, n);
            fmt_bytes(fb, "\n", 1);
            break;
        case YNODE_BREAK:
            fmt_str(fb, "break;");
            fmt_trailing(fb, ast, n);
            fmt_bytes(fb, "\n", 1);
            break;
        case YNODE_CONTINUE:
            fmt_str(fb, "continue;");
            fmt_trailing(fb, ast, n);
            fmt_bytes(fb, "\n", 1);
            break;
        case YNODE_ASSIGN:
            if (n->child_count >= 2U) {
                fmt_expr(fb, ast, ast->children[n->child_start]);
                fmt_bytes(fb, " ", 1);
                fmt_str(fb, op_str(n->op));
                fmt_bytes(fb, " ", 1);
                fmt_expr(fb, ast, ast->children[n->child_start + 1U]);
            }
            fmt_bytes(fb, ";", 1);
            fmt_trailing(fb, ast, n);
            fmt_bytes(fb, "\n", 1);
            break;
        case YNODE_EXPR_STMT:
            if (n->child_count >= 1U) fmt_expr(fb, ast, ast->children[n->child_start]);
            fmt_bytes(fb, ";", 1);
            fmt_trailing(fb, ast, n);
            fmt_bytes(fb, "\n", 1);
            break;
        case YNODE_STMT_ERROR:
            fmt_span(fb, ast, n->raw);
            fmt_trailing(fb, ast, n);
            fmt_bytes(fb, "\n", 1);
            break;
        default:
            fmt_bytes(fb, "\n", 1);
            break;
    }
}

char* yscript_ast_format(const YSCRIPT_AST* ast, const ALLOCATOR* alloc_opt, u64* out_length) {
    if (!ast || ast->root == YSCRIPT_AST_NONE) {
        if (out_length) *out_length = 0;
        return 0;
    }
    FMT_BUF fb = {.alloc = alloc_opt ? *alloc_opt : ast->allocator};
    const YSCRIPT_NODE* root = &ast->nodes[ast->root];
    for (u32 i = 0; i < root->child_count; ++i) {
        fmt_stmt(&fb, ast, ast->children[root->child_start + i], 0, i == 0);
    }
    fmt_trivia_list(&fb, ast, root->end_trivia_start, root->end_trivia_count, 0, root->child_count == 0);
    if (!fb.data) {
        fb.data = allocator_allocate(&fb.alloc, 1, 1, MEMORY_TAG_GAME);
        if (fb.data) fb.data[0] = '\0';
        fb.len = 0;
    }
    if (out_length) *out_length = fb.len;
    return fb.data;
}
