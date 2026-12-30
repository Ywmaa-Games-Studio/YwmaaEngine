#include "yscript_ast.h"
#include "yscript_lexer.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static b8 ast_grow(const ALLOCATOR* alloc, void** ptr, u32* cap, u64 elem_size, u64 elem_align, u32 needed) {
    if (needed <= *cap) return true;
    u32 new_cap = *cap ? (*cap * 2U) : 16U;
    while (new_cap < needed) {
        if (new_cap > 0x7FFFFFFFU) return false;
        new_cap *= 2U;
    }
    void* next = allocator_reallocate(alloc, *ptr, (u64)(*cap) * elem_size, (u64)new_cap * elem_size, elem_align, MEMORY_TAG_GAME);
    if (!next) return false;
    *ptr = next;
    *cap = new_cap;
    return true;
}

typedef struct PARSER {
    YSCRIPT_AST* ast;
    YSCRIPT_LEXER lex;
    YSCRIPT_TOKEN cur;
    YSCRIPT_TOKEN prev;
    YSCRIPT_TOKEN* tokens;
    u32 token_count;
    u32 token_pos;
    // Temp stack for building child lists without recursive aliasing issues.
    u32* temp_children;
    u32 temp_count;
    u32 temp_cap;
    u32 pending_trivia_start;
    u32 pending_trivia_count;
    b8 had_blank_since_stmt;
} PARSER;

static void ast_diag(PARSER* p, YSCRIPT_SPAN sp, const char* fmt, ...) {
    YSCRIPT_AST* ast = p->ast;
    if (!ast_grow(&ast->allocator, (void**)&ast->diagnostics, &ast->diagnostic_cap, sizeof(YSCRIPT_DIAG), _Alignof(YSCRIPT_DIAG), ast->diagnostic_count + 1U)) {
        return;
    }
    YSCRIPT_DIAG d = {.span = sp};
    va_list args;
    va_start(args, fmt);
    vsnprintf(d.message, sizeof(d.message), fmt, args);
    va_end(args);
    ast->diagnostics[ast->diagnostic_count++] = d;
}

static u32 add_node(PARSER* p, E_YSCRIPT_NODE_KIND kind, YSCRIPT_SPAN sp) {
    YSCRIPT_AST* ast = p->ast;
    if (!ast_grow(&ast->allocator, (void**)&ast->nodes, &ast->node_cap, sizeof(YSCRIPT_NODE), _Alignof(YSCRIPT_NODE), ast->node_count + 1U)) {
        return YSCRIPT_AST_NONE;
    }
    u32 idx = ast->node_count++;
    ast->nodes[idx] = (YSCRIPT_NODE){
        .kind = kind,
        .span = sp,
        .leading_trivia_start = YSCRIPT_AST_NONE,
        .trailing_comment = YSCRIPT_AST_NONE,
        .end_trivia_start = YSCRIPT_AST_NONE,
    };
    return idx;
}

static u32 add_trivia(PARSER* p, E_YSCRIPT_TRIVIA_KIND kind, YSCRIPT_SPAN sp) {
    YSCRIPT_AST* ast = p->ast;
    if (!ast_grow(&ast->allocator, (void**)&ast->trivia, &ast->trivia_cap, sizeof(YSCRIPT_TRIVIA), _Alignof(YSCRIPT_TRIVIA), ast->trivia_count + 1U)) {
        return YSCRIPT_AST_NONE;
    }
    u32 idx = ast->trivia_count++;
    ast->trivia[idx] = (YSCRIPT_TRIVIA){.kind = kind, .span = sp};
    return idx;
}

static u32 push_children_slice(PARSER* p, const u32* items, u32 count) {
    if (count == 0) return 0;
    YSCRIPT_AST* ast = p->ast;
    if (!ast_grow(&ast->allocator, (void**)&ast->children, &ast->child_cap, sizeof(u32), _Alignof(u32), ast->child_count + count)) {
        return 0;
    }
    u32 start = ast->child_count;
    memcpy(ast->children + start, items, (size_t)count * sizeof(u32));
    ast->child_count += count;
    return start;
}

static u32 temp_mark(const PARSER* p) { return p->temp_count; }

static void temp_push(PARSER* p, u32 node_idx) {
    if (!ast_grow(&p->ast->allocator, (void**)&p->temp_children, &p->temp_cap, sizeof(u32), _Alignof(u32), p->temp_count + 1U)) {
        return;
    }
    p->temp_children[p->temp_count++] = node_idx;
}

static void temp_commit_children(PARSER* p, u32 node_idx, u32 mark) {
    if (node_idx == YSCRIPT_AST_NONE || mark > p->temp_count) return;
    u32 count = p->temp_count - mark;
    u32 start = push_children_slice(p, p->temp_children + mark, count);
    p->ast->nodes[node_idx].child_start = start;
    p->ast->nodes[node_idx].child_count = count;
    p->temp_count = mark;
}

static YSCRIPT_TOKEN tok_peek_raw(const PARSER* p, u32 offset) {
    u32 idx = p->token_pos + offset;
    if (idx < p->token_count) return p->tokens[idx];
    return p->tokens[p->token_count - 1U];
}

static YSCRIPT_TOKEN tok_next_raw(PARSER* p) {
    YSCRIPT_TOKEN t = tok_peek_raw(p, 0);
    if (p->token_pos + 1U < p->token_count) ++p->token_pos;
    return t;
}

// Skips newlines/comments while recording them into trivia if desired.
static void skip_trivia(PARSER* p, b8 capture_to_pending) {
    if (capture_to_pending) {
        p->pending_trivia_start = p->ast->trivia_count;
        p->pending_trivia_count = 0;
        p->had_blank_since_stmt = false;
    }
    u32 consecutive_newlines = 0;
    for (;;) {
        YSCRIPT_TOKEN t = tok_peek_raw(p, 0);
        if (t.kind == YTOK_NEWLINE) {
            (void)tok_next_raw(p);
            ++consecutive_newlines;
            if (consecutive_newlines == 2U && capture_to_pending) {
                if (add_trivia(p, YSCRIPT_TRIVIA_BLANK, t.span) != YSCRIPT_AST_NONE) {
                    ++p->pending_trivia_count;
                }
                p->had_blank_since_stmt = true;
            }
        } else if (t.kind == YTOK_COMMENT) {
            (void)tok_next_raw(p);
            if (capture_to_pending) {
                if (add_trivia(p, YSCRIPT_TRIVIA_COMMENT, t.span) != YSCRIPT_AST_NONE) {
                    ++p->pending_trivia_count;
                }
            }
            consecutive_newlines = 0;
        } else {
            break;
        }
    }
}

static YSCRIPT_TOKEN cur_tok(const PARSER* p) {
    return tok_peek_raw(p, 0);
}

static void skip_ws_only(PARSER* p) {
    while (tok_peek_raw(p, 0).kind == YTOK_NEWLINE || tok_peek_raw(p, 0).kind == YTOK_COMMENT) {
        (void)tok_next_raw(p);
    }
}

// Inside expressions, skip newlines & comments silently so multiline arrays/calls parse naturally.
static YSCRIPT_TOKEN expr_peek(PARSER* p) {
    u32 off = 0;
    for (;;) {
        YSCRIPT_TOKEN t = tok_peek_raw(p, off);
        if (t.kind == YTOK_NEWLINE || t.kind == YTOK_COMMENT) {
            ++off;
            continue;
        }
        return t;
    }
}

static YSCRIPT_TOKEN expr_advance(PARSER* p) {
    skip_ws_only(p);
    p->prev = tok_next_raw(p);
    return p->prev;
}

static b8 expr_match(PARSER* p, E_YSCRIPT_TOK kind) {
    if (expr_peek(p).kind == kind) {
        (void)expr_advance(p);
        return true;
    }
    return false;
}

static b8 match_trailing_comment(PARSER* p, u32 node_idx) {
    if (node_idx == YSCRIPT_AST_NONE) return false;
    YSCRIPT_TOKEN t = tok_peek_raw(p, 0);
    if (t.kind == YTOK_COMMENT && t.span.line == p->prev.span.line) {
        (void)tok_next_raw(p);
        u32 tid = add_trivia(p, YSCRIPT_TRIVIA_COMMENT, t.span);
        p->ast->nodes[node_idx].trailing_comment = tid;
        return true;
    }
    return false;
}

static void attach_leading_trivia(PARSER* p, u32 node_idx, u32 start, u32 count) {
    if (node_idx == YSCRIPT_AST_NONE || count == 0) return;
    p->ast->nodes[node_idx].leading_trivia_start = start;
    p->ast->nodes[node_idx].leading_trivia_count = count;
}

static void consume_opt_semicolon(PARSER* p, u32 node_idx) {
    YSCRIPT_TOKEN t = tok_peek_raw(p, 0);
    if (t.kind == YTOK_SEMI) {
        p->prev = tok_next_raw(p);
        if (node_idx != YSCRIPT_AST_NONE) p->ast->nodes[node_idx].has_semicolon = true;
    }
    match_trailing_comment(p, node_idx);
}

static void span_copy_z(const YSCRIPT_AST* ast, YSCRIPT_SPAN sp, char* out, u32 cap) {
    if (!out || cap == 0) return;
    u32 n = sp.length;
    if (n >= cap) n = cap - 1U;
    if (n > 0) memcpy(out, ast->source + sp.offset, n);
    out[n] = '\0';
}

static int bin_prec(E_YSCRIPT_TOK kind) {
    switch (kind) {
        case YTOK_OR: return 10;
        case YTOK_AND: return 20;
        case YTOK_EQ:
        case YTOK_NE: return 30;
        case YTOK_LT:
        case YTOK_LE:
        case YTOK_GT:
        case YTOK_GE: return 40;
        case YTOK_PLUS:
        case YTOK_MINUS: return 50;
        case YTOK_STAR:
        case YTOK_SLASH:
        case YTOK_PERCENT: return 60;
        default: return 0;
    }
}

static E_YSCRIPT_AST_OP bin_op(E_YSCRIPT_TOK kind) {
    switch (kind) {
        case YTOK_PLUS: return YOP_ADD;
        case YTOK_MINUS: return YOP_SUB;
        case YTOK_STAR: return YOP_MUL;
        case YTOK_SLASH: return YOP_DIV;
        case YTOK_PERCENT: return YOP_MOD;
        case YTOK_EQ: return YOP_EQ;
        case YTOK_NE: return YOP_NE;
        case YTOK_LT: return YOP_LT;
        case YTOK_LE: return YOP_LE;
        case YTOK_GT: return YOP_GT;
        case YTOK_GE: return YOP_GE;
        case YTOK_AND: return YOP_AND;
        case YTOK_OR: return YOP_OR;
        default: return YOP_NONE;
    }
}

static E_YSCRIPT_AST_OP assign_op(E_YSCRIPT_TOK kind) {
    switch (kind) {
        case YTOK_ASSIGN: return YOP_ASSIGN;
        case YTOK_PLUS_ASSIGN: return YOP_ADD_ASSIGN;
        case YTOK_MINUS_ASSIGN: return YOP_SUB_ASSIGN;
        case YTOK_STAR_ASSIGN: return YOP_MUL_ASSIGN;
        case YTOK_SLASH_ASSIGN: return YOP_DIV_ASSIGN;
        default: return YOP_NONE;
    }
}

static u32 parse_expr(PARSER* p, int min_prec);
static u32 parse_stmt(PARSER* p);
static u32 parse_block(PARSER* p);

static b8 is_stmt_start_token(E_YSCRIPT_TOK k) {
    return k == YTOK_FUNC || k == YTOK_VAR || k == YTOK_CONST ||
           k == YTOK_IF || k == YTOK_WHILE || k == YTOK_FOR ||
           k == YTOK_RETURN || k == YTOK_BREAK || k == YTOK_CONTINUE ||
           k == YTOK_AT || k == YTOK_LBRACE || k == YTOK_RBRACE || k == YTOK_ELSE;
}

static u32 parse_primary(PARSER* p) {
    YSCRIPT_TOKEN t = expr_peek(p);
    switch (t.kind) {
        case YTOK_INT: {
            t = expr_advance(p);
            u32 n = add_node(p, YNODE_LIT_INT, t.span);
            char tmp[64];
            span_copy_z(p->ast, t.span, tmp, sizeof(tmp));
            p->ast->nodes[n].int_val = strtoll(tmp, 0, 10);
            p->ast->nodes[n].raw = t.span;
            return n;
        }
        case YTOK_FLOAT: {
            t = expr_advance(p);
            u32 n = add_node(p, YNODE_LIT_FLOAT, t.span);
            char tmp[64];
            span_copy_z(p->ast, t.span, tmp, sizeof(tmp));
            p->ast->nodes[n].float_val = strtod(tmp, 0);
            p->ast->nodes[n].raw = t.span;
            return n;
        }
        case YTOK_TRUE:
        case YTOK_FALSE: {
            t = expr_advance(p);
            u32 n = add_node(p, YNODE_LIT_BOOL, t.span);
            p->ast->nodes[n].bool_val = (t.kind == YTOK_TRUE);
            return n;
        }
        case YTOK_STRING: {
            t = expr_advance(p);
            u32 n = add_node(p, YNODE_LIT_STRING, t.span);
            p->ast->nodes[n].raw = t.span;
            return n;
        }
        case YTOK_IDENT: {
            t = expr_advance(p);
            u32 n = add_node(p, YNODE_IDENT, t.span);
            p->ast->nodes[n].name = t.span;
            return n;
        }
        case YTOK_MINUS:
        case YTOK_BANG: {
            t = expr_advance(p);
            u32 operand = parse_expr(p, 70);
            u32 n = add_node(p, YNODE_UNARY, t.span);
            p->ast->nodes[n].op = (t.kind == YTOK_MINUS) ? YOP_NEG : YOP_NOT;
            u32 mark = temp_mark(p);
            temp_push(p, operand);
            temp_commit_children(p, n, mark);
            return n;
        }
        case YTOK_LPAREN: {
            t = expr_advance(p);
            u32 inner = parse_expr(p, 0);
            if (!expr_match(p, YTOK_RPAREN)) {
                ast_diag(p, expr_peek(p).span, "Expected ')' after expression.");
            }
            u32 n = add_node(p, YNODE_GROUP, t.span);
            u32 mark = temp_mark(p);
            temp_push(p, inner);
            temp_commit_children(p, n, mark);
            return n;
        }
        case YTOK_LBRACKET: {
            t = expr_advance(p);
            u32 mark = temp_mark(p);
            if (expr_peek(p).kind != YTOK_RBRACKET && expr_peek(p).kind != YTOK_EOF) {
                for (;;) {
                    u32 elem = parse_expr(p, 0);
                    temp_push(p, elem);
                    if (!expr_match(p, YTOK_COMMA)) break;
                    if (expr_peek(p).kind == YTOK_RBRACKET) break;
                }
            }
            if (!expr_match(p, YTOK_RBRACKET)) {
                ast_diag(p, expr_peek(p).span, "Expected ']' after array literal.");
            }
            u32 n = add_node(p, YNODE_ARRAY_LIT, t.span);
            temp_commit_children(p, n, mark);
            return n;
        }
        default: {
            ast_diag(p, t.span, "Expected expression.");
            u32 n = add_node(p, YNODE_EXPR_ERROR, t.span);
            p->ast->nodes[n].raw = t.span;
            if (t.kind != YTOK_EOF && t.kind != YTOK_SEMI && t.kind != YTOK_RBRACE &&
                t.kind != YTOK_RPAREN && t.kind != YTOK_RBRACKET && t.kind != YTOK_COMMA &&
                !is_stmt_start_token(t.kind)) {
                (void)expr_advance(p);
            }
            return n;
        }
    }
}

static u32 parse_postfix(PARSER* p, u32 lhs) {
    for (;;) {
        YSCRIPT_TOKEN t = tok_peek_raw(p, 0);
        // Keep call/index/field on the same line or directly attached; avoid consuming next-line `(` as call on previous stmt.
        if (t.kind == YTOK_LPAREN && t.span.line == p->prev.span.line) {
            p->prev = tok_next_raw(p);
            u32 mark = temp_mark(p);
            temp_push(p, lhs);
            if (expr_peek(p).kind != YTOK_RPAREN && expr_peek(p).kind != YTOK_EOF) {
                for (;;) {
                    u32 arg = parse_expr(p, 0);
                    temp_push(p, arg);
                    if (!expr_match(p, YTOK_COMMA)) break;
                    if (expr_peek(p).kind == YTOK_RPAREN) break;
                }
            }
            if (!expr_match(p, YTOK_RPAREN)) {
                ast_diag(p, expr_peek(p).span, "Expected ')' after arguments.");
            }
            u32 call = add_node(p, YNODE_CALL, t.span);
            temp_commit_children(p, call, mark);
            lhs = call;
        } else if (t.kind == YTOK_LBRACKET && t.span.line == p->prev.span.line) {
            p->prev = tok_next_raw(p);
            u32 idx_expr = parse_expr(p, 0);
            if (!expr_match(p, YTOK_RBRACKET)) {
                ast_diag(p, expr_peek(p).span, "Expected ']' after index.");
            }
            u32 idx = add_node(p, YNODE_INDEX, t.span);
            u32 mark = temp_mark(p);
            temp_push(p, lhs);
            temp_push(p, idx_expr);
            temp_commit_children(p, idx, mark);
            lhs = idx;
        } else if (t.kind == YTOK_DOT) {
            p->prev = tok_next_raw(p);
            YSCRIPT_TOKEN fld = expr_peek(p);
            if (fld.kind == YTOK_IDENT) {
                fld = expr_advance(p);
            } else {
                ast_diag(p, fld.span, "Expected field name after '.'.");
                fld.span = (YSCRIPT_SPAN){.offset = t.span.offset, .length = 0, .line = t.span.line, .column = t.span.column};
            }
            u32 field = add_node(p, YNODE_FIELD, fld.span);
            p->ast->nodes[field].name = fld.span;
            u32 mark = temp_mark(p);
            temp_push(p, lhs);
            temp_commit_children(p, field, mark);
            lhs = field;
        } else {
            break;
        }
    }
    return lhs;
}

static u32 parse_expr(PARSER* p, int min_prec) {
    u32 lhs = parse_primary(p);
    lhs = parse_postfix(p, lhs);

    for (;;) {
        // Don't cross a newline into a binary operator unless the operator was on the same line.
        YSCRIPT_TOKEN raw_next = tok_peek_raw(p, 0);
        int prec = bin_prec(raw_next.kind);
        if (prec == 0 || prec <= min_prec) break;
        p->prev = tok_next_raw(p);
        u32 rhs = parse_expr(p, prec);
        u32 bin = add_node(p, YNODE_BINARY, raw_next.span);
        p->ast->nodes[bin].op = (u32)bin_op(raw_next.kind);
        u32 mark = temp_mark(p);
        temp_push(p, lhs);
        temp_push(p, rhs);
        temp_commit_children(p, bin, mark);
        lhs = bin;
    }
    return lhs;
}

static b8 is_sync_keyword(E_YSCRIPT_TOK k) {
    return k == YTOK_VAR || k == YTOK_CONST || k == YTOK_FUNC ||
           k == YTOK_IF || k == YTOK_WHILE || k == YTOK_FOR ||
           k == YTOK_RETURN || k == YTOK_BREAK || k == YTOK_CONTINUE ||
           k == YTOK_AT;
}

static u32 parse_error_stmt(PARSER* p, YSCRIPT_SPAN start_sp, const char* msg) {
    ast_diag(p, start_sp, "%s", msg);
    u32 start_off = start_sp.offset;
    u32 end_off = start_sp.offset + start_sp.length;
    if (p->prev.span.offset + p->prev.span.length > end_off && p->prev.span.line == start_sp.line) {
        end_off = p->prev.span.offset + p->prev.span.length;
    }
    u32 err_line = start_sp.line;

    while (tok_peek_raw(p, 0).kind != YTOK_EOF) {
        YSCRIPT_TOKEN t = tok_peek_raw(p, 0);
        if (t.kind == YTOK_COMMENT || t.kind == YTOK_NEWLINE) break;
        if (t.kind == YTOK_SEMI) {
            p->prev = tok_next_raw(p);
            end_off = t.span.offset + t.span.length;
            break;
        }
        if (t.kind == YTOK_RBRACE || t.kind == YTOK_LBRACE) break;
        if (end_off > start_off && t.kind == YTOK_FUNC) break;
        if (end_off > start_off && t.span.line != err_line && is_sync_keyword(t.kind)) break;
        p->prev = tok_next_raw(p);
        end_off = t.span.offset + t.span.length;
    }

    // Trim trailing horizontal whitespace & trailing semicolon from raw slice.
    while (end_off > start_off) {
        char ch = p->ast->source[end_off - 1U];
        if (ch == ' ' || ch == '\t' || ch == '\r') --end_off;
        else break;
    }

    YSCRIPT_SPAN raw = {
        .offset = start_off,
        .length = (end_off >= start_off) ? (end_off - start_off) : 0,
        .line = start_sp.line,
        .column = start_sp.column,
    };
    u32 n = add_node(p, YNODE_STMT_ERROR, raw);
    p->ast->nodes[n].raw = raw;
    match_trailing_comment(p, n);
    return n;
}

static u32 parse_attrs(PARSER* p, u32* out_start, u32* out_count) {
    YSCRIPT_AST* ast = p->ast;
    u32 start = ast->attr_count;
    u32 count = 0;

    while (cur_tok(p).kind == YTOK_AT) {
        YSCRIPT_TOKEN at_tok = tok_next_raw(p);
        p->prev = at_tok;
        YSCRIPT_TOKEN name = tok_peek_raw(p, 0);
        if (name.kind != YTOK_IDENT) {
            ast_diag(p, name.kind == YTOK_NEWLINE ? at_tok.span : name.span, "Expected attribute name after '@'.");
            break;
        }
        name = tok_next_raw(p);
        p->prev = name;
        u32 mark = temp_mark(p);
        if (expr_match(p, YTOK_LPAREN)) {
            if (expr_peek(p).kind != YTOK_RPAREN && expr_peek(p).kind != YTOK_EOF) {
                for (;;) {
                    u32 arg = parse_expr(p, 0);
                    temp_push(p, arg);
                    if (!expr_match(p, YTOK_COMMA)) break;
                    if (expr_peek(p).kind == YTOK_RPAREN) break;
                }
            }
            if (!expr_match(p, YTOK_RPAREN)) {
                ast_diag(p, expr_peek(p).span, "Expected ')' after attribute arguments.");
            }
        }
        if (ast_grow(&ast->allocator, (void**)&ast->attrs, &ast->attr_cap, sizeof(YSCRIPT_ATTR), _Alignof(YSCRIPT_ATTR), ast->attr_count + 1U)) {
            u32 arg_count = p->temp_count - mark;
            u32 arg_start = push_children_slice(p, p->temp_children + mark, arg_count);
            ast->attrs[ast->attr_count++] = (YSCRIPT_ATTR){
                .name = name.span,
                .arg_start = arg_start,
                .arg_count = arg_count,
            };
            ++count;
        }
        p->temp_count = mark;
        skip_ws_only(p);
    }

    *out_start = start;
    *out_count = count;
    return count;
}

static u32 parse_var_decl(PARSER* p, b8 is_const, b8 expect_semi) {
    YSCRIPT_TOKEN kw = tok_next_raw(p);
    p->prev = kw;
    YSCRIPT_TOKEN name = tok_peek_raw(p, 0);
    if (name.kind != YTOK_IDENT) {
        return parse_error_stmt(p, kw.span, is_const ? "Expected constant name after 'const'." : "Expected variable name after 'var'.");
    }
    name = tok_next_raw(p);
    p->prev = name;

    YSCRIPT_SPAN type_sp = {0};
    if (tok_peek_raw(p, 0).kind == YTOK_COLON) {
        YSCRIPT_TOKEN colon = tok_next_raw(p);
        p->prev = colon;
        YSCRIPT_TOKEN ty = tok_peek_raw(p, 0);
        if (ty.kind == YTOK_IDENT) {
            ty = tok_next_raw(p);
            p->prev = ty;
            type_sp = ty.span;
        } else {
            ast_diag(p, ty.kind == YTOK_NEWLINE ? colon.span : ty.span, "Expected type name after ':'.");
        }
    }

    u32 init = YSCRIPT_AST_NONE;
    if (tok_peek_raw(p, 0).kind == YTOK_ASSIGN) {
        YSCRIPT_TOKEN eq = tok_next_raw(p);
        p->prev = eq;
        YSCRIPT_TOKEN raw = tok_peek_raw(p, 0);
        if (raw.kind == YTOK_NEWLINE || raw.kind == YTOK_COMMENT || raw.kind == YTOK_EOF ||
            raw.kind == YTOK_SEMI || raw.kind == YTOK_RBRACE || is_stmt_start_token(raw.kind)) {
            YSCRIPT_SPAN err_sp = {.offset = eq.span.offset + eq.span.length, .length = 0, .line = eq.span.line, .column = eq.span.column + eq.span.length};
            ast_diag(p, err_sp, "Expected expression.");
            init = add_node(p, YNODE_EXPR_ERROR, err_sp);
            p->ast->nodes[init].raw = err_sp;
        } else {
            init = parse_expr(p, 0);
        }
    } else if (is_const) {
        ast_diag(p, name.span, "Constant declaration requires an initializer.");
    }

    u32 n = add_node(p, is_const ? YNODE_CONST_DECL : YNODE_VAR_DECL, kw.span);
    p->ast->nodes[n].name = name.span;
    p->ast->nodes[n].type_name = type_sp;
    if (init != YSCRIPT_AST_NONE) {
        u32 mark = temp_mark(p);
        temp_push(p, init);
        temp_commit_children(p, n, mark);
    }
    if (expect_semi) consume_opt_semicolon(p, n);
    return n;
}

static u32 parse_block(PARSER* p) {
    YSCRIPT_TOKEN open = expr_peek(p);
    if (open.kind != YTOK_LBRACE) {
        ast_diag(p, open.span, "Expected '{' to start block.");
        return add_node(p, YNODE_BLOCK, open.span);
    }
    open = expr_advance(p);
    p->prev = open;
    u32 blk = add_node(p, YNODE_BLOCK, open.span);
    u32 mark = temp_mark(p);

    for (;;) {
        skip_trivia(p, true);
        u32 pos_before = p->token_pos;
        u32 tstart = p->pending_trivia_start;
        u32 tcount = p->pending_trivia_count;
        YSCRIPT_TOKEN t = cur_tok(p);
        if (t.kind == YTOK_RBRACE || t.kind == YTOK_EOF) {
            if (tcount > 0) {
                p->ast->nodes[blk].end_trivia_start = tstart;
                p->ast->nodes[blk].end_trivia_count = tcount;
            }
            if (t.kind == YTOK_RBRACE) {
                p->prev = tok_next_raw(p);
            } else {
                ast_diag(p, t.span, "Expected '}' to close block.");
            }
            break;
        }
        u32 attr_start = 0, attr_count = 0;
        (void)parse_attrs(p, &attr_start, &attr_count);
        if (attr_count > 0) skip_trivia(p, false);
        else skip_ws_only(p);
        t = cur_tok(p);
        if (t.kind == YTOK_RBRACE || t.kind == YTOK_EOF) {
            if (attr_count > 0) ast_diag(p, t.span, "Expected declaration after attribute.");
            if (tcount > 0) {
                p->ast->nodes[blk].end_trivia_start = tstart;
                p->ast->nodes[blk].end_trivia_count = tcount;
            }
            if (t.kind == YTOK_RBRACE) {
                p->prev = tok_next_raw(p);
            } else {
                ast_diag(p, t.span, "Expected '}' to close block.");
            }
            break;
        }
        u32 st = parse_stmt(p);
        if (st != YSCRIPT_AST_NONE) {
            attach_leading_trivia(p, st, tstart, tcount);
            if (attr_count > 0) {
                p->ast->nodes[st].attr_start = attr_start;
                p->ast->nodes[st].attr_count = attr_count;
            }
            temp_push(p, st);
        }
        if (p->token_pos == pos_before && cur_tok(p).kind != YTOK_EOF && cur_tok(p).kind != YTOK_RBRACE) {
            (void)tok_next_raw(p);
        }
    }

    temp_commit_children(p, blk, mark);
    return blk;
}

static u32 parse_func_decl(PARSER* p) {
    YSCRIPT_TOKEN kw = tok_next_raw(p);
    p->prev = kw;
    YSCRIPT_TOKEN name = expr_peek(p);
    if (name.kind != YTOK_IDENT) {
        return parse_error_stmt(p, kw.span, "Expected function name after 'func'.");
    }
    name = expr_advance(p);

    if (!expr_match(p, YTOK_LPAREN)) {
        return parse_error_stmt(p, kw.span, "Expected '(' after function name.");
    }

    u32 mark = temp_mark(p);
    if (expr_peek(p).kind != YTOK_RPAREN && expr_peek(p).kind != YTOK_EOF) {
        for (;;) {
            YSCRIPT_TOKEN pname = expr_peek(p);
            if (pname.kind != YTOK_IDENT) {
                ast_diag(p, pname.span, "Expected parameter name.");
                break;
            }
            pname = expr_advance(p);
            YSCRIPT_SPAN ptype = {0};
            if (expr_match(p, YTOK_COLON)) {
                YSCRIPT_TOKEN ty = expr_peek(p);
                if (ty.kind == YTOK_IDENT) {
                    ty = expr_advance(p);
                    ptype = ty.span;
                } else {
                    ast_diag(p, ty.span, "Expected parameter type after ':'.");
                }
            }
            u32 pr = add_node(p, YNODE_PARAM, pname.span);
            p->ast->nodes[pr].name = pname.span;
            p->ast->nodes[pr].type_name = ptype;
            temp_push(p, pr);
            if (!expr_match(p, YTOK_COMMA)) break;
            if (expr_peek(p).kind == YTOK_RPAREN) break;
        }
    }
    if (!expr_match(p, YTOK_RPAREN)) {
        ast_diag(p, expr_peek(p).span, "Expected ')' after parameter list.");
    }

    YSCRIPT_SPAN ret_type = {0};
    if (expr_match(p, YTOK_ARROW)) {
        YSCRIPT_TOKEN ty = expr_peek(p);
        if (ty.kind == YTOK_IDENT) {
            ty = expr_advance(p);
            ret_type = ty.span;
        } else {
            ast_diag(p, ty.span, "Expected return type after '->'.");
        }
    }

    u32 body = parse_block(p);
    temp_push(p, body);

    u32 fn = add_node(p, YNODE_FUNC_DECL, kw.span);
    p->ast->nodes[fn].name = name.span;
    p->ast->nodes[fn].type_name = ret_type;
    temp_commit_children(p, fn, mark);
    match_trailing_comment(p, fn);
    return fn;
}

static u32 parse_if_stmt(PARSER* p) {
    YSCRIPT_TOKEN kw = tok_next_raw(p);
    p->prev = kw;
    b8 paren = expr_match(p, YTOK_LPAREN);
    u32 cond = parse_expr(p, 0);
    if (paren && !expr_match(p, YTOK_RPAREN)) {
        ast_diag(p, expr_peek(p).span, "Expected ')' after if condition.");
    }
    u32 then_blk = parse_block(p);
    u32 else_node = YSCRIPT_AST_NONE;
    if (expr_peek(p).kind == YTOK_ELSE) {
        (void)expr_advance(p);
        if (expr_peek(p).kind == YTOK_IF) {
            skip_ws_only(p);
            else_node = parse_if_stmt(p);
        } else {
            else_node = parse_block(p);
        }
    }
    u32 n = add_node(p, YNODE_IF, kw.span);
    u32 mark = temp_mark(p);
    temp_push(p, cond);
    temp_push(p, then_blk);
    if (else_node != YSCRIPT_AST_NONE) temp_push(p, else_node);
    temp_commit_children(p, n, mark);
    match_trailing_comment(p, n);
    return n;
}

static u32 parse_while_stmt(PARSER* p) {
    YSCRIPT_TOKEN kw = tok_next_raw(p);
    p->prev = kw;
    b8 paren = expr_match(p, YTOK_LPAREN);
    u32 cond = parse_expr(p, 0);
    if (paren && !expr_match(p, YTOK_RPAREN)) {
        ast_diag(p, expr_peek(p).span, "Expected ')' after while condition.");
    }
    u32 body = parse_block(p);
    u32 n = add_node(p, YNODE_WHILE, kw.span);
    u32 mark = temp_mark(p);
    temp_push(p, cond);
    temp_push(p, body);
    temp_commit_children(p, n, mark);
    match_trailing_comment(p, n);
    return n;
}

static u32 parse_for_stmt(PARSER* p) {
    YSCRIPT_TOKEN kw = tok_next_raw(p);
    p->prev = kw;
    b8 paren = expr_match(p, YTOK_LPAREN);

    u32 init = YSCRIPT_AST_NONE;
    if (expr_peek(p).kind != YTOK_SEMI) {
        skip_ws_only(p);
        if (cur_tok(p).kind == YTOK_VAR) {
            init = parse_var_decl(p, false, false);
        } else {
            u32 lhs = parse_expr(p, 0);
            YSCRIPT_TOKEN next = expr_peek(p);
            E_YSCRIPT_AST_OP aop = assign_op(next.kind);
            if (aop != YOP_NONE) {
                (void)expr_advance(p);
                u32 rhs = parse_expr(p, 0);
                init = add_node(p, YNODE_ASSIGN, next.span);
                p->ast->nodes[init].op = (u32)aop;
                u32 m = temp_mark(p);
                temp_push(p, lhs);
                temp_push(p, rhs);
                temp_commit_children(p, init, m);
            } else {
                init = add_node(p, YNODE_EXPR_STMT, p->ast->nodes[lhs].span);
                u32 m = temp_mark(p);
                temp_push(p, lhs);
                temp_commit_children(p, init, m);
            }
        }
    }
    if (!expr_match(p, YTOK_SEMI)) ast_diag(p, expr_peek(p).span, "Expected ';' in for header.");

    u32 cond = YSCRIPT_AST_NONE;
    if (expr_peek(p).kind != YTOK_SEMI) {
        cond = parse_expr(p, 0);
    }
    if (!expr_match(p, YTOK_SEMI)) ast_diag(p, expr_peek(p).span, "Expected second ';' in for header.");

    u32 step = YSCRIPT_AST_NONE;
    if (expr_peek(p).kind != YTOK_RPAREN && expr_peek(p).kind != YTOK_LBRACE) {
        u32 lhs = parse_expr(p, 0);
        YSCRIPT_TOKEN next = expr_peek(p);
        E_YSCRIPT_AST_OP aop = assign_op(next.kind);
        if (aop != YOP_NONE) {
            (void)expr_advance(p);
            u32 rhs = parse_expr(p, 0);
            step = add_node(p, YNODE_ASSIGN, next.span);
            p->ast->nodes[step].op = (u32)aop;
            u32 m = temp_mark(p);
            temp_push(p, lhs);
            temp_push(p, rhs);
            temp_commit_children(p, step, m);
        } else {
            step = add_node(p, YNODE_EXPR_STMT, p->ast->nodes[lhs].span);
            u32 m = temp_mark(p);
            temp_push(p, lhs);
            temp_commit_children(p, step, m);
        }
    }
    if (paren && !expr_match(p, YTOK_RPAREN)) {
        ast_diag(p, expr_peek(p).span, "Expected ')' after for header.");
    }
    u32 body = parse_block(p);
    u32 n = add_node(p, YNODE_FOR, kw.span);
    u32 mark = temp_mark(p);
    temp_push(p, init);
    temp_push(p, cond);
    temp_push(p, step);
    temp_push(p, body);
    temp_commit_children(p, n, mark);
    match_trailing_comment(p, n);
    return n;
}

static u32 parse_stmt(PARSER* p) {
    YSCRIPT_TOKEN t = cur_tok(p);
    switch (t.kind) {
        case YTOK_VAR: return parse_var_decl(p, false, true);
        case YTOK_CONST: return parse_var_decl(p, true, true);
        case YTOK_FUNC: return parse_func_decl(p);
        case YTOK_IF: return parse_if_stmt(p);
        case YTOK_WHILE: return parse_while_stmt(p);
        case YTOK_FOR: return parse_for_stmt(p);
        case YTOK_LBRACE: return parse_block(p);
        case YTOK_RETURN: {
            YSCRIPT_TOKEN kw = tok_next_raw(p);
            p->prev = kw;
            u32 n = add_node(p, YNODE_RETURN, kw.span);
            YSCRIPT_TOKEN next = tok_peek_raw(p, 0);
            if (next.kind != YTOK_SEMI && next.kind != YTOK_NEWLINE && next.kind != YTOK_COMMENT &&
                next.kind != YTOK_RBRACE && next.kind != YTOK_EOF) {
                u32 val = parse_expr(p, 0);
                u32 mark = temp_mark(p);
                temp_push(p, val);
                temp_commit_children(p, n, mark);
            }
            consume_opt_semicolon(p, n);
            return n;
        }
        case YTOK_BREAK: {
            YSCRIPT_TOKEN kw = tok_next_raw(p);
            p->prev = kw;
            u32 n = add_node(p, YNODE_BREAK, kw.span);
            consume_opt_semicolon(p, n);
            return n;
        }
        case YTOK_CONTINUE: {
            YSCRIPT_TOKEN kw = tok_next_raw(p);
            p->prev = kw;
            u32 n = add_node(p, YNODE_CONTINUE, kw.span);
            consume_opt_semicolon(p, n);
            return n;
        }
        case YTOK_SEMI: {
            // Stray empty semicolon: consume quietly.
            p->prev = tok_next_raw(p);
            return YSCRIPT_AST_NONE;
        }
        case YTOK_ERROR: {
            return parse_error_stmt(p, t.span, "Unexpected token.");
        }
        default: {
            u32 diag_before = p->ast->diagnostic_count;
            u32 lhs = parse_expr(p, 0);
            if (p->ast->diagnostic_count > diag_before && p->ast->nodes[lhs].kind == YNODE_EXPR_ERROR) {
                // Recover rest of broken line cleanly into STMT_ERROR preserving full raw slice.
                return parse_error_stmt(p, t.span, "Invalid statement.");
            }
            YSCRIPT_TOKEN next = tok_peek_raw(p, 0);
            E_YSCRIPT_AST_OP aop = assign_op(next.kind);
            if (aop != YOP_NONE) {
                YSCRIPT_TOKEN eq = tok_next_raw(p);
                p->prev = eq;
                YSCRIPT_TOKEN raw = tok_peek_raw(p, 0);
                u32 rhs = YSCRIPT_AST_NONE;
                if (raw.kind == YTOK_NEWLINE || raw.kind == YTOK_COMMENT || raw.kind == YTOK_EOF ||
                    raw.kind == YTOK_SEMI || raw.kind == YTOK_RBRACE || is_stmt_start_token(raw.kind)) {
                    YSCRIPT_SPAN err_sp = {.offset = eq.span.offset + eq.span.length, .length = 0, .line = eq.span.line, .column = eq.span.column + eq.span.length};
                    ast_diag(p, err_sp, "Expected expression.");
                    rhs = add_node(p, YNODE_EXPR_ERROR, err_sp);
                    p->ast->nodes[rhs].raw = err_sp;
                } else {
                    rhs = parse_expr(p, 0);
                }
                u32 assign = add_node(p, YNODE_ASSIGN, eq.span);
                p->ast->nodes[assign].op = (u32)aop;
                u32 mark = temp_mark(p);
                temp_push(p, lhs);
                temp_push(p, rhs);
                temp_commit_children(p, assign, mark);
                consume_opt_semicolon(p, assign);
                return assign;
            }
            u32 stmt = add_node(p, YNODE_EXPR_STMT, p->ast->nodes[lhs].span);
            u32 mark = temp_mark(p);
            temp_push(p, lhs);
            temp_commit_children(p, stmt, mark);
            consume_opt_semicolon(p, stmt);
            return stmt;
        }
    }
}

YSCRIPT_AST* yscript_parse(const char* source, u64 length, const ALLOCATOR* alloc_opt) {
    if (!source) source = "";
    ALLOCATOR alloc = alloc_opt ? *alloc_opt : allocator_heap(MEMORY_TAG_GAME);
    YSCRIPT_AST* ast = allocator_allocate(&alloc, sizeof(YSCRIPT_AST), _Alignof(YSCRIPT_AST), MEMORY_TAG_GAME);
    if (!ast) return 0;
    ast->allocator = alloc;
    linear_allocator_create_growable(4096U, 4096U, &ast->arena);
    ast->source = linear_allocator_allocate_aligned(&ast->arena, length + 1U, 1);
    if (!ast->source) {
        yscript_ast_destroy(ast);
        return 0;
    }
    if (length > 0) memcpy(ast->source, source, (size_t)length);
    ast->source[length] = '\0';
    ast->source_len = length;
    ast->root = YSCRIPT_AST_NONE;

    // Pre-lex all tokens into a contiguous temporary array.
    PARSER p = {.ast = ast};
    yscript_lexer_init(&p.lex, ast->source, length);
    u32 tok_cap = 0;
    for (;;) {
        YSCRIPT_TOKEN tk = yscript_lexer_next(&p.lex);
        if (!ast_grow(&alloc, (void**)&p.tokens, &tok_cap, sizeof(YSCRIPT_TOKEN), _Alignof(YSCRIPT_TOKEN), p.token_count + 1U)) {
            break;
        }
        p.tokens[p.token_count++] = tk;
        if (tk.kind == YTOK_EOF) break;
    }

    u32 root = add_node(&p, YNODE_PROGRAM, (YSCRIPT_SPAN){0, (u32)length, 1U, 1U});
    ast->root = root;
    u32 mark = temp_mark(&p);

    for (;;) {
        skip_trivia(&p, true);
        u32 pos_before = p.token_pos;
        u32 tstart = p.pending_trivia_start;
        u32 tcount = p.pending_trivia_count;
        if (cur_tok(&p).kind == YTOK_EOF) {
            if (tcount > 0) {
                ast->nodes[root].end_trivia_start = tstart;
                ast->nodes[root].end_trivia_count = tcount;
            }
            break;
        }
        u32 attr_start = 0, attr_count = 0;
        (void)parse_attrs(&p, &attr_start, &attr_count);
        if (attr_count > 0) skip_trivia(&p, false);
        else skip_ws_only(&p);
        if (cur_tok(&p).kind == YTOK_EOF) {
            if (attr_count > 0) ast_diag(&p, cur_tok(&p).span, "Expected declaration after attribute.");
            if (tcount > 0) {
                ast->nodes[root].end_trivia_start = tstart;
                ast->nodes[root].end_trivia_count = tcount;
            }
            break;
        }
        if (cur_tok(&p).kind == YTOK_RBRACE) {
            YSCRIPT_TOKEN rb = tok_next_raw(&p);
            p.prev = rb;
            ast_diag(&p, rb.span, "Unexpected '}'.");
            u32 err = add_node(&p, YNODE_STMT_ERROR, rb.span);
            ast->nodes[err].raw = rb.span;
            attach_leading_trivia(&p, err, tstart, tcount);
            if (attr_count > 0) {
                ast->nodes[err].attr_start = attr_start;
                ast->nodes[err].attr_count = attr_count;
            }
            temp_push(&p, err);
            continue;
        }
        u32 st = parse_stmt(&p);
        if (st != YSCRIPT_AST_NONE) {
            attach_leading_trivia(&p, st, tstart, tcount);
            if (attr_count > 0) {
                ast->nodes[st].attr_start = attr_start;
                ast->nodes[st].attr_count = attr_count;
            }
            temp_push(&p, st);
        }
        if (p.token_pos == pos_before && cur_tok(&p).kind != YTOK_EOF) {
            (void)tok_next_raw(&p);
        }
    }
    temp_commit_children(&p, root, mark);

    allocator_free(&alloc, p.tokens, (u64)tok_cap * sizeof(YSCRIPT_TOKEN));
    allocator_free(&alloc, p.temp_children, (u64)p.temp_cap * sizeof(u32));
    return ast;
}

void yscript_ast_destroy(YSCRIPT_AST* ast) {
    if (!ast) return;
    ALLOCATOR alloc = ast->allocator;
    allocator_free(&alloc, ast->nodes, (u64)ast->node_cap * sizeof(YSCRIPT_NODE));
    allocator_free(&alloc, ast->children, (u64)ast->child_cap * sizeof(u32));
    allocator_free(&alloc, ast->trivia, (u64)ast->trivia_cap * sizeof(YSCRIPT_TRIVIA));
    allocator_free(&alloc, ast->attrs, (u64)ast->attr_cap * sizeof(YSCRIPT_ATTR));
    allocator_free(&alloc, ast->diagnostics, (u64)ast->diagnostic_cap * sizeof(YSCRIPT_DIAG));
    linear_allocator_destroy(&ast->arena);
    allocator_free(&alloc, ast, sizeof(YSCRIPT_AST));
}
