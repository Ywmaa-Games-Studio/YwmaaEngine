#include "scripting/yscript_graph_bridge.h"

#if !defined(YSCRIPT_GRAPH_ENABLED) || !YSCRIPT_GRAPH_ENABLED

b8 yscript_graph_is_available(void) {
    return false;
}

#else

#include "yscript_ast.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

b8 yscript_graph_is_available(void) {
    return true;
}

// ---- Allocator & string helpers ----

static b8 ys_grow(const ALLOCATOR* alloc, void** ptr, u32* cap, u64 elem_size, u64 elem_align, u32 needed) {
    if (needed <= *cap) return true;
    u32 ncap = *cap ? (*cap * 2U) : 8U;
    while (ncap < needed) {
        if (ncap > 0x7FFFFFFFU) return false;
        ncap *= 2U;
    }
    void* next = allocator_reallocate(alloc, *ptr, (u64)(*cap) * elem_size, (u64)ncap * elem_size, elem_align, MEMORY_TAG_GAME);
    if (!next) return false;
    *ptr = next;
    *cap = ncap;
    return true;
}

static char* ys_strdup_n(const ALLOCATOR* alloc, const char* s, u64 len) {
    if (!s && len == 0) return 0;
    char* out = allocator_allocate(alloc, len + 1U, 1, MEMORY_TAG_GAME);
    if (!out) return 0;
    if (len > 0 && s) memcpy(out, s, (size_t)len);
    out[len] = '\0';
    return out;
}

static char* ys_strdup(const ALLOCATOR* alloc, const char* s) {
    if (!s) return 0;
    return ys_strdup_n(alloc, s, strlen(s));
}

static void ys_strfree(const ALLOCATOR* alloc, char** s) {
    if (!s || !*s) return;
    u64 len = strlen(*s) + 1U;
    allocator_free(alloc, *s, len);
    *s = 0;
}

static void ys_copy_z(char* dst, u32 cap, const char* src, u64 len) {
    if (!dst || cap == 0) return;
    if (len >= cap) len = cap - 1U;
    if (len > 0 && src) memcpy(dst, src, (size_t)len);
    dst[len] = '\0';
}

static void ys_copy_span_z(const YSCRIPT_AST* ast, YSCRIPT_SPAN sp, char* dst, u32 cap) {
    if (!dst || cap == 0) return;
    if (sp.length == 0 || sp.offset >= ast->source_len) {
        dst[0] = '\0';
        return;
    }
    u64 avail = ast->source_len - sp.offset;
    u64 len = sp.length < avail ? sp.length : avail;
    ys_copy_z(dst, cap, ast->source + sp.offset, len);
}

static void ys_err(char* buf, u32 cap, const char* msg) {
    if (buf && cap > 0) snprintf(buf, cap, "%s", msg ? msg : "");
}

// ---- Dynamic string buffer ----

typedef struct STR_BUF {
    ALLOCATOR alloc;
    char* data;
    u32 len;
    u32 cap;
    u32 line;  // 1-based current line number while emitting.
} STR_BUF;

static void sb_init(STR_BUF* sb, const ALLOCATOR* alloc) {
    *sb = (STR_BUF){.alloc = *alloc, .line = 1U};
}

static void sb_destroy(STR_BUF* sb) {
    if (sb->data) allocator_free(&sb->alloc, sb->data, sb->cap);
    sb->data = 0;
    sb->len = 0;
    sb->cap = 0;
}

static void sb_grow(STR_BUF* sb, u32 extra) {
    u32 needed = sb->len + extra + 1U;
    if (needed <= sb->cap) return;
    u32 ncap = sb->cap ? (sb->cap * 2U) : 256U;
    while (ncap < needed) ncap *= 2U;
    char* next = allocator_reallocate(&sb->alloc, sb->data, sb->cap, ncap, 1, MEMORY_TAG_GAME);
    if (!next) return;
    sb->data = next;
    sb->cap = ncap;
}

static void sb_bytes(STR_BUF* sb, const char* s, u32 len) {
    if (!s || len == 0) return;
    sb_grow(sb, len);
    if (!sb->data) return;
    memcpy(sb->data + sb->len, s, len);
    for (u32 i = 0; i < len; ++i) {
        if (s[i] == '\n') ++sb->line;
    }
    sb->len += len;
    sb->data[sb->len] = '\0';
}

static void sb_str(STR_BUF* sb, const char* s) {
    if (s) sb_bytes(sb, s, (u32)strlen(s));
}

static void sb_indent(STR_BUF* sb, u32 depth) {
    for (u32 i = 0; i < depth; ++i) sb_bytes(sb, "    ", 4U);
}

static void sb_span(STR_BUF* sb, const YSCRIPT_AST* ast, YSCRIPT_SPAN sp) {
    if (sp.length == 0 || sp.offset + sp.length > ast->source_len) return;
    sb_bytes(sb, ast->source + sp.offset, sp.length);
}

// ---- Operator & type helpers ----

static const char* ys_op_str(u32 op) {
    switch ((E_YSGRAPH_OP)op) {
        case YSGRAPH_OP_NEG: return "-";
        case YSGRAPH_OP_NOT: return "!";
        case YSGRAPH_OP_ADD: return "+";
        case YSGRAPH_OP_SUB: return "-";
        case YSGRAPH_OP_MUL: return "*";
        case YSGRAPH_OP_DIV: return "/";
        case YSGRAPH_OP_MOD: return "%";
        case YSGRAPH_OP_EQ: return "==";
        case YSGRAPH_OP_NE: return "!=";
        case YSGRAPH_OP_LT: return "<";
        case YSGRAPH_OP_LE: return "<=";
        case YSGRAPH_OP_GT: return ">";
        case YSGRAPH_OP_GE: return ">=";
        case YSGRAPH_OP_AND: return "&&";
        case YSGRAPH_OP_OR: return "||";
        case YSGRAPH_OP_ASSIGN: return "=";
        case YSGRAPH_OP_ADD_ASSIGN: return "+=";
        case YSGRAPH_OP_SUB_ASSIGN: return "-=";
        case YSGRAPH_OP_MUL_ASSIGN: return "*=";
        case YSGRAPH_OP_DIV_ASSIGN: return "/=";
        default: return "";
    }
}

static E_YSGRAPH_OP ys_op_from_name(const char* name) {
    if (!name || !name[0]) return YSGRAPH_OP_ADD;
    if (strcmp(name, "+") == 0 || strcmp(name, "Add") == 0) return YSGRAPH_OP_ADD;
    if (strcmp(name, "-") == 0 || strcmp(name, "Sub") == 0) return YSGRAPH_OP_SUB;
    if (strcmp(name, "*") == 0 || strcmp(name, "Mul") == 0) return YSGRAPH_OP_MUL;
    if (strcmp(name, "/") == 0 || strcmp(name, "Div") == 0) return YSGRAPH_OP_DIV;
    if (strcmp(name, "%") == 0 || strcmp(name, "Mod") == 0) return YSGRAPH_OP_MOD;
    if (strcmp(name, "==") == 0 || strcmp(name, "Eq") == 0) return YSGRAPH_OP_EQ;
    if (strcmp(name, "!=") == 0 || strcmp(name, "Ne") == 0) return YSGRAPH_OP_NE;
    if (strcmp(name, "<") == 0 || strcmp(name, "Lt") == 0) return YSGRAPH_OP_LT;
    if (strcmp(name, "<=") == 0 || strcmp(name, "Le") == 0) return YSGRAPH_OP_LE;
    if (strcmp(name, ">") == 0 || strcmp(name, "Gt") == 0) return YSGRAPH_OP_GT;
    if (strcmp(name, ">=") == 0 || strcmp(name, "Ge") == 0) return YSGRAPH_OP_GE;
    if (strcmp(name, "&&") == 0 || strcmp(name, "And") == 0) return YSGRAPH_OP_AND;
    if (strcmp(name, "||") == 0 || strcmp(name, "Or") == 0) return YSGRAPH_OP_OR;
    if (strcmp(name, "!") == 0 || strcmp(name, "Not") == 0) return YSGRAPH_OP_NOT;
    if (strcmp(name, "Neg") == 0) return YSGRAPH_OP_NEG;
    return YSGRAPH_OP_ADD;
}

static E_YSGRAPH_SOCKET_TYPE sock_from_type_name(const char* ty) {
    if (!ty || !ty[0]) return YSGRAPH_SOCK_ANY;
    if (strcmp(ty, "bool") == 0) return YSGRAPH_SOCK_BOOL;
    if (strcmp(ty, "int") == 0 || strcmp(ty, "int64") == 0) return YSGRAPH_SOCK_INT;
    if (strcmp(ty, "float") == 0 || strcmp(ty, "float64") == 0) return YSGRAPH_SOCK_FLOAT;
    if (strcmp(ty, "Vector2") == 0 || strcmp(ty, "Vector3") == 0 || strcmp(ty, "Vector4") == 0 || strcmp(ty, "Quat") == 0) return YSGRAPH_SOCK_VEC;
    if (strcmp(ty, "Color") == 0) return YSGRAPH_SOCK_COLOR;
    if (strcmp(ty, "string") == 0) return YSGRAPH_SOCK_STRING;
    if (strcmp(ty, "Entity") == 0) return YSGRAPH_SOCK_ENTITY;
    if (strcmp(ty, "Name") == 0) return YSGRAPH_SOCK_NAME;
    return YSGRAPH_SOCK_ANY;
}

b8 yscript_graph_sockets_compatible(E_YSGRAPH_SOCKET_TYPE out_type, E_YSGRAPH_SOCKET_TYPE in_type) {
    if (out_type == YSGRAPH_SOCK_FLOW || in_type == YSGRAPH_SOCK_FLOW) {
        return out_type == YSGRAPH_SOCK_FLOW && in_type == YSGRAPH_SOCK_FLOW;
    }
    if (out_type == YSGRAPH_SOCK_ANY || in_type == YSGRAPH_SOCK_ANY) return true;
    if (out_type == in_type) return true;
    // Allow numeric widening/coercion matching YScript semantics.
    if ((out_type == YSGRAPH_SOCK_INT && in_type == YSGRAPH_SOCK_FLOAT) ||
        (out_type == YSGRAPH_SOCK_FLOAT && in_type == YSGRAPH_SOCK_INT)) {
        return true;
    }
    return false;
}

// ---- Known event / builtin pin metadata ----

typedef struct KNOWN_PIN {
    const char* name;
    E_YSGRAPH_SOCKET_TYPE type;
    const char* def;
} KNOWN_PIN;

typedef struct KNOWN_CALL {
    const char* name;
    const char* title;
    b8 is_pure;
    E_YSGRAPH_SOCKET_TYPE ret_type;
    u32 arg_count;
    KNOWN_PIN args[6];
} KNOWN_CALL;

static const KNOWN_CALL g_known_calls[] = {
    {"yhost_log", "Log", false, YSGRAPH_SOCK_ANY, 2, {{"Level", YSGRAPH_SOCK_INT, "1"}, {"Message", YSGRAPH_SOCK_STRING, "\"hello\""}}},
    {"yhost_translate", "Translate", false, YSGRAPH_SOCK_BOOL, 2, {{"Entity", YSGRAPH_SOCK_ENTITY, "self"}, {"Delta", YSGRAPH_SOCK_VEC, "Vector3(0.0, 0.0, 0.0)"}}},
    {"yhost_position_set", "Set Position", false, YSGRAPH_SOCK_BOOL, 2, {{"Entity", YSGRAPH_SOCK_ENTITY, "self"}, {"Pos", YSGRAPH_SOCK_VEC, "Vector3(0.0, 0.0, 0.0)"}}},
    {"yhost_position_get", "Get Position", true, YSGRAPH_SOCK_VEC, 1, {{"Entity", YSGRAPH_SOCK_ENTITY, "self"}}},
    {"yhost_scale_set", "Set Scale", false, YSGRAPH_SOCK_BOOL, 2, {{"Entity", YSGRAPH_SOCK_ENTITY, "self"}, {"Scale", YSGRAPH_SOCK_VEC, "Vector3(1.0, 1.0, 1.0)"}}},
    {"yhost_rotate_axis_angle", "Rotate Axis", false, YSGRAPH_SOCK_BOOL, 4, {{"X", YSGRAPH_SOCK_FLOAT, "0.0"}, {"Y", YSGRAPH_SOCK_FLOAT, "1.0"}, {"Z", YSGRAPH_SOCK_FLOAT, "0.0"}, {"Angle", YSGRAPH_SOCK_FLOAT, "0.0"}}},
    {"yhost_event_emit", "Emit Event", false, YSGRAPH_SOCK_BOOL, 3, {{"Name", YSGRAPH_SOCK_NAME, "yname_hash(\"event\")"}, {"Sender", YSGRAPH_SOCK_ENTITY, "self"}, {"Payload", YSGRAPH_SOCK_INT, "0"}}},
    {"yhost_audio_play", "Play Audio", false, YSGRAPH_SOCK_BOOL, 1, {{"Entity", YSGRAPH_SOCK_ENTITY, "self"}}},
    {"yhost_audio_stop", "Stop Audio", false, YSGRAPH_SOCK_BOOL, 1, {{"Entity", YSGRAPH_SOCK_ENTITY, "self"}}},
    {"yhost_physics_force_add", "Add Force", false, YSGRAPH_SOCK_BOOL, 2, {{"Entity", YSGRAPH_SOCK_ENTITY, "self"}, {"Force", YSGRAPH_SOCK_VEC, "Vector3(0.0, 0.0, 0.0)"}}},
    {"yhost_physics_impulse_add", "Add Impulse", false, YSGRAPH_SOCK_BOOL, 2, {{"Entity", YSGRAPH_SOCK_ENTITY, "self"}, {"Impulse", YSGRAPH_SOCK_VEC, "Vector3(0.0, 0.0, 0.0)"}}},
    {"yhost_input_action_down", "Action Down", true, YSGRAPH_SOCK_BOOL, 1, {{"Action", YSGRAPH_SOCK_STRING, "\"jump\""}}},
    {"yhost_input_action_just_pressed", "Action Pressed", true, YSGRAPH_SOCK_BOOL, 1, {{"Action", YSGRAPH_SOCK_STRING, "\"jump\""}}},
    {"yhost_input_action_value", "Action Value", true, YSGRAPH_SOCK_FLOAT, 1, {{"Action", YSGRAPH_SOCK_STRING, "\"move\""}}},
    {"yhost_input_action_vector2", "Action Vec2", true, YSGRAPH_SOCK_VEC, 1, {{"Action", YSGRAPH_SOCK_STRING, "\"move\""}}},
    {"print", "Print", false, YSGRAPH_SOCK_ANY, 1, {{"Value", YSGRAPH_SOCK_ANY, "\"\""}}},
    {"deg_to_rad", "Deg to Rad", true, YSGRAPH_SOCK_FLOAT, 1, {{"Deg", YSGRAPH_SOCK_FLOAT, "0.0"}}},
    {"rad_to_deg", "Rad to Deg", true, YSGRAPH_SOCK_FLOAT, 1, {{"Rad", YSGRAPH_SOCK_FLOAT, "0.0"}}},
    {"sin", "Sin", true, YSGRAPH_SOCK_FLOAT, 1, {{"X", YSGRAPH_SOCK_FLOAT, "0.0"}}},
    {"cos", "Cos", true, YSGRAPH_SOCK_FLOAT, 1, {{"X", YSGRAPH_SOCK_FLOAT, "0.0"}}},
    {"sqrt", "Sqrt", true, YSGRAPH_SOCK_FLOAT, 1, {{"X", YSGRAPH_SOCK_FLOAT, "0.0"}}},
    {"abs", "Abs", true, YSGRAPH_SOCK_FLOAT, 1, {{"X", YSGRAPH_SOCK_FLOAT, "0.0"}}},
    {"clamp", "Clamp", true, YSGRAPH_SOCK_FLOAT, 3, {{"X", YSGRAPH_SOCK_FLOAT, "0.0"}, {"Min", YSGRAPH_SOCK_FLOAT, "0.0"}, {"Max", YSGRAPH_SOCK_FLOAT, "1.0"}}},
    {"lerp", "Lerp", true, YSGRAPH_SOCK_FLOAT, 3, {{"A", YSGRAPH_SOCK_FLOAT, "0.0"}, {"B", YSGRAPH_SOCK_FLOAT, "1.0"}, {"T", YSGRAPH_SOCK_FLOAT, "0.5"}}},
    {"yname_hash", "Name Hash", true, YSGRAPH_SOCK_NAME, 1, {{"Name", YSGRAPH_SOCK_STRING, "\"event\""}}},
};

static const KNOWN_CALL* find_known_call(const char* name) {
    if (!name) return 0;
    const u32 count = (u32)(sizeof(g_known_calls) / sizeof(g_known_calls[0]));
    for (u32 i = 0; i < count; ++i) {
        if (strcmp(g_known_calls[i].name, name) == 0) return &g_known_calls[i];
    }
    return 0;
}

static b8 is_vec_ctor_name(const char* name) {
    return name && (strcmp(name, "Vector2") == 0 || strcmp(name, "Vector3") == 0 ||
                    strcmp(name, "Vector4") == 0 || strcmp(name, "Quat") == 0 ||
                    strcmp(name, "Color") == 0);
}

static u32 vec_ctor_arity(const char* name) {
    if (!name) return 0;
    if (strcmp(name, "Vector2") == 0) return 2U;
    if (strcmp(name, "Vector3") == 0) return 3U;
    if (strcmp(name, "Vector4") == 0 || strcmp(name, "Quat") == 0 || strcmp(name, "Color") == 0) return 4U;
    return 0;
}

static const char* vec_comp_label(const char* type_name, u32 idx) {
    static const char* const xyzw[4] = {"X", "Y", "Z", "W"};
    static const char* const rgba[4] = {"R", "G", "B", "A"};
    if (idx >= 4U) return "V";
    return (type_name && strcmp(type_name, "Color") == 0) ? rgba[idx] : xyzw[idx];
}

// ---- Graph node / pin / trivia allocation & free ----

static void trivia_array_free(const ALLOCATOR* alloc, YSGRAPH_TRIVIA_LINE** arr, u32* count) {
    if (!arr || !*arr) return;
    for (u32 i = 0; i < *count; ++i) {
        ys_strfree(alloc, &(*arr)[i].text);
    }
    allocator_free(alloc, *arr, (u64)(*count) * sizeof(YSGRAPH_TRIVIA_LINE));
    *arr = 0;
    *count = 0;
}

static void node_free_contents(const ALLOCATOR* alloc, YSGRAPH_NODE* n) {
    ys_strfree(alloc, &n->raw_code);
    for (u32 i = 0; i < n->input_count; ++i) ys_strfree(alloc, &n->inputs[i].default_expr);
    for (u32 i = 0; i < n->output_count; ++i) ys_strfree(alloc, &n->outputs[i].default_expr);
    trivia_array_free(alloc, &n->leading_trivia, &n->leading_trivia_count);
    ys_strfree(alloc, &n->trailing_comment);
    ys_strfree(alloc, &n->attrs_text);
    trivia_array_free(alloc, &n->end_trivia, &n->end_trivia_count);
    trivia_array_free(alloc, &n->else_end_trivia, &n->else_end_trivia_count);
}

static void var_free_contents(const ALLOCATOR* alloc, YSGRAPH_VAR* v) {
    ys_strfree(alloc, &v->init_expr);
    ys_strfree(alloc, &v->attrs_text);
    trivia_array_free(alloc, &v->leading_trivia, &v->leading_trivia_count);
    ys_strfree(alloc, &v->trailing_comment);
}

static YSGRAPH_NODE* graph_push_node(YSCRIPT_GRAPH* g, E_YSGRAPH_NODE_KIND kind) {
    if (!ys_grow(&g->allocator, (void**)&g->nodes, &g->node_cap, sizeof(YSGRAPH_NODE), _Alignof(YSGRAPH_NODE), g->node_count + 1U)) {
        return 0;
    }
    YSGRAPH_NODE* n = &g->nodes[g->node_count++];
    memset(n, 0, sizeof(*n));
    n->id = g->next_node_id++;
    n->kind = kind;
    return n;
}

static YSGRAPH_VAR* graph_push_var(YSCRIPT_GRAPH* g) {
    if (!ys_grow(&g->allocator, (void**)&g->vars, &g->var_cap, sizeof(YSGRAPH_VAR), _Alignof(YSGRAPH_VAR), g->var_count + 1U)) {
        return 0;
    }
    YSGRAPH_VAR* v = &g->vars[g->var_count++];
    memset(v, 0, sizeof(*v));
    return v;
}

static b8 graph_push_top_item(YSCRIPT_GRAPH* g, b8 is_var, u32 index_or_id) {
    if (!ys_grow(&g->allocator, (void**)&g->top_items, &g->top_item_cap, sizeof(YSGRAPH_TOP_ITEM), _Alignof(YSGRAPH_TOP_ITEM), g->top_item_count + 1U)) {
        return false;
    }
    g->top_items[g->top_item_count++] = (YSGRAPH_TOP_ITEM){.is_var = is_var, .index_or_node_id = index_or_id};
    return true;
}

static b8 graph_push_link_raw(YSCRIPT_GRAPH* g, u32 from_node, u32 from_pin, u32 to_node, u32 to_pin, b8 is_flow) {
    if (!ys_grow(&g->allocator, (void**)&g->links, &g->link_cap, sizeof(YSGRAPH_LINK), _Alignof(YSGRAPH_LINK), g->link_count + 1U)) {
        return false;
    }
    g->links[g->link_count++] = (YSGRAPH_LINK){
        .from_node = from_node,
        .from_pin = from_pin,
        .to_node = to_node,
        .to_pin = to_pin,
        .is_flow = is_flow,
    };
    return true;
}

static u32 node_add_pin(const ALLOCATOR* alloc, YSGRAPH_NODE* n, b8 is_output, const char* name, E_YSGRAPH_SOCKET_TYPE type, const char* default_expr) {
    YSGRAPH_PIN* arr = is_output ? n->outputs : n->inputs;
    u32* cnt = is_output ? &n->output_count : &n->input_count;
    if (*cnt >= YSGRAPH_MAX_PINS) return YSGRAPH_NONE;
    u32 idx = (*cnt)++;
    YSGRAPH_PIN* p = &arr[idx];
    memset(p, 0, sizeof(*p));
    snprintf(p->name, sizeof(p->name), "%s", name ? name : "");
    p->type = type;
    p->is_output = is_output;
    if (!is_output && default_expr) p->default_expr = ys_strdup(alloc, default_expr);
    return idx;
}

static void graph_destroy_contents(YSCRIPT_GRAPH* g) {
    const ALLOCATOR* alloc = &g->allocator;
    for (u32 i = 0; i < g->node_count; ++i) node_free_contents(alloc, &g->nodes[i]);
    allocator_free(alloc, g->nodes, (u64)g->node_cap * sizeof(YSGRAPH_NODE));
    allocator_free(alloc, g->links, (u64)g->link_cap * sizeof(YSGRAPH_LINK));
    for (u32 i = 0; i < g->var_count; ++i) var_free_contents(alloc, &g->vars[i]);
    allocator_free(alloc, g->vars, (u64)g->var_cap * sizeof(YSGRAPH_VAR));
    allocator_free(alloc, g->top_items, (u64)g->top_item_cap * sizeof(YSGRAPH_TOP_ITEM));
    trivia_array_free(alloc, &g->eof_trivia, &g->eof_trivia_count);
    allocator_free(alloc, g->diagnostics, (u64)g->diagnostic_cap * sizeof(YSGRAPH_DIAG));
    g->nodes = 0; g->node_count = g->node_cap = 0;
    g->links = 0; g->link_count = g->link_cap = 0;
    g->vars = 0; g->var_count = g->var_cap = 0;
    g->top_items = 0; g->top_item_count = g->top_item_cap = 0;
    g->diagnostics = 0; g->diagnostic_count = g->diagnostic_cap = 0;
    g->has_errors = false;
}

void yscript_graph_destroy(YSCRIPT_GRAPH* graph) {
    if (!graph) return;
    ALLOCATOR alloc = graph->allocator;
    graph_destroy_contents(graph);
    allocator_free(&alloc, graph, sizeof(YSCRIPT_GRAPH));
}

i32 yscript_graph_node_find(const YSCRIPT_GRAPH* graph, u32 node_id) {
    if (!graph) return -1;
    for (u32 i = 0; i < graph->node_count; ++i) {
        if (graph->nodes[i].id == node_id) return (i32)i;
    }
    return -1;
}

static YSGRAPH_NODE* node_get_mut(YSCRIPT_GRAPH* g, u32 node_id) {
    i32 idx = yscript_graph_node_find(g, node_id);
    return idx >= 0 ? &g->nodes[idx] : 0;
}

static const YSGRAPH_NODE* node_get_const(const YSCRIPT_GRAPH* g, u32 node_id) {
    i32 idx = yscript_graph_node_find(g, node_id);
    return idx >= 0 ? &g->nodes[idx] : 0;
}

// ---- `# @layout` metadata parsing ----

#define MAX_SUB_LAYOUTS 32U

typedef struct SUB_LAYOUT {
    u32 idx;
    Vector2 pos;
    b8 valid;
} SUB_LAYOUT;

typedef struct PARSED_LAYOUT {
    b8 has_pos;
    Vector2 pos;
    b8 collapsed;
    SUB_LAYOUT subs[MAX_SUB_LAYOUTS];
    u32 sub_count;
} PARSED_LAYOUT;

static b8 parse_int_token(const char** pp, i32* out_val) {
    const char* p = *pp;
    char* end = 0;
    long v = strtol(p, &end, 10);
    if (!end || end == p) return false;
    *out_val = (i32)v;
    *pp = end;
    return true;
}

// Parses strictly canonical `# @layout x=<int> y=<int>[ collapsed=1][ d<k>=<int>,<int>...]`.
// Returns false for any unrecognized/legacy `# @layout` comment so it stays verbatim in leading_trivia.
static b8 parse_canonical_layout_comment(const char* text, u32 len, PARSED_LAYOUT* out) {
    static const char prefix[] = "# @layout ";
    const u32 plen = (u32)(sizeof(prefix) - 1U);
    if (!text || len <= plen || memcmp(text, prefix, plen) != 0) return false;

    char buf[512];
    if (len >= sizeof(buf)) return false;
    memcpy(buf, text, len);
    buf[len] = '\0';

    PARSED_LAYOUT res;
    memset(&res, 0, sizeof(res));
    b8 got_x = false, got_y = false;

    const char* p = buf + plen;
    while (*p) {
        while (*p == ' ' || *p == '\t') ++p;
        if (!*p) break;
        if (strncmp(p, "x=", 2) == 0) {
            p += 2;
            i32 v = 0;
            if (!parse_int_token(&p, &v)) return false;
            res.pos.x = (f32)v;
            got_x = true;
        } else if (strncmp(p, "y=", 2) == 0) {
            p += 2;
            i32 v = 0;
            if (!parse_int_token(&p, &v)) return false;
            res.pos.y = (f32)v;
            got_y = true;
        } else if (strncmp(p, "collapsed=", 10) == 0) {
            p += 10;
            i32 v = 0;
            if (!parse_int_token(&p, &v) || (v != 0 && v != 1)) return false;
            res.collapsed = (v != 0);
        } else if (*p == 'd' && isdigit((unsigned char)p[1])) {
            ++p;
            i32 idx = 0, dx = 0, dy = 0;
            if (!parse_int_token(&p, &idx) || *p != '=') return false;
            ++p;
            if (!parse_int_token(&p, &dx) || *p != ',') return false;
            ++p;
            if (!parse_int_token(&p, &dy)) return false;
            if (idx >= 0 && res.sub_count < MAX_SUB_LAYOUTS) {
                res.subs[res.sub_count++] = (SUB_LAYOUT){.idx = (u32)idx, .pos = {{{(f32)dx, (f32)dy}}}, .valid = true};
            }
        } else {
            return false;
        }
        if (*p && *p != ' ' && *p != '\t') return false;
    }

    if (!got_x || !got_y) return false;
    res.has_pos = true;
    *out = res;
    return true;
}

// ---- AST expression formatting (exact mirror of yscript_format.c) ----

static void fmt_ast_expr(STR_BUF* sb, const YSCRIPT_AST* ast, u32 node_idx) {
    if (node_idx == YSCRIPT_AST_NONE || node_idx >= ast->node_count) return;
    const YSCRIPT_NODE* n = &ast->nodes[node_idx];
    switch (n->kind) {
        case YNODE_LIT_INT:
        case YNODE_LIT_FLOAT:
        case YNODE_LIT_STRING:
        case YNODE_EXPR_ERROR:
            sb_span(sb, ast, n->raw);
            break;
        case YNODE_LIT_BOOL:
            sb_str(sb, n->bool_val ? "true" : "false");
            break;
        case YNODE_IDENT:
            sb_span(sb, ast, n->name);
            break;
        case YNODE_UNARY:
            sb_str(sb, ys_op_str(n->op));
            if (n->child_count >= 1U) fmt_ast_expr(sb, ast, ast->children[n->child_start]);
            break;
        case YNODE_BINARY:
            if (n->child_count >= 2U) {
                fmt_ast_expr(sb, ast, ast->children[n->child_start]);
                sb_bytes(sb, " ", 1U);
                sb_str(sb, ys_op_str(n->op));
                sb_bytes(sb, " ", 1U);
                fmt_ast_expr(sb, ast, ast->children[n->child_start + 1U]);
            }
            break;
        case YNODE_GROUP:
            sb_bytes(sb, "(", 1U);
            if (n->child_count >= 1U) fmt_ast_expr(sb, ast, ast->children[n->child_start]);
            sb_bytes(sb, ")", 1U);
            break;
        case YNODE_ARRAY_LIT:
            sb_bytes(sb, "[", 1U);
            for (u32 i = 0; i < n->child_count; ++i) {
                if (i > 0) sb_bytes(sb, ", ", 2U);
                fmt_ast_expr(sb, ast, ast->children[n->child_start + i]);
            }
            sb_bytes(sb, "]", 1U);
            break;
        case YNODE_CALL:
            if (n->child_count >= 1U) {
                fmt_ast_expr(sb, ast, ast->children[n->child_start]);
                sb_bytes(sb, "(", 1U);
                for (u32 i = 1U; i < n->child_count; ++i) {
                    if (i > 1U) sb_bytes(sb, ", ", 2U);
                    fmt_ast_expr(sb, ast, ast->children[n->child_start + i]);
                }
                sb_bytes(sb, ")", 1U);
            }
            break;
        case YNODE_FIELD:
            if (n->child_count >= 1U) {
                fmt_ast_expr(sb, ast, ast->children[n->child_start]);
                sb_bytes(sb, ".", 1U);
                sb_span(sb, ast, n->name);
            }
            break;
        case YNODE_INDEX:
            if (n->child_count >= 2U) {
                fmt_ast_expr(sb, ast, ast->children[n->child_start]);
                sb_bytes(sb, "[", 1U);
                fmt_ast_expr(sb, ast, ast->children[n->child_start + 1U]);
                sb_bytes(sb, "]", 1U);
            }
            break;
        default:
            break;
    }
}

static char* ast_expr_to_string(const YSCRIPT_AST* ast, const ALLOCATOR* alloc, u32 node_idx) {
    STR_BUF sb;
    sb_init(&sb, alloc);
    fmt_ast_expr(&sb, ast, node_idx);
    if (!sb.data) {
        sb_destroy(&sb);
        return ys_strdup(alloc, "");
    }
    return sb.data;
}

static void fmt_ast_inline_stmt(STR_BUF* sb, const YSCRIPT_AST* ast, u32 node_idx) {
    if (node_idx == YSCRIPT_AST_NONE || node_idx >= ast->node_count) return;
    const YSCRIPT_NODE* n = &ast->nodes[node_idx];
    switch (n->kind) {
        case YNODE_VAR_DECL:
            sb_str(sb, "var ");
            sb_span(sb, ast, n->name);
            if (n->type_name.length > 0) {
                sb_str(sb, ": ");
                sb_span(sb, ast, n->type_name);
            }
            if (n->child_count >= 1U) {
                sb_str(sb, " = ");
                fmt_ast_expr(sb, ast, ast->children[n->child_start]);
            }
            break;
        case YNODE_ASSIGN:
            if (n->child_count >= 2U) {
                fmt_ast_expr(sb, ast, ast->children[n->child_start]);
                sb_bytes(sb, " ", 1U);
                sb_str(sb, ys_op_str(n->op));
                sb_bytes(sb, " ", 1U);
                fmt_ast_expr(sb, ast, ast->children[n->child_start + 1U]);
            }
            break;
        case YNODE_EXPR_STMT:
            if (n->child_count >= 1U) fmt_ast_expr(sb, ast, ast->children[n->child_start]);
            break;
        default:
            break;
    }
}

static void fmt_ast_stmt(STR_BUF* sb, const YSCRIPT_AST* ast, u32 node_idx, u32 depth, b8 is_first);

static void fmt_ast_trivia(STR_BUF* sb, const YSCRIPT_AST* ast, u32 start, u32 count, u32 depth, b8 skip_leading_blank) {
    if (start == YSCRIPT_AST_NONE || count == 0) return;
    b8 prev_blank = skip_leading_blank;
    for (u32 i = 0; i < count; ++i) {
        const YSCRIPT_TRIVIA* tr = &ast->trivia[start + i];
        if (tr->kind == YSCRIPT_TRIVIA_BLANK) {
            if (!prev_blank && sb->len > 0) {
                sb_bytes(sb, "\n", 1U);
                prev_blank = true;
            }
        } else {
            sb_indent(sb, depth);
            sb_span(sb, ast, tr->span);
            sb_bytes(sb, "\n", 1U);
            prev_blank = false;
        }
    }
}

static void fmt_ast_block(STR_BUF* sb, const YSCRIPT_AST* ast, u32 blk_idx, u32 depth) {
    if (blk_idx == YSCRIPT_AST_NONE || blk_idx >= ast->node_count) {
        sb_str(sb, "{}");
        return;
    }
    const YSCRIPT_NODE* blk = &ast->nodes[blk_idx];
    sb_str(sb, "{\n");
    for (u32 i = 0; i < blk->child_count; ++i) {
        fmt_ast_stmt(sb, ast, ast->children[blk->child_start + i], depth + 1U, i == 0);
    }
    fmt_ast_trivia(sb, ast, blk->end_trivia_start, blk->end_trivia_count, depth + 1U, blk->child_count == 0);
    sb_indent(sb, depth);
    sb_bytes(sb, "}", 1U);
}

static void fmt_ast_stmt(STR_BUF* sb, const YSCRIPT_AST* ast, u32 node_idx, u32 depth, b8 is_first) {
    if (node_idx == YSCRIPT_AST_NONE || node_idx >= ast->node_count) return;
    const YSCRIPT_NODE* n = &ast->nodes[node_idx];
    if (!is_first) {
        fmt_ast_trivia(sb, ast, n->leading_trivia_start, n->leading_trivia_count, depth, false);
    } else if (depth > 0) {
        fmt_ast_trivia(sb, ast, n->leading_trivia_start, n->leading_trivia_count, depth, true);
    }
    for (u32 a = 0; a < n->attr_count; ++a) {
        const YSCRIPT_ATTR* attr = &ast->attrs[n->attr_start + a];
        sb_indent(sb, depth);
        sb_bytes(sb, "@", 1U);
        sb_span(sb, ast, attr->name);
        if (attr->arg_count > 0) {
            sb_bytes(sb, "(", 1U);
            for (u32 k = 0; k < attr->arg_count; ++k) {
                if (k > 0) sb_bytes(sb, ", ", 2U);
                fmt_ast_expr(sb, ast, ast->children[attr->arg_start + k]);
            }
            sb_bytes(sb, ")", 1U);
        }
        sb_bytes(sb, "\n", 1U);
    }
    if (depth > 0) sb_indent(sb, depth);
    switch (n->kind) {
        case YNODE_VAR_DECL:
        case YNODE_CONST_DECL:
            sb_str(sb, (n->kind == YNODE_CONST_DECL) ? "const " : "var ");
            sb_span(sb, ast, n->name);
            if (n->type_name.length > 0) {
                sb_str(sb, ": ");
                sb_span(sb, ast, n->type_name);
            }
            if (n->child_count >= 1U) {
                sb_str(sb, " = ");
                fmt_ast_expr(sb, ast, ast->children[n->child_start]);
            }
            sb_bytes(sb, ";", 1U);
            break;
        case YNODE_IF:
            sb_str(sb, "if (");
            if (n->child_count >= 1U) fmt_ast_expr(sb, ast, ast->children[n->child_start]);
            sb_str(sb, ") ");
            if (n->child_count >= 2U) fmt_ast_block(sb, ast, ast->children[n->child_start + 1U], depth);
            if (n->child_count >= 3U) {
                u32 el = ast->children[n->child_start + 2U];
                sb_str(sb, " else ");
                if (el != YSCRIPT_AST_NONE && ast->nodes[el].kind == YNODE_IF) {
                    fmt_ast_stmt(sb, ast, el, depth, true);
                    return;
                }
                fmt_ast_block(sb, ast, el, depth);
            }
            break;
        case YNODE_WHILE:
            sb_str(sb, "while (");
            if (n->child_count >= 1U) fmt_ast_expr(sb, ast, ast->children[n->child_start]);
            sb_str(sb, ") ");
            if (n->child_count >= 2U) fmt_ast_block(sb, ast, ast->children[n->child_start + 1U], depth);
            break;
        case YNODE_FOR:
            sb_str(sb, "for (");
            if (n->child_count >= 4U) {
                fmt_ast_inline_stmt(sb, ast, ast->children[n->child_start]);
                sb_str(sb, "; ");
                if (ast->children[n->child_start + 1U] != YSCRIPT_AST_NONE) fmt_ast_expr(sb, ast, ast->children[n->child_start + 1U]);
                sb_str(sb, "; ");
                fmt_ast_inline_stmt(sb, ast, ast->children[n->child_start + 2U]);
                sb_str(sb, ") ");
                fmt_ast_block(sb, ast, ast->children[n->child_start + 3U], depth);
            }
            break;
        case YNODE_BLOCK:
            fmt_ast_block(sb, ast, node_idx, depth);
            break;
        case YNODE_RETURN:
            sb_str(sb, "return");
            if (n->child_count >= 1U) {
                sb_bytes(sb, " ", 1U);
                fmt_ast_expr(sb, ast, ast->children[n->child_start]);
            }
            sb_bytes(sb, ";", 1U);
            break;
        case YNODE_BREAK:
            sb_str(sb, "break;");
            break;
        case YNODE_CONTINUE:
            sb_str(sb, "continue;");
            break;
        case YNODE_ASSIGN:
            if (n->child_count >= 2U) {
                fmt_ast_expr(sb, ast, ast->children[n->child_start]);
                sb_bytes(sb, " ", 1U);
                sb_str(sb, ys_op_str(n->op));
                sb_bytes(sb, " ", 1U);
                fmt_ast_expr(sb, ast, ast->children[n->child_start + 1U]);
            }
            sb_bytes(sb, ";", 1U);
            break;
        case YNODE_EXPR_STMT:
            if (n->child_count >= 1U) fmt_ast_expr(sb, ast, ast->children[n->child_start]);
            sb_bytes(sb, ";", 1U);
            break;
        case YNODE_STMT_ERROR:
            sb_span(sb, ast, n->raw);
            break;
        default:
            break;
    }
    if (depth > 0) {
        if (n->trailing_comment != YSCRIPT_AST_NONE && n->trailing_comment < ast->trivia_count) {
            sb_bytes(sb, "  ", 2U);
            sb_span(sb, ast, ast->trivia[n->trailing_comment].span);
        }
        sb_bytes(sb, "\n", 1U);
    }
}

// Formats a statement for storage in a YSGRAPH_NODE_CODE node (no outer leading trivia/trailing comment/final newline).
static char* ast_stmt_to_code_string(const YSCRIPT_AST* ast, const ALLOCATOR* alloc, u32 node_idx) {
    STR_BUF sb;
    sb_init(&sb, alloc);
    const YSCRIPT_NODE* n = &ast->nodes[node_idx];
    switch (n->kind) {
        case YNODE_VAR_DECL:
        case YNODE_CONST_DECL:
            sb_str(&sb, (n->kind == YNODE_CONST_DECL) ? "const " : "var ");
            sb_span(&sb, ast, n->name);
            if (n->type_name.length > 0) { sb_str(&sb, ": "); sb_span(&sb, ast, n->type_name); }
            if (n->child_count >= 1U) { sb_str(&sb, " = "); fmt_ast_expr(&sb, ast, ast->children[n->child_start]); }
            sb_bytes(&sb, ";", 1U);
            break;
        case YNODE_IF:
        case YNODE_WHILE:
        case YNODE_FOR:
        case YNODE_BLOCK:
            fmt_ast_stmt(&sb, ast, node_idx, 0, true);
            break;
        case YNODE_RETURN:
            sb_str(&sb, "return");
            if (n->child_count >= 1U) { sb_bytes(&sb, " ", 1U); fmt_ast_expr(&sb, ast, ast->children[n->child_start]); }
            sb_bytes(&sb, ";", 1U);
            break;
        case YNODE_BREAK:
            sb_str(&sb, "break;");
            break;
        case YNODE_CONTINUE:
            sb_str(&sb, "continue;");
            break;
        case YNODE_ASSIGN:
            if (n->child_count >= 2U) {
                fmt_ast_expr(&sb, ast, ast->children[n->child_start]);
                sb_bytes(&sb, " ", 1U);
                sb_str(&sb, ys_op_str(n->op));
                sb_bytes(&sb, " ", 1U);
                fmt_ast_expr(&sb, ast, ast->children[n->child_start + 1U]);
            }
            sb_bytes(&sb, ";", 1U);
            break;
        case YNODE_EXPR_STMT:
            if (n->child_count >= 1U) fmt_ast_expr(&sb, ast, ast->children[n->child_start]);
            sb_bytes(&sb, ";", 1U);
            break;
        case YNODE_STMT_ERROR:
            sb_span(&sb, ast, n->raw);
            break;
        default:
            break;
    }
    if (!sb.data) {
        sb_destroy(&sb);
        return ys_strdup(alloc, "");
    }
    return sb.data;
}

static char* ast_attrs_to_string(const YSCRIPT_AST* ast, const ALLOCATOR* alloc, const YSCRIPT_NODE* n) {
    if (n->attr_count == 0) return 0;
    STR_BUF sb;
    sb_init(&sb, alloc);
    for (u32 a = 0; a < n->attr_count; ++a) {
        const YSCRIPT_ATTR* attr = &ast->attrs[n->attr_start + a];
        sb_bytes(&sb, "@", 1U);
        sb_span(&sb, ast, attr->name);
        if (attr->arg_count > 0) {
            sb_bytes(&sb, "(", 1U);
            for (u32 k = 0; k < attr->arg_count; ++k) {
                if (k > 0) sb_bytes(&sb, ", ", 2U);
                fmt_ast_expr(&sb, ast, ast->children[attr->arg_start + k]);
            }
            sb_bytes(&sb, ")", 1U);
        }
        if (a + 1U < n->attr_count) sb_bytes(&sb, "\n", 1U);
    }
    return sb.data;
}

static void extract_trivia_and_layout(
    const YSCRIPT_AST* ast,
    const ALLOCATOR* alloc,
    u32 start,
    u32 count,
    YSGRAPH_TRIVIA_LINE** out_lines,
    u32* out_count,
    PARSED_LAYOUT* out_layout) {
    if (out_layout) memset(out_layout, 0, sizeof(*out_layout));
    *out_lines = 0;
    *out_count = 0;
    if (start == YSCRIPT_AST_NONE || count == 0) return;

    YSGRAPH_TRIVIA_LINE* lines = allocator_allocate(alloc, (u64)count * sizeof(YSGRAPH_TRIVIA_LINE), _Alignof(YSGRAPH_TRIVIA_LINE), MEMORY_TAG_GAME);
    if (!lines) return;
    u32 out_n = 0;
    for (u32 i = 0; i < count; ++i) {
        const YSCRIPT_TRIVIA* tr = &ast->trivia[start + i];
        if (tr->kind == YSCRIPT_TRIVIA_BLANK) {
            lines[out_n++] = (YSGRAPH_TRIVIA_LINE){.is_blank = true, .text = 0};
        } else {
            const char* text = ast->source + tr->span.offset;
            PARSED_LAYOUT parsed;
            if (out_layout && parse_canonical_layout_comment(text, tr->span.length, &parsed)) {
                *out_layout = parsed;
                continue;
            }
            lines[out_n++] = (YSGRAPH_TRIVIA_LINE){.is_blank = false, .text = ys_strdup_n(alloc, text, tr->span.length)};
        }
    }
    if (out_n == 0) {
        allocator_free(alloc, lines, (u64)count * sizeof(YSGRAPH_TRIVIA_LINE));
        return;
    }
    if (out_n < count) {
        YSGRAPH_TRIVIA_LINE* shrunk = allocator_reallocate(alloc, lines, (u64)count * sizeof(YSGRAPH_TRIVIA_LINE), (u64)out_n * sizeof(YSGRAPH_TRIVIA_LINE), _Alignof(YSGRAPH_TRIVIA_LINE), MEMORY_TAG_GAME);
        if (shrunk) lines = shrunk;
    }
    *out_lines = lines;
    *out_count = out_n;
}

static char* copy_trailing_comment(const YSCRIPT_AST* ast, const ALLOCATOR* alloc, const YSCRIPT_NODE* n) {
    if (n->trailing_comment == YSCRIPT_AST_NONE || n->trailing_comment >= ast->trivia_count) return 0;
    YSCRIPT_SPAN sp = ast->trivia[n->trailing_comment].span;
    return ys_strdup_n(alloc, ast->source + sp.offset, sp.length);
}

// ---- AST -> Graph builder ----

typedef struct BUILD_CTX {
    const YSCRIPT_AST* ast;
    YSCRIPT_GRAPH* g;
    const PARSED_LAYOUT* stmt_layout;
    u32 sub_counter;
} BUILD_CTX;

static void apply_sub_layout(BUILD_CTX* ctx, u32 node_id) {
    YSGRAPH_NODE* n = node_get_mut(ctx->g, node_id);
    if (!n) return;
    u32 idx = ctx->sub_counter++;
    if (!ctx->stmt_layout) return;
    for (u32 i = 0; i < ctx->stmt_layout->sub_count; ++i) {
        if (ctx->stmt_layout->subs[i].valid && ctx->stmt_layout->subs[i].idx == idx) {
            n->pos = ctx->stmt_layout->subs[i].pos;
            n->has_explicit_layout = true;
            return;
        }
    }
}

static b8 is_leaf_expr(const YSCRIPT_AST* ast, u32 expr_idx) {
    if (expr_idx == YSCRIPT_AST_NONE || expr_idx >= ast->node_count) return true;
    E_YSCRIPT_NODE_KIND k = ast->nodes[expr_idx].kind;
    return k == YNODE_LIT_INT || k == YNODE_LIT_FLOAT || k == YNODE_LIT_BOOL ||
           k == YNODE_LIT_STRING || k == YNODE_IDENT;
}

// Lowers an expression AST node into either an inline default string (*out_inline != NULL)
// or a graph data node (*out_node_id != YSGRAPH_NONE).
static void build_expr_input(BUILD_CTX* ctx, u32 expr_idx, u32 owner_node_id, u32 input_pin_idx) {
    YSCRIPT_GRAPH* g = ctx->g;
    const YSCRIPT_AST* ast = ctx->ast;
    if (expr_idx == YSCRIPT_AST_NONE || expr_idx >= ast->node_count) return;

    if (is_leaf_expr(ast, expr_idx)) {
        char* text = ast_expr_to_string(ast, &g->allocator, expr_idx);
        YSGRAPH_NODE* owner = node_get_mut(g, owner_node_id);
        if (owner && input_pin_idx < owner->input_count) {
            ys_strfree(&g->allocator, &owner->inputs[input_pin_idx].default_expr);
            owner->inputs[input_pin_idx].default_expr = text;
        } else {
            ys_strfree(&g->allocator, &text);
        }
        return;
    }

    // Unwrap YNODE_GROUP when inner is a structured node; keep raw Expression for grouped leaves.
    u32 inner = expr_idx;
    u8 groups = 0;
    while (inner != YSCRIPT_AST_NONE && ast->nodes[inner].kind == YNODE_GROUP && ast->nodes[inner].child_count == 1U) {
        inner = ast->children[ast->nodes[inner].child_start];
        ++groups;
    }

    const YSCRIPT_NODE* n = &ast->nodes[inner];
    u32 child_id = YSGRAPH_NONE;

    if (n->kind == YNODE_BINARY && n->child_count >= 2U) {
        YSGRAPH_NODE* dn = graph_push_node(g, YSGRAPH_NODE_MATH);
        if (!dn) return;
        child_id = dn->id;
        dn->op = n->op;
        dn->group_depth = groups;
        dn->source_line = n->span.line;
        snprintf(dn->title, sizeof(dn->title), "%s", ys_op_str(n->op));
        snprintf(dn->name, sizeof(dn->name), "%s", ys_op_str(n->op));
        E_YSGRAPH_SOCKET_TYPE out_t = (n->op >= YSGRAPH_OP_EQ && n->op <= YSGRAPH_OP_OR) ? YSGRAPH_SOCK_BOOL : YSGRAPH_SOCK_ANY;
        node_add_pin(&g->allocator, dn, false, "A", YSGRAPH_SOCK_ANY, "");
        node_add_pin(&g->allocator, dn, false, "B", YSGRAPH_SOCK_ANY, "");
        node_add_pin(&g->allocator, dn, true, "Result", out_t, 0);
        apply_sub_layout(ctx, child_id);
        build_expr_input(ctx, ast->children[n->child_start], child_id, 0);
        build_expr_input(ctx, ast->children[n->child_start + 1U], child_id, 1U);
    } else if (n->kind == YNODE_UNARY && n->child_count >= 1U) {
        YSGRAPH_NODE* dn = graph_push_node(g, YSGRAPH_NODE_MATH);
        if (!dn) return;
        child_id = dn->id;
        dn->op = n->op;
        dn->group_depth = groups;
        dn->source_line = n->span.line;
        snprintf(dn->title, sizeof(dn->title), "%s", ys_op_str(n->op));
        snprintf(dn->name, sizeof(dn->name), "%s", ys_op_str(n->op));
        E_YSGRAPH_SOCKET_TYPE out_t = (n->op == YSGRAPH_OP_NOT) ? YSGRAPH_SOCK_BOOL : YSGRAPH_SOCK_ANY;
        node_add_pin(&g->allocator, dn, false, "A", YSGRAPH_SOCK_ANY, "");
        node_add_pin(&g->allocator, dn, true, "Result", out_t, 0);
        apply_sub_layout(ctx, child_id);
        build_expr_input(ctx, ast->children[n->child_start], child_id, 0);
    } else if (n->kind == YNODE_CALL && n->child_count >= 1U &&
               ast->nodes[ast->children[n->child_start]].kind == YNODE_IDENT &&
               (n->child_count - 1U) <= YSGRAPH_MAX_PINS) {
        char callee[YSGRAPH_NAME_MAX];
        ys_copy_span_z(ast, ast->nodes[ast->children[n->child_start]].name, callee, sizeof(callee));
        const u32 argc = n->child_count - 1U;
        if (is_vec_ctor_name(callee) && argc <= 4U) {
            YSGRAPH_NODE* dn = graph_push_node(g, YSGRAPH_NODE_MAKE_VEC);
            if (!dn) return;
            child_id = dn->id;
            dn->group_depth = groups;
            dn->source_line = n->span.line;
            snprintf(dn->name, sizeof(dn->name), "%s", callee);
            snprintf(dn->type_name, sizeof(dn->type_name), "%s", callee);
            snprintf(dn->title, sizeof(dn->title), "%s", callee);
            for (u32 a = 0; a < argc; ++a) {
                node_add_pin(&g->allocator, dn, false, vec_comp_label(callee, a), YSGRAPH_SOCK_FLOAT, "0.0");
            }
            node_add_pin(&g->allocator, dn, true, "Value", strcmp(callee, "Color") == 0 ? YSGRAPH_SOCK_COLOR : YSGRAPH_SOCK_VEC, 0);
            apply_sub_layout(ctx, child_id);
            for (u32 a = 0; a < argc; ++a) {
                build_expr_input(ctx, ast->children[n->child_start + 1U + a], child_id, a);
            }
        } else {
            const KNOWN_CALL* kc = find_known_call(callee);
            YSGRAPH_NODE* dn = graph_push_node(g, YSGRAPH_NODE_PURE_CALL);
            if (!dn) return;
            child_id = dn->id;
            dn->group_depth = groups;
            dn->source_line = n->span.line;
            snprintf(dn->name, sizeof(dn->name), "%s", callee);
            snprintf(dn->title, sizeof(dn->title), "%s", kc ? kc->title : callee);
            for (u32 a = 0; a < argc; ++a) {
                char pname[YSGRAPH_PIN_MAX];
                E_YSGRAPH_SOCKET_TYPE pt = YSGRAPH_SOCK_ANY;
                if (kc && a < kc->arg_count) {
                    snprintf(pname, sizeof(pname), "%s", kc->args[a].name);
                    pt = kc->args[a].type;
                } else {
                    snprintf(pname, sizeof(pname), "Arg %u", a);
                }
                node_add_pin(&g->allocator, dn, false, pname, pt, "");
            }
            node_add_pin(&g->allocator, dn, true, "Result", kc ? kc->ret_type : YSGRAPH_SOCK_ANY, 0);
            apply_sub_layout(ctx, child_id);
            for (u32 a = 0; a < argc; ++a) {
                build_expr_input(ctx, ast->children[n->child_start + 1U + a], child_id, a);
            }
        }
    } else {
        // Lossless Expression fallback node (Array literals, indexing, fields, errors, grouped leaves, etc.).
        YSGRAPH_NODE* dn = graph_push_node(g, YSGRAPH_NODE_EXPR);
        if (!dn) return;
        child_id = dn->id;
        dn->source_line = ast->nodes[expr_idx].span.line;
        snprintf(dn->title, sizeof(dn->title), "%s", n->kind == YNODE_EXPR_ERROR ? "Expr (Error)" : "Expression");
        dn->raw_code = ast_expr_to_string(ast, &g->allocator, expr_idx);
        node_add_pin(&g->allocator, dn, true, "Value", YSGRAPH_SOCK_ANY, 0);
        apply_sub_layout(ctx, child_id);
    }

    if (child_id != YSGRAPH_NONE) {
        (void)graph_push_link_raw(g, child_id, 0, owner_node_id, input_pin_idx, false);
    }
}

static u32 build_stmt_list(YSCRIPT_GRAPH* g, const YSCRIPT_AST* ast, u32 blk_idx, u32 prev_node_id, u32 prev_flow_pin);

static u32 build_stmt_node(YSCRIPT_GRAPH* g, const YSCRIPT_AST* ast, u32 stmt_idx, u32 prev_node_id, u32 prev_flow_pin, b8 is_else_if) {
    if (stmt_idx == YSCRIPT_AST_NONE || stmt_idx >= ast->node_count) return YSGRAPH_NONE;
    const YSCRIPT_NODE* n = &ast->nodes[stmt_idx];

    YSGRAPH_TRIVIA_LINE* lead = 0;
    u32 lead_count = 0;
    PARSED_LAYOUT layout;
    if (!is_else_if) {
        extract_trivia_and_layout(ast, &g->allocator, n->leading_trivia_start, n->leading_trivia_count, &lead, &lead_count, &layout);
    } else {
        memset(&layout, 0, sizeof(layout));
    }

    BUILD_CTX ctx = {.ast = ast, .g = g, .stmt_layout = layout.has_pos ? &layout : 0, .sub_counter = 0};
    u32 node_id = YSGRAPH_NONE;

    if (n->attr_count > 0 && n->kind != YNODE_FUNC_DECL) {
        // Preserve attributed statements verbatim as Code nodes.
        YSGRAPH_NODE* cn = graph_push_node(g, YSGRAPH_NODE_CODE);
        if (!cn) return YSGRAPH_NONE;
        node_id = cn->id;
        snprintf(cn->title, sizeof(cn->title), "Code");
        cn->raw_code = ast_stmt_to_code_string(ast, &g->allocator, stmt_idx);
        cn->attrs_text = ast_attrs_to_string(ast, &g->allocator, n);
        node_add_pin(&g->allocator, cn, false, "In", YSGRAPH_SOCK_FLOW, 0);
        node_add_pin(&g->allocator, cn, true, "Out", YSGRAPH_SOCK_FLOW, 0);
    } else if (n->kind == YNODE_IF && n->child_count >= 2U) {
        YSGRAPH_NODE* bn = graph_push_node(g, YSGRAPH_NODE_BRANCH);
        if (!bn) return YSGRAPH_NONE;
        node_id = bn->id;
        snprintf(bn->title, sizeof(bn->title), "%s", is_else_if ? "Else If" : "If / Branch");
        node_add_pin(&g->allocator, bn, false, "In", YSGRAPH_SOCK_FLOW, 0);
        node_add_pin(&g->allocator, bn, false, "Condition", YSGRAPH_SOCK_BOOL, "true");
        node_add_pin(&g->allocator, bn, true, "True", YSGRAPH_SOCK_FLOW, 0);
        node_add_pin(&g->allocator, bn, true, "False", YSGRAPH_SOCK_FLOW, 0);
        node_add_pin(&g->allocator, bn, true, "Next", YSGRAPH_SOCK_FLOW, 0);
        if (layout.has_pos) { bn->pos = layout.pos; bn->has_explicit_layout = true; bn->collapsed = layout.collapsed; }
        bn->source_line = n->span.line;
        bn->leading_trivia = lead; bn->leading_trivia_count = lead_count;
        bn->trailing_comment = copy_trailing_comment(ast, &g->allocator, n);
        lead = 0; lead_count = 0;

        u32 then_blk = ast->children[n->child_start + 1U];
        if (then_blk != YSCRIPT_AST_NONE) {
            extract_trivia_and_layout(ast, &g->allocator, ast->nodes[then_blk].end_trivia_start, ast->nodes[then_blk].end_trivia_count,
                                      &node_get_mut(g, node_id)->end_trivia, &node_get_mut(g, node_id)->end_trivia_count, 0);
        }
        build_expr_input(&ctx, ast->children[n->child_start], node_id, 1U);
        if (prev_node_id != YSGRAPH_NONE) (void)graph_push_link_raw(g, prev_node_id, prev_flow_pin, node_id, 0, true);
        (void)build_stmt_list(g, ast, then_blk, node_id, 0);

        if (n->child_count >= 3U) {
            u32 el = ast->children[n->child_start + 2U];
            if (el != YSCRIPT_AST_NONE && ast->nodes[el].kind == YNODE_IF) {
                node_get_mut(g, node_id)->else_is_if = true;
                (void)build_stmt_node(g, ast, el, node_id, 1U, true);
            } else if (el != YSCRIPT_AST_NONE) {
                node_get_mut(g, node_id)->has_else_block = true;
                extract_trivia_and_layout(ast, &g->allocator, ast->nodes[el].end_trivia_start, ast->nodes[el].end_trivia_count,
                                          &node_get_mut(g, node_id)->else_end_trivia, &node_get_mut(g, node_id)->else_end_trivia_count, 0);
                (void)build_stmt_list(g, ast, el, node_id, 1U);
            }
        }
        return node_id;
    } else if (n->kind == YNODE_WHILE && n->child_count >= 2U) {
        YSGRAPH_NODE* wn = graph_push_node(g, YSGRAPH_NODE_WHILE);
        if (!wn) return YSGRAPH_NONE;
        node_id = wn->id;
        snprintf(wn->title, sizeof(wn->title), "While");
        node_add_pin(&g->allocator, wn, false, "In", YSGRAPH_SOCK_FLOW, 0);
        node_add_pin(&g->allocator, wn, false, "Condition", YSGRAPH_SOCK_BOOL, "false");
        node_add_pin(&g->allocator, wn, true, "Body", YSGRAPH_SOCK_FLOW, 0);
        node_add_pin(&g->allocator, wn, true, "Next", YSGRAPH_SOCK_FLOW, 0);
        if (layout.has_pos) { wn->pos = layout.pos; wn->has_explicit_layout = true; wn->collapsed = layout.collapsed; }
        wn->source_line = n->span.line;
        wn->leading_trivia = lead; wn->leading_trivia_count = lead_count;
        wn->trailing_comment = copy_trailing_comment(ast, &g->allocator, n);
        lead = 0; lead_count = 0;

        u32 body_blk = ast->children[n->child_start + 1U];
        if (body_blk != YSCRIPT_AST_NONE) {
            extract_trivia_and_layout(ast, &g->allocator, ast->nodes[body_blk].end_trivia_start, ast->nodes[body_blk].end_trivia_count,
                                      &node_get_mut(g, node_id)->end_trivia, &node_get_mut(g, node_id)->end_trivia_count, 0);
        }
        build_expr_input(&ctx, ast->children[n->child_start], node_id, 1U);
        if (prev_node_id != YSGRAPH_NONE) (void)graph_push_link_raw(g, prev_node_id, prev_flow_pin, node_id, 0, true);
        (void)build_stmt_list(g, ast, body_blk, node_id, 0);
        return node_id;
    } else if (n->kind == YNODE_RETURN) {
        YSGRAPH_NODE* rn = graph_push_node(g, YSGRAPH_NODE_RETURN);
        if (!rn) return YSGRAPH_NONE;
        node_id = rn->id;
        snprintf(rn->title, sizeof(rn->title), "Return");
        rn->has_init = (n->child_count >= 1U);
        node_add_pin(&g->allocator, rn, false, "In", YSGRAPH_SOCK_FLOW, 0);
        node_add_pin(&g->allocator, rn, false, "Value", YSGRAPH_SOCK_ANY, "");
        node_add_pin(&g->allocator, rn, true, "Out", YSGRAPH_SOCK_FLOW, 0);
        if (layout.has_pos) { rn->pos = layout.pos; rn->has_explicit_layout = true; rn->collapsed = layout.collapsed; }
        rn->source_line = n->span.line;
        rn->leading_trivia = lead; rn->leading_trivia_count = lead_count;
        rn->trailing_comment = copy_trailing_comment(ast, &g->allocator, n);
        lead = 0; lead_count = 0;
        if (n->child_count >= 1U) build_expr_input(&ctx, ast->children[n->child_start], node_id, 1U);
        if (prev_node_id != YSGRAPH_NONE) (void)graph_push_link_raw(g, prev_node_id, prev_flow_pin, node_id, 0, true);
        return node_id;
    } else if ((n->kind == YNODE_VAR_DECL || n->kind == YNODE_CONST_DECL)) {
        YSGRAPH_NODE* ln = graph_push_node(g, YSGRAPH_NODE_LOCAL_VAR);
        if (!ln) return YSGRAPH_NONE;
        node_id = ln->id;
        ln->is_const = (n->kind == YNODE_CONST_DECL);
        ln->has_init = (n->child_count >= 1U);
        ys_copy_span_z(ast, n->name, ln->name, sizeof(ln->name));
        ys_copy_span_z(ast, n->type_name, ln->type_name, sizeof(ln->type_name));
        snprintf(ln->title, sizeof(ln->title), "%s %s", ln->is_const ? "Const" : "Local", ln->name);
        node_add_pin(&g->allocator, ln, false, "In", YSGRAPH_SOCK_FLOW, 0);
        node_add_pin(&g->allocator, ln, false, "Value", sock_from_type_name(ln->type_name), "");
        node_add_pin(&g->allocator, ln, true, "Out", YSGRAPH_SOCK_FLOW, 0);
        if (layout.has_pos) { ln->pos = layout.pos; ln->has_explicit_layout = true; ln->collapsed = layout.collapsed; }
        ln->source_line = n->span.line;
        ln->leading_trivia = lead; ln->leading_trivia_count = lead_count;
        ln->trailing_comment = copy_trailing_comment(ast, &g->allocator, n);
        lead = 0; lead_count = 0;
        if (n->child_count >= 1U) build_expr_input(&ctx, ast->children[n->child_start], node_id, 1U);
        if (prev_node_id != YSGRAPH_NONE) (void)graph_push_link_raw(g, prev_node_id, prev_flow_pin, node_id, 0, true);
        return node_id;
    } else if (n->kind == YNODE_ASSIGN && n->child_count >= 2U &&
               ast->nodes[ast->children[n->child_start]].kind == YNODE_IDENT) {
        YSGRAPH_NODE* sn = graph_push_node(g, YSGRAPH_NODE_SET_VAR);
        if (!sn) return YSGRAPH_NONE;
        node_id = sn->id;
        sn->op = n->op;
        ys_copy_span_z(ast, ast->nodes[ast->children[n->child_start]].name, sn->name, sizeof(sn->name));
        snprintf(sn->title, sizeof(sn->title), "Set %s %s", sn->name, ys_op_str(n->op));
        node_add_pin(&g->allocator, sn, false, "In", YSGRAPH_SOCK_FLOW, 0);
        node_add_pin(&g->allocator, sn, false, "Value", YSGRAPH_SOCK_ANY, "");
        node_add_pin(&g->allocator, sn, true, "Out", YSGRAPH_SOCK_FLOW, 0);
        if (layout.has_pos) { sn->pos = layout.pos; sn->has_explicit_layout = true; sn->collapsed = layout.collapsed; }
        sn->source_line = n->span.line;
        sn->leading_trivia = lead; sn->leading_trivia_count = lead_count;
        sn->trailing_comment = copy_trailing_comment(ast, &g->allocator, n);
        lead = 0; lead_count = 0;
        build_expr_input(&ctx, ast->children[n->child_start + 1U], node_id, 1U);
        if (prev_node_id != YSGRAPH_NONE) (void)graph_push_link_raw(g, prev_node_id, prev_flow_pin, node_id, 0, true);
        return node_id;
    } else if (n->kind == YNODE_EXPR_STMT && n->child_count >= 1U &&
               ast->nodes[ast->children[n->child_start]].kind == YNODE_CALL) {
        const YSCRIPT_NODE* call = &ast->nodes[ast->children[n->child_start]];
        if (call->child_count >= 1U && ast->nodes[ast->children[call->child_start]].kind == YNODE_IDENT &&
            (call->child_count - 1U) < YSGRAPH_MAX_PINS) {
            char callee[YSGRAPH_NAME_MAX];
            ys_copy_span_z(ast, ast->nodes[ast->children[call->child_start]].name, callee, sizeof(callee));
            const KNOWN_CALL* kc = find_known_call(callee);
            YSGRAPH_NODE* cn = graph_push_node(g, YSGRAPH_NODE_CALL);
            if (!cn) return YSGRAPH_NONE;
            node_id = cn->id;
            snprintf(cn->name, sizeof(cn->name), "%s", callee);
            snprintf(cn->title, sizeof(cn->title), "%s", kc ? kc->title : callee);
            node_add_pin(&g->allocator, cn, false, "In", YSGRAPH_SOCK_FLOW, 0);
            const u32 argc = call->child_count - 1U;
            for (u32 a = 0; a < argc; ++a) {
                char pname[YSGRAPH_PIN_MAX];
                E_YSGRAPH_SOCKET_TYPE pt = YSGRAPH_SOCK_ANY;
                if (kc && a < kc->arg_count) {
                    snprintf(pname, sizeof(pname), "%s", kc->args[a].name);
                    pt = kc->args[a].type;
                } else {
                    snprintf(pname, sizeof(pname), "Arg %u", a);
                }
                node_add_pin(&g->allocator, cn, false, pname, pt, "");
            }
            node_add_pin(&g->allocator, cn, true, "Out", YSGRAPH_SOCK_FLOW, 0);
            if (layout.has_pos) { cn->pos = layout.pos; cn->has_explicit_layout = true; cn->collapsed = layout.collapsed; }
            cn->source_line = n->span.line;
            cn->leading_trivia = lead; cn->leading_trivia_count = lead_count;
            cn->trailing_comment = copy_trailing_comment(ast, &g->allocator, n);
            lead = 0; lead_count = 0;
            for (u32 a = 0; a < argc; ++a) {
                build_expr_input(&ctx, ast->children[call->child_start + 1U + a], node_id, a + 1U);
            }
            if (prev_node_id != YSGRAPH_NONE) (void)graph_push_link_raw(g, prev_node_id, prev_flow_pin, node_id, 0, true);
            return node_id;
        }
    }

    // Lossless Code fallback node (for, break, continue, complex assigns, errors, etc.).
    YSGRAPH_NODE* cn = graph_push_node(g, YSGRAPH_NODE_CODE);
    if (!cn) {
        trivia_array_free(&g->allocator, &lead, &lead_count);
        return YSGRAPH_NONE;
    }
    node_id = cn->id;
    snprintf(cn->title, sizeof(cn->title), "%s", n->kind == YNODE_STMT_ERROR ? "Code (Error)" : (n->kind == YNODE_FOR ? "Code (For)" : "Code"));
    cn->raw_code = ast_stmt_to_code_string(ast, &g->allocator, stmt_idx);
    node_add_pin(&g->allocator, cn, false, "In", YSGRAPH_SOCK_FLOW, 0);
    node_add_pin(&g->allocator, cn, true, "Out", YSGRAPH_SOCK_FLOW, 0);
    if (layout.has_pos) { cn->pos = layout.pos; cn->has_explicit_layout = true; cn->collapsed = layout.collapsed; }
    cn->source_line = n->span.line;
    cn->leading_trivia = lead; cn->leading_trivia_count = lead_count;
    cn->trailing_comment = copy_trailing_comment(ast, &g->allocator, n);
    if (prev_node_id != YSGRAPH_NONE) (void)graph_push_link_raw(g, prev_node_id, prev_flow_pin, node_id, 0, true);
    return node_id;
}

static u32 default_next_flow_pin(const YSGRAPH_NODE* n) {
    if (!n) return 0;
    if (n->kind == YSGRAPH_NODE_BRANCH) return 2U;  // "Next"
    if (n->kind == YSGRAPH_NODE_WHILE) return 1U;   // "Next"
    return 0;  // "Out" / Event "Out"
}

static u32 build_stmt_list(YSCRIPT_GRAPH* g, const YSCRIPT_AST* ast, u32 blk_idx, u32 prev_node_id, u32 prev_flow_pin) {
    if (blk_idx == YSCRIPT_AST_NONE || blk_idx >= ast->node_count) return prev_node_id;
    const YSCRIPT_NODE* blk = &ast->nodes[blk_idx];
    u32 cur_node = prev_node_id;
    u32 cur_pin = prev_flow_pin;
    for (u32 i = 0; i < blk->child_count; ++i) {
        u32 next_id = build_stmt_node(g, ast, ast->children[blk->child_start + i], cur_node, cur_pin, false);
        if (next_id != YSGRAPH_NONE) {
            cur_node = next_id;
            cur_pin = default_next_flow_pin(node_get_const(g, cur_node));
        }
    }
    return cur_node;
}

static void build_func_decl(YSCRIPT_GRAPH* g, const YSCRIPT_AST* ast, u32 fn_idx) {
    const YSCRIPT_NODE* fn = &ast->nodes[fn_idx];
    YSGRAPH_TRIVIA_LINE* lead = 0;
    u32 lead_count = 0;
    PARSED_LAYOUT layout;
    extract_trivia_and_layout(ast, &g->allocator, fn->leading_trivia_start, fn->leading_trivia_count, &lead, &lead_count, &layout);

    YSGRAPH_NODE* en = graph_push_node(g, YSGRAPH_NODE_EVENT);
    if (!en) {
        trivia_array_free(&g->allocator, &lead, &lead_count);
        return;
    }
    u32 event_id = en->id;
    ys_copy_span_z(ast, fn->name, en->name, sizeof(en->name));
    ys_copy_span_z(ast, fn->type_name, en->type_name, sizeof(en->type_name));
    snprintf(en->title, sizeof(en->title), "%s", en->name);
    en->source_line = fn->span.line;
    en->leading_trivia = lead; en->leading_trivia_count = lead_count;
    en->trailing_comment = copy_trailing_comment(ast, &g->allocator, fn);
    en->attrs_text = ast_attrs_to_string(ast, &g->allocator, fn);
    if (layout.has_pos) { en->pos = layout.pos; en->has_explicit_layout = true; en->collapsed = layout.collapsed; }

    node_add_pin(&g->allocator, en, true, "Out", YSGRAPH_SOCK_FLOW, 0);
    for (u32 i = 0; i + 1U < fn->child_count && en->param_count < YSGRAPH_MAX_PARAMS; ++i) {
        const YSCRIPT_NODE* pr = &ast->nodes[ast->children[fn->child_start + i]];
        u32 pi = en->param_count++;
        ys_copy_span_z(ast, pr->name, en->param_names[pi], sizeof(en->param_names[pi]));
        ys_copy_span_z(ast, pr->type_name, en->param_types[pi], sizeof(en->param_types[pi]));
        node_add_pin(&g->allocator, en, true, en->param_names[pi], sock_from_type_name(en->param_types[pi]), 0);
    }

    if (fn->child_count >= 1U) {
        u32 body = ast->children[fn->child_start + fn->child_count - 1U];
        extract_trivia_and_layout(ast, &g->allocator, ast->nodes[body].end_trivia_start, ast->nodes[body].end_trivia_count,
                                  &node_get_mut(g, event_id)->end_trivia, &node_get_mut(g, event_id)->end_trivia_count, 0);
        (void)build_stmt_list(g, ast, body, event_id, 0);
    }
    (void)graph_push_top_item(g, false, event_id);
}

static void populate_graph_from_ast(YSCRIPT_GRAPH* g, const YSCRIPT_AST* ast) {
    if (!ast || ast->root == YSCRIPT_AST_NONE) return;
    const YSCRIPT_NODE* root = &ast->nodes[ast->root];
    for (u32 i = 0; i < ast->diagnostic_count; ++i) {
        if (ys_grow(&g->allocator, (void**)&g->diagnostics, &g->diagnostic_cap, sizeof(YSGRAPH_DIAG), _Alignof(YSGRAPH_DIAG), g->diagnostic_count + 1U)) {
            YSGRAPH_DIAG* d = &g->diagnostics[g->diagnostic_count++];
            d->line = ast->diagnostics[i].span.line;
            d->column = ast->diagnostics[i].span.column;
            snprintf(d->message, sizeof(d->message), "%s", ast->diagnostics[i].message);
        }
        g->has_errors = true;
    }

    for (u32 i = 0; i < root->child_count; ++i) {
        u32 st_idx = ast->children[root->child_start + i];
        const YSCRIPT_NODE* st = &ast->nodes[st_idx];
        if (st->kind == YNODE_VAR_DECL || st->kind == YNODE_CONST_DECL) {
            YSGRAPH_VAR* v = graph_push_var(g);
            if (!v) continue;
            u32 var_idx = g->var_count - 1U;
            v->is_const = (st->kind == YNODE_CONST_DECL);
            v->has_init = (st->child_count >= 1U);
            ys_copy_span_z(ast, st->name, v->name, sizeof(v->name));
            ys_copy_span_z(ast, st->type_name, v->type_name, sizeof(v->type_name));
            if (st->child_count >= 1U) v->init_expr = ast_expr_to_string(ast, &g->allocator, ast->children[st->child_start]);
            v->attrs_text = ast_attrs_to_string(ast, &g->allocator, st);
            PARSED_LAYOUT layout;
            extract_trivia_and_layout(ast, &g->allocator, st->leading_trivia_start, st->leading_trivia_count,
                                      &v->leading_trivia, &v->leading_trivia_count, &layout);
            if (layout.has_pos) { v->pos = layout.pos; v->has_explicit_layout = true; }
            v->trailing_comment = copy_trailing_comment(ast, &g->allocator, st);
            v->source_line = st->span.line;
            (void)graph_push_top_item(g, true, var_idx);
        } else if (st->kind == YNODE_FUNC_DECL) {
            build_func_decl(g, ast, st_idx);
        } else {
            u32 nid = build_stmt_node(g, ast, st_idx, YSGRAPH_NONE, 0, false);
            if (nid != YSGRAPH_NONE) (void)graph_push_top_item(g, false, nid);
        }
    }

    extract_trivia_and_layout(ast, &g->allocator, root->end_trivia_start, root->end_trivia_count,
                              &g->eof_trivia, &g->eof_trivia_count, 0);
}

YSCRIPT_GRAPH* yscript_graph_from_source(const char* source, u64 length, const ALLOCATOR* alloc_opt) {
    ALLOCATOR alloc = alloc_opt ? *alloc_opt : allocator_heap(MEMORY_TAG_GAME);
    YSCRIPT_GRAPH* g = allocator_allocate(&alloc, sizeof(YSCRIPT_GRAPH), _Alignof(YSCRIPT_GRAPH), MEMORY_TAG_GAME);
    if (!g) return 0;
    memset(g, 0, sizeof(*g));
    g->allocator = alloc;
    g->next_node_id = 1U;

    YSCRIPT_AST* ast = yscript_parse(source ? source : "", length, &alloc);
    if (ast) {
        populate_graph_from_ast(g, ast);
        yscript_ast_destroy(ast);
    }
    yscript_graph_auto_layout(g, false);
    return g;
}

// ---- Link queries & cycle checks ----

static const YSGRAPH_LINK* find_link_to_input(const YSCRIPT_GRAPH* g, u32 node_id, u32 input_pin) {
    for (u32 i = 0; i < g->link_count; ++i) {
        if (g->links[i].to_node == node_id && g->links[i].to_pin == input_pin) return &g->links[i];
    }
    return 0;
}

static const YSGRAPH_LINK* find_link_from_output(const YSCRIPT_GRAPH* g, u32 node_id, u32 output_pin) {
    for (u32 i = 0; i < g->link_count; ++i) {
        if (g->links[i].from_node == node_id && g->links[i].from_pin == output_pin) return &g->links[i];
    }
    return 0;
}

static b8 node_reaches(const YSCRIPT_GRAPH* g, u32 start_id, u32 target_id, b8 flow_only) {
    if (start_id == target_id) return true;
    if (g->node_count == 0) return false;
    b8* visited = allocator_allocate(&g->allocator, g->node_count, 1, MEMORY_TAG_GAME);
    u32* stack = allocator_allocate(&g->allocator, (u64)g->node_count * sizeof(u32), _Alignof(u32), MEMORY_TAG_GAME);
    if (!visited || !stack) {
        allocator_free(&g->allocator, visited, g->node_count);
        allocator_free(&g->allocator, stack, (u64)g->node_count * sizeof(u32));
        return false;
    }
    memset(visited, 0, g->node_count);
    u32 sp = 0;
    stack[sp++] = start_id;
    b8 found = false;
    while (sp > 0) {
        u32 cur = stack[--sp];
        i32 cidx = yscript_graph_node_find(g, cur);
        if (cidx < 0 || visited[cidx]) continue;
        visited[cidx] = true;
        if (cur == target_id) { found = true; break; }
        for (u32 i = 0; i < g->link_count; ++i) {
            if (flow_only && !g->links[i].is_flow) continue;
            if (!flow_only && g->links[i].is_flow) continue;
            if (g->links[i].from_node == cur && sp < g->node_count) {
                stack[sp++] = g->links[i].to_node;
            }
        }
    }
    allocator_free(&g->allocator, visited, g->node_count);
    allocator_free(&g->allocator, stack, (u64)g->node_count * sizeof(u32));
    return found;
}

// ---- Deterministic Auto-Layout ----

typedef struct LAYOUT_CTX {
    YSCRIPT_GRAPH* g;
    b8* placed;
    b8 force_all;
} LAYOUT_CTX;

static f32 layout_data_inputs(LAYOUT_CTX* ctx, u32 node_id, f32 right_x, f32 base_y) {
    const YSGRAPH_NODE* n = node_get_const(ctx->g, node_id);
    if (!n) return base_y;
    f32 y = base_y;
    for (u32 i = 0; i < n->input_count; ++i) {
        if (n->inputs[i].type == YSGRAPH_SOCK_FLOW) continue;
        const YSGRAPH_LINK* lk = find_link_to_input(ctx->g, node_id, i);
        if (!lk) continue;
        i32 d_idx = yscript_graph_node_find(ctx->g, lk->from_node);
        if (d_idx < 0 || ctx->placed[d_idx]) continue;
        ctx->placed[d_idx] = true;
        YSGRAPH_NODE* dn = &ctx->g->nodes[d_idx];
        if (ctx->force_all || !dn->has_explicit_layout) {
            dn->pos = (Vector2){{{right_x - 260.0f, y}}};
        }
        y = layout_data_inputs(ctx, dn->id, right_x - 260.0f, y + 200.0f);
    }
    return y;
}

static f32 layout_flow_chain(LAYOUT_CTX* ctx, u32 node_id, f32 x, f32 y) {
    YSCRIPT_GRAPH* g = ctx->g;
    f32 cur_x = x;
    f32 cur_y = y;
    f32 max_y = y;
    u32 cur_id = node_id;
    while (cur_id != YSGRAPH_NONE) {
        i32 idx = yscript_graph_node_find(g, cur_id);
        if (idx < 0 || ctx->placed[idx]) break;
        ctx->placed[idx] = true;
        YSGRAPH_NODE* n = &g->nodes[idx];
        if (ctx->force_all || !n->has_explicit_layout) {
            n->pos = (Vector2){{{cur_x, cur_y}}};
        }
        f32 sub_end_y = layout_data_inputs(ctx, cur_id, n->pos.x, n->pos.y + 280.0f);
        if (sub_end_y > max_y) max_y = sub_end_y;

        if (n->kind == YSGRAPH_NODE_BRANCH) {
            const YSGRAPH_LINK* t_lk = find_link_from_output(g, cur_id, 0);
            const YSGRAPH_LINK* f_lk = find_link_from_output(g, cur_id, 1U);
            const YSGRAPH_LINK* n_lk = find_link_from_output(g, cur_id, 2U);
            f32 branch_y = cur_y;
            if (t_lk) branch_y = layout_flow_chain(ctx, t_lk->to_node, cur_x + 290.0f, branch_y);
            if (f_lk) branch_y = layout_flow_chain(ctx, f_lk->to_node, cur_x + 290.0f, branch_y + 240.0f);
            if (branch_y > max_y) max_y = branch_y;
            cur_id = n_lk ? n_lk->to_node : YSGRAPH_NONE;
            cur_x += 290.0f;
            if (branch_y > cur_y) cur_y = y;
        } else if (n->kind == YSGRAPH_NODE_WHILE) {
            const YSGRAPH_LINK* b_lk = find_link_from_output(g, cur_id, 0);
            const YSGRAPH_LINK* n_lk = find_link_from_output(g, cur_id, 1U);
            if (b_lk) {
                f32 body_y = layout_flow_chain(ctx, b_lk->to_node, cur_x + 290.0f, cur_y + 220.0f);
                if (body_y > max_y) max_y = body_y;
            }
            cur_id = n_lk ? n_lk->to_node : YSGRAPH_NONE;
            cur_x += 290.0f;
        } else {
            const YSGRAPH_LINK* next_lk = find_link_from_output(g, cur_id, default_next_flow_pin(n));
            cur_id = next_lk ? next_lk->to_node : YSGRAPH_NONE;
            cur_x += 290.0f;
        }
    }
    return max_y;
}

void yscript_graph_auto_layout(YSCRIPT_GRAPH* graph, b8 force_all) {
    if (!graph || graph->node_count == 0) return;
    b8* placed = allocator_allocate(&graph->allocator, graph->node_count, 1, MEMORY_TAG_GAME);
    if (!placed) return;
    memset(placed, 0, graph->node_count);

    LAYOUT_CTX ctx = {.g = graph, .placed = placed, .force_all = force_all};
    f32 row_y = 40.0f;

    // Layout top-level event/statement chains in source order.
    for (u32 i = 0; i < graph->top_item_count; ++i) {
        if (graph->top_items[i].is_var) continue;
        u32 nid = graph->top_items[i].index_or_node_id;
        i32 idx = yscript_graph_node_find(graph, nid);
        if (idx < 0 || placed[idx]) continue;
        f32 end_y = layout_flow_chain(&ctx, nid, 40.0f, row_y);
        row_y = end_y + 160.0f;
    }

    // Layout any disconnected / orphaned nodes cleanly in rows below.
    f32 orphan_x = 40.0f;
    for (u32 i = 0; i < graph->node_count; ++i) {
        if (placed[i]) continue;
        placed[i] = true;
        YSGRAPH_NODE* n = &graph->nodes[i];
        if (force_all || !n->has_explicit_layout) {
            n->pos = (Vector2){{{orphan_x, row_y}}};
            orphan_x += 230.0f;
            if (orphan_x > 960.0f) {
                orphan_x = 40.0f;
                row_y += 140.0f;
            }
        }
    }

    if (force_all) {
        for (u32 i = 0; i < graph->node_count; ++i) graph->nodes[i].has_explicit_layout = true;
    }

    allocator_free(&graph->allocator, placed, graph->node_count);
}

// ---- Graph -> Canonical `.yscript` emitter ----

static void emit_trivia(STR_BUF* sb, const YSGRAPH_TRIVIA_LINE* lines, u32 count, u32 depth, b8 skip_leading_blank) {
    if (!lines || count == 0) return;
    b8 prev_blank = skip_leading_blank;
    for (u32 i = 0; i < count; ++i) {
        if (lines[i].is_blank) {
            if (!prev_blank && sb->len > 0) {
                sb_bytes(sb, "\n", 1U);
                prev_blank = true;
            }
        } else if (lines[i].text) {
            sb_indent(sb, depth);
            sb_str(sb, lines[i].text);
            sb_bytes(sb, "\n", 1U);
            prev_blank = false;
        }
    }
}

static void emit_attrs(STR_BUF* sb, const char* attrs_text, u32 depth) {
    if (!attrs_text || !attrs_text[0]) return;
    const char* p = attrs_text;
    while (*p) {
        const char* nl = strchr(p, '\n');
        sb_indent(sb, depth);
        if (nl) {
            sb_bytes(sb, p, (u32)(nl - p));
            sb_bytes(sb, "\n", 1U);
            p = nl + 1;
        } else {
            sb_str(sb, p);
            sb_bytes(sb, "\n", 1U);
            break;
        }
    }
}

typedef struct SUB_LAYOUT_COLLECT {
    const YSCRIPT_GRAPH* g;
    b8 any_explicit;
    u32 count;
    u32 idxs[MAX_SUB_LAYOUTS];
    i32 xs[MAX_SUB_LAYOUTS];
    i32 ys[MAX_SUB_LAYOUTS];
    b8* visited;
} SUB_LAYOUT_COLLECT;

static void collect_data_layouts(SUB_LAYOUT_COLLECT* col, u32 node_id, u32* io_sub_idx) {
    const YSGRAPH_NODE* n = node_get_const(col->g, node_id);
    if (!n) return;
    for (u32 i = 0; i < n->input_count; ++i) {
        if (n->inputs[i].type == YSGRAPH_SOCK_FLOW) continue;
        const YSGRAPH_LINK* lk = find_link_to_input(col->g, node_id, i);
        if (!lk) continue;
        i32 d_idx = yscript_graph_node_find(col->g, lk->from_node);
        if (d_idx < 0 || col->visited[d_idx]) continue;
        col->visited[d_idx] = true;
        const YSGRAPH_NODE* dn = &col->g->nodes[d_idx];
        u32 sidx = (*io_sub_idx)++;
        if (dn->has_explicit_layout && col->count < MAX_SUB_LAYOUTS) {
            col->idxs[col->count] = sidx;
            col->xs[col->count] = (i32)lroundf(dn->pos.x);
            col->ys[col->count] = (i32)lroundf(dn->pos.y);
            ++col->count;
            col->any_explicit = true;
        }
        if (dn->kind != YSGRAPH_NODE_EXPR) {
            collect_data_layouts(col, dn->id, io_sub_idx);
        }
    }
}

static void emit_node_layout(STR_BUF* sb, const YSCRIPT_GRAPH* g, const YSGRAPH_NODE* n, u32 depth, b8 collect_subs) {
    SUB_LAYOUT_COLLECT col;
    memset(&col, 0, sizeof(col));
    col.g = g;
    b8* vis = 0;
    if (collect_subs && g->node_count > 0) {
        vis = allocator_allocate(&sb->alloc, g->node_count, 1, MEMORY_TAG_GAME);
        if (vis) {
            memset(vis, 0, g->node_count);
            i32 self_idx = yscript_graph_node_find(g, n->id);
            if (self_idx >= 0) vis[self_idx] = true;
            col.visited = vis;
            u32 sub_idx = 0;
            collect_data_layouts(&col, n->id, &sub_idx);
        }
    }
    if (n->has_explicit_layout || n->collapsed || col.any_explicit) {
        char buf[128];
        sb_indent(sb, depth);
        snprintf(buf, sizeof(buf), "# @layout x=%d y=%d", (i32)lroundf(n->pos.x), (i32)lroundf(n->pos.y));
        sb_str(sb, buf);
        if (n->collapsed) sb_str(sb, " collapsed=1");
        for (u32 i = 0; i < col.count; ++i) {
            snprintf(buf, sizeof(buf), " d%u=%d,%d", col.idxs[i], col.xs[i], col.ys[i]);
            sb_str(sb, buf);
        }
        sb_bytes(sb, "\n", 1U);
    }
    if (vis) allocator_free(&sb->alloc, vis, g->node_count);
}

static void emit_expr_from_input(STR_BUF* sb, const YSCRIPT_GRAPH* g, u32 node_id, u32 input_pin, b8* visited);

static void emit_data_node(STR_BUF* sb, const YSCRIPT_GRAPH* g, u32 node_id, b8* visited) {
    i32 idx = yscript_graph_node_find(g, node_id);
    if (idx < 0 || visited[idx]) return;
    visited[idx] = true;
    const YSGRAPH_NODE* n = &g->nodes[idx];

    for (u8 p = 0; p < n->group_depth; ++p) sb_bytes(sb, "(", 1U);

    switch (n->kind) {
        case YSGRAPH_NODE_GET_VAR:
            sb_str(sb, n->name);
            break;
        case YSGRAPH_NODE_CONST:
        case YSGRAPH_NODE_EXPR:
            sb_str(sb, n->raw_code ? n->raw_code : "");
            break;
        case YSGRAPH_NODE_MATH:
            if (n->op == YSGRAPH_OP_NEG || n->op == YSGRAPH_OP_NOT) {
                sb_str(sb, ys_op_str(n->op));
                emit_expr_from_input(sb, g, node_id, 0, visited);
            } else {
                emit_expr_from_input(sb, g, node_id, 0, visited);
                sb_bytes(sb, " ", 1U);
                sb_str(sb, ys_op_str(n->op));
                sb_bytes(sb, " ", 1U);
                emit_expr_from_input(sb, g, node_id, 1U, visited);
            }
            break;
        case YSGRAPH_NODE_MAKE_VEC:
            sb_str(sb, n->type_name[0] ? n->type_name : (n->name[0] ? n->name : "Vector3"));
            sb_bytes(sb, "(", 1U);
            for (u32 i = 0; i < n->input_count; ++i) {
                if (i > 0) sb_bytes(sb, ", ", 2U);
                emit_expr_from_input(sb, g, node_id, i, visited);
            }
            sb_bytes(sb, ")", 1U);
            break;
        case YSGRAPH_NODE_PURE_CALL:
            sb_str(sb, n->name);
            sb_bytes(sb, "(", 1U);
            for (u32 i = 0; i < n->input_count; ++i) {
                if (i > 0) sb_bytes(sb, ", ", 2U);
                emit_expr_from_input(sb, g, node_id, i, visited);
            }
            sb_bytes(sb, ")", 1U);
            break;
        default:
            break;
    }

    for (u8 p = 0; p < n->group_depth; ++p) sb_bytes(sb, ")", 1U);
    visited[idx] = false;
}

static void emit_expr_from_input(STR_BUF* sb, const YSCRIPT_GRAPH* g, u32 node_id, u32 input_pin, b8* visited) {
    const YSGRAPH_LINK* lk = find_link_to_input(g, node_id, input_pin);
    if (lk && !lk->is_flow) {
        emit_data_node(sb, g, lk->from_node, visited);
        return;
    }
    const YSGRAPH_NODE* n = node_get_const(g, node_id);
    if (n && input_pin < n->input_count && n->inputs[input_pin].default_expr) {
        sb_str(sb, n->inputs[input_pin].default_expr);
    }
}

static void emit_flow_chain(STR_BUF* sb, YSCRIPT_GRAPH* g_mut, u32 start_node_id, u32 depth, b8* visited, b8 is_else_if);

static void emit_block_from_flow(STR_BUF* sb, YSCRIPT_GRAPH* g_mut, u32 from_node, u32 from_pin, u32 depth, b8* visited,
                                 const YSGRAPH_TRIVIA_LINE* end_trivia, u32 end_trivia_count) {
    const YSGRAPH_LINK* lk = find_link_from_output(g_mut, from_node, from_pin);
    sb_str(sb, "{\n");
    if (lk && lk->is_flow) {
        emit_flow_chain(sb, g_mut, lk->to_node, depth + 1U, visited, false);
    }
    emit_trivia(sb, end_trivia, end_trivia_count, depth + 1U, !(lk && lk->is_flow));
    sb_indent(sb, depth);
    sb_bytes(sb, "}", 1U);
}

static void emit_stmt_node(STR_BUF* sb, YSCRIPT_GRAPH* g_mut, u32 node_id, u32 depth, b8 is_first, b8* visited, b8 is_else_if) {
    i32 idx = yscript_graph_node_find(g_mut, node_id);
    if (idx < 0 || visited[idx]) return;
    visited[idx] = true;
    YSGRAPH_NODE* n = &g_mut->nodes[idx];

    if (!is_else_if) {
        emit_trivia(sb, n->leading_trivia, n->leading_trivia_count, depth, is_first);
        emit_node_layout(sb, g_mut, n, depth, n->kind != YSGRAPH_NODE_EVENT && n->kind != YSGRAPH_NODE_CODE);
        emit_attrs(sb, n->attrs_text, depth);
        sb_indent(sb, depth);
    }
    n->source_line = sb->line;

    switch (n->kind) {
        case YSGRAPH_NODE_EVENT: {
            sb_str(sb, "func ");
            sb_str(sb, n->name[0] ? n->name : "on_update");
            sb_bytes(sb, "(", 1U);
            for (u32 i = 0; i < n->param_count; ++i) {
                if (i > 0) sb_bytes(sb, ", ", 2U);
                sb_str(sb, n->param_names[i]);
                if (n->param_types[i][0]) {
                    sb_str(sb, ": ");
                    sb_str(sb, n->param_types[i]);
                }
            }
            sb_bytes(sb, ")", 1U);
            if (n->type_name[0]) {
                sb_str(sb, " -> ");
                sb_str(sb, n->type_name);
            }
            sb_bytes(sb, " ", 1U);
            emit_block_from_flow(sb, g_mut, node_id, 0, depth, visited, n->end_trivia, n->end_trivia_count);
            if (n->trailing_comment) { sb_bytes(sb, "  ", 2U); sb_str(sb, n->trailing_comment); }
            sb_bytes(sb, "\n", 1U);
        } break;

        case YSGRAPH_NODE_BRANCH: {
            sb_str(sb, "if (");
            emit_expr_from_input(sb, g_mut, node_id, 1U, visited);
            sb_str(sb, ") ");
            emit_block_from_flow(sb, g_mut, node_id, 0, depth, visited, n->end_trivia, n->end_trivia_count);
            const YSGRAPH_LINK* false_lk = find_link_from_output(g_mut, node_id, 1U);
            if (false_lk && false_lk->is_flow) {
                const YSGRAPH_NODE* fn = node_get_const(g_mut, false_lk->to_node);
                if (n->else_is_if && fn && fn->kind == YSGRAPH_NODE_BRANCH) {
                    sb_str(sb, " else ");
                    emit_stmt_node(sb, g_mut, false_lk->to_node, depth, true, visited, true);
                    return;
                }
                sb_str(sb, " else ");
                emit_block_from_flow(sb, g_mut, node_id, 1U, depth, visited, n->else_end_trivia, n->else_end_trivia_count);
            } else if (n->has_else_block) {
                sb_str(sb, " else ");
                emit_block_from_flow(sb, g_mut, node_id, 1U, depth, visited, n->else_end_trivia, n->else_end_trivia_count);
            }
            if (n->trailing_comment) { sb_bytes(sb, "  ", 2U); sb_str(sb, n->trailing_comment); }
            sb_bytes(sb, "\n", 1U);
        } break;

        case YSGRAPH_NODE_WHILE:
            sb_str(sb, "while (");
            emit_expr_from_input(sb, g_mut, node_id, 1U, visited);
            sb_str(sb, ") ");
            emit_block_from_flow(sb, g_mut, node_id, 0, depth, visited, n->end_trivia, n->end_trivia_count);
            if (n->trailing_comment) { sb_bytes(sb, "  ", 2U); sb_str(sb, n->trailing_comment); }
            sb_bytes(sb, "\n", 1U);
            break;

        case YSGRAPH_NODE_RETURN:
            sb_str(sb, "return");
            if (n->has_init || find_link_to_input(g_mut, node_id, 1U) != 0 ||
                (n->input_count > 1U && n->inputs[1U].default_expr && n->inputs[1U].default_expr[0])) {
                sb_bytes(sb, " ", 1U);
                emit_expr_from_input(sb, g_mut, node_id, 1U, visited);
            }
            sb_bytes(sb, ";", 1U);
            if (n->trailing_comment) { sb_bytes(sb, "  ", 2U); sb_str(sb, n->trailing_comment); }
            sb_bytes(sb, "\n", 1U);
            break;

        case YSGRAPH_NODE_LOCAL_VAR:
            sb_str(sb, n->is_const ? "const " : "var ");
            sb_str(sb, n->name[0] ? n->name : "tmp");
            if (n->type_name[0]) { sb_str(sb, ": "); sb_str(sb, n->type_name); }
            if (n->has_init || find_link_to_input(g_mut, node_id, 1U) != 0 ||
                (n->input_count > 1U && n->inputs[1U].default_expr && n->inputs[1U].default_expr[0])) {
                sb_str(sb, " = ");
                emit_expr_from_input(sb, g_mut, node_id, 1U, visited);
            }
            sb_bytes(sb, ";", 1U);
            if (n->trailing_comment) { sb_bytes(sb, "  ", 2U); sb_str(sb, n->trailing_comment); }
            sb_bytes(sb, "\n", 1U);
            break;

        case YSGRAPH_NODE_SET_VAR:
            sb_str(sb, n->name[0] ? n->name : "x");
            sb_bytes(sb, " ", 1U);
            sb_str(sb, ys_op_str(n->op ? n->op : YSGRAPH_OP_ASSIGN));
            sb_bytes(sb, " ", 1U);
            emit_expr_from_input(sb, g_mut, node_id, 1U, visited);
            sb_bytes(sb, ";", 1U);
            if (n->trailing_comment) { sb_bytes(sb, "  ", 2U); sb_str(sb, n->trailing_comment); }
            sb_bytes(sb, "\n", 1U);
            break;

        case YSGRAPH_NODE_CALL:
            sb_str(sb, n->name[0] ? n->name : "yhost_log");
            sb_bytes(sb, "(", 1U);
            for (u32 i = 1U; i < n->input_count; ++i) {
                if (i > 1U) sb_bytes(sb, ", ", 2U);
                emit_expr_from_input(sb, g_mut, node_id, i, visited);
            }
            sb_bytes(sb, ");", 2U);
            if (n->trailing_comment) { sb_bytes(sb, "  ", 2U); sb_str(sb, n->trailing_comment); }
            sb_bytes(sb, "\n", 1U);
            break;

        case YSGRAPH_NODE_CODE: {
            const char* code = n->raw_code ? n->raw_code : "";
            const char* p = code;
            b8 first_line = true;
            while (*p) {
                const char* nl = strchr(p, '\n');
                if (!first_line) sb_indent(sb, depth);
                first_line = false;
                if (nl) {
                    sb_bytes(sb, p, (u32)(nl - p));
                    sb_bytes(sb, "\n", 1U);
                    p = nl + 1;
                } else {
                    sb_str(sb, p);
                    break;
                }
            }
            if (n->trailing_comment) { sb_bytes(sb, "  ", 2U); sb_str(sb, n->trailing_comment); }
            sb_bytes(sb, "\n", 1U);
        } break;

        default:
            break;
    }
}

static void emit_flow_chain(STR_BUF* sb, YSCRIPT_GRAPH* g_mut, u32 start_node_id, u32 depth, b8* visited, b8 is_else_if) {
    u32 cur_id = start_node_id;
    b8 first = true;
    while (cur_id != YSGRAPH_NONE) {
        i32 idx = yscript_graph_node_find(g_mut, cur_id);
        if (idx < 0 || visited[idx]) break;
        emit_stmt_node(sb, g_mut, cur_id, depth, first, visited, is_else_if);
        first = false;
        is_else_if = false;
        const YSGRAPH_NODE* n = node_get_const(g_mut, cur_id);
        if (!n || n->kind == YSGRAPH_NODE_EVENT) break;
        const YSGRAPH_LINK* next_lk = find_link_from_output(g_mut, cur_id, default_next_flow_pin(n));
        cur_id = (next_lk && next_lk->is_flow) ? next_lk->to_node : YSGRAPH_NONE;
    }
}

char* yscript_graph_to_source(const YSCRIPT_GRAPH* graph, const ALLOCATOR* alloc_opt, u64* out_length) {
    if (out_length) *out_length = 0;
    if (!graph) return 0;
    ALLOCATOR alloc = alloc_opt ? *alloc_opt : graph->allocator;
    STR_BUF sb;
    sb_init(&sb, &alloc);

    b8* visited = graph->node_count ? allocator_allocate(&alloc, graph->node_count, 1, MEMORY_TAG_GAME) : 0;
    if (visited) memset(visited, 0, graph->node_count);

    // Safe const-cast only for updating source_line cache during emit.
    YSCRIPT_GRAPH* g_mut = (YSCRIPT_GRAPH*)graph;

    for (u32 i = 0; i < graph->top_item_count; ++i) {
        const YSGRAPH_TOP_ITEM* item = &graph->top_items[i];
        if (item->is_var) {
            if (item->index_or_node_id >= graph->var_count) continue;
            YSGRAPH_VAR* v = &g_mut->vars[item->index_or_node_id];
            emit_trivia(&sb, v->leading_trivia, v->leading_trivia_count, 0, i == 0);
            if (v->has_explicit_layout) {
                char lbuf[96];
                snprintf(lbuf, sizeof(lbuf), "# @layout x=%d y=%d\n", (i32)lroundf(v->pos.x), (i32)lroundf(v->pos.y));
                sb_str(&sb, lbuf);
            }
            emit_attrs(&sb, v->attrs_text, 0);
            v->source_line = sb.line;
            sb_str(&sb, v->is_const ? "const " : "var ");
            sb_str(&sb, v->name);
            if (v->type_name[0]) { sb_str(&sb, ": "); sb_str(&sb, v->type_name); }
            if (v->has_init && v->init_expr) { sb_str(&sb, " = "); sb_str(&sb, v->init_expr); }
            sb_bytes(&sb, ";", 1U);
            if (v->trailing_comment) { sb_bytes(&sb, "  ", 2U); sb_str(&sb, v->trailing_comment); }
            sb_bytes(&sb, "\n", 1U);
        } else {
            emit_stmt_node(&sb, g_mut, item->index_or_node_id, 0, i == 0, visited, false);
        }
    }

    emit_trivia(&sb, graph->eof_trivia, graph->eof_trivia_count, 0, graph->top_item_count == 0);

    if (visited) allocator_free(&alloc, visited, graph->node_count);
    if (!sb.data) {
        sb.data = allocator_allocate(&alloc, 1, 1, MEMORY_TAG_GAME);
        if (sb.data) sb.data[0] = '\0';
        sb.len = 0;
    }
    if (out_length) *out_length = sb.len;
    return sb.data;
}

// ---- Live diff / sync from source ----

b8 yscript_graph_sync_from_source(YSCRIPT_GRAPH* graph, const char* source, u64 length) {
    if (!graph) return false;
    YSCRIPT_GRAPH* fresh = yscript_graph_from_source(source, length, &graph->allocator);
    if (!fresh) return false;

    // Match unchanged nodes by (kind, name, raw_code, occurrence) to carry over UI state
    // and existing auto-layout positions so typing doesn't jump unrelated nodes.
    b8* old_used = graph->node_count ? allocator_allocate(&graph->allocator, graph->node_count, 1, MEMORY_TAG_GAME) : 0;
    if (old_used) memset(old_used, 0, graph->node_count);

    for (u32 i = 0; i < fresh->node_count; ++i) {
        YSGRAPH_NODE* nn = &fresh->nodes[i];
        for (u32 j = 0; j < graph->node_count; ++j) {
            if (old_used && old_used[j]) continue;
            const YSGRAPH_NODE* on = &graph->nodes[j];
            if (on->kind != nn->kind || strcmp(on->name, nn->name) != 0) continue;
            if ((on->raw_code != 0) != (nn->raw_code != 0)) continue;
            if (on->raw_code && strcmp(on->raw_code, nn->raw_code) != 0) continue;
            if (old_used) old_used[j] = true;
            nn->selected = on->selected;
            nn->exec_highlight = on->exec_highlight;
            if (!nn->has_explicit_layout) {
                nn->collapsed = on->collapsed;
                if (!on->has_explicit_layout) nn->pos = on->pos;
            }
            break;
        }
    }
    if (old_used) allocator_free(&graph->allocator, old_used, graph->node_count);

    // Swap contents in place.
    graph_destroy_contents(graph);
    *graph = *fresh;
    allocator_free(&graph->allocator, fresh, sizeof(YSCRIPT_GRAPH));
    return true;
}

// ---- Graph mutation APIs ----

u32 yscript_graph_node_add(YSCRIPT_GRAPH* graph, E_YSGRAPH_NODE_KIND kind, const char* name, Vector2 pos) {
    if (!graph) return YSGRAPH_NONE;
    YSGRAPH_NODE* n = graph_push_node(graph, kind);
    if (!n) return YSGRAPH_NONE;
    n->pos = pos;
    n->has_explicit_layout = true;
    const ALLOCATOR* alloc = &graph->allocator;
    const char* nm = (name && name[0]) ? name : "";

    switch (kind) {
        case YSGRAPH_NODE_EVENT: {
            const char* fn = nm[0] ? nm : "on_update";
            snprintf(n->name, sizeof(n->name), "%s", fn);
            snprintf(n->title, sizeof(n->title), "%s", fn);
            node_add_pin(alloc, n, true, "Out", YSGRAPH_SOCK_FLOW, 0);
            if (strcmp(fn, "on_update") == 0 || strcmp(fn, "on_fixed_update") == 0) {
                n->param_count = 1U;
                snprintf(n->param_names[0], YSGRAPH_NAME_MAX, "dt");
                snprintf(n->param_types[0], YSGRAPH_TYPE_MAX, "float");
                node_add_pin(alloc, n, true, "dt", YSGRAPH_SOCK_FLOAT, 0);
            } else if (strcmp(fn, "on_event") == 0) {
                n->param_count = 3U;
                snprintf(n->param_names[0], YSGRAPH_NAME_MAX, "name");
                snprintf(n->param_types[0], YSGRAPH_TYPE_MAX, "Name");
                snprintf(n->param_names[1], YSGRAPH_NAME_MAX, "sender");
                snprintf(n->param_types[1], YSGRAPH_TYPE_MAX, "Entity");
                snprintf(n->param_names[2], YSGRAPH_NAME_MAX, "payload");
                snprintf(n->param_types[2], YSGRAPH_TYPE_MAX, "int64");
                node_add_pin(alloc, n, true, "name", YSGRAPH_SOCK_NAME, 0);
                node_add_pin(alloc, n, true, "sender", YSGRAPH_SOCK_ENTITY, 0);
                node_add_pin(alloc, n, true, "payload", YSGRAPH_SOCK_INT, 0);
            } else if (strcmp(fn, "on_trigger_enter") == 0) {
                n->param_count = 1U;
                snprintf(n->param_names[0], YSGRAPH_NAME_MAX, "other");
                snprintf(n->param_types[0], YSGRAPH_TYPE_MAX, "Entity");
                node_add_pin(alloc, n, true, "other", YSGRAPH_SOCK_ENTITY, 0);
            }
            (void)graph_push_top_item(graph, false, n->id);
        } break;

        case YSGRAPH_NODE_BRANCH:
            snprintf(n->title, sizeof(n->title), "If / Branch");
            node_add_pin(alloc, n, false, "In", YSGRAPH_SOCK_FLOW, 0);
            node_add_pin(alloc, n, false, "Condition", YSGRAPH_SOCK_BOOL, "true");
            node_add_pin(alloc, n, true, "True", YSGRAPH_SOCK_FLOW, 0);
            node_add_pin(alloc, n, true, "False", YSGRAPH_SOCK_FLOW, 0);
            node_add_pin(alloc, n, true, "Next", YSGRAPH_SOCK_FLOW, 0);
            break;

        case YSGRAPH_NODE_WHILE:
            snprintf(n->title, sizeof(n->title), "While");
            node_add_pin(alloc, n, false, "In", YSGRAPH_SOCK_FLOW, 0);
            node_add_pin(alloc, n, false, "Condition", YSGRAPH_SOCK_BOOL, "false");
            node_add_pin(alloc, n, true, "Body", YSGRAPH_SOCK_FLOW, 0);
            node_add_pin(alloc, n, true, "Next", YSGRAPH_SOCK_FLOW, 0);
            break;

        case YSGRAPH_NODE_RETURN:
            snprintf(n->title, sizeof(n->title), "Return");
            node_add_pin(alloc, n, false, "In", YSGRAPH_SOCK_FLOW, 0);
            node_add_pin(alloc, n, false, "Value", YSGRAPH_SOCK_ANY, "");
            node_add_pin(alloc, n, true, "Out", YSGRAPH_SOCK_FLOW, 0);
            break;

        case YSGRAPH_NODE_CALL: {
            const char* callee = nm[0] ? nm : "yhost_log";
            const KNOWN_CALL* kc = find_known_call(callee);
            snprintf(n->name, sizeof(n->name), "%s", callee);
            snprintf(n->title, sizeof(n->title), "%s", kc ? kc->title : callee);
            node_add_pin(alloc, n, false, "In", YSGRAPH_SOCK_FLOW, 0);
            if (kc) {
                for (u32 a = 0; a < kc->arg_count; ++a) {
                    node_add_pin(alloc, n, false, kc->args[a].name, kc->args[a].type, kc->args[a].def);
                }
            }
            node_add_pin(alloc, n, true, "Out", YSGRAPH_SOCK_FLOW, 0);
        } break;

        case YSGRAPH_NODE_SET_VAR: {
            const char* vn = nm[0] ? nm : "x";
            n->op = YSGRAPH_OP_ASSIGN;
            snprintf(n->name, sizeof(n->name), "%s", vn);
            snprintf(n->title, sizeof(n->title), "Set %s =", vn);
            node_add_pin(alloc, n, false, "In", YSGRAPH_SOCK_FLOW, 0);
            node_add_pin(alloc, n, false, "Value", YSGRAPH_SOCK_ANY, "0.0");
            node_add_pin(alloc, n, true, "Out", YSGRAPH_SOCK_FLOW, 0);
        } break;

        case YSGRAPH_NODE_LOCAL_VAR: {
            const char* vn = nm[0] ? nm : "tmp";
            n->has_init = true;
            snprintf(n->name, sizeof(n->name), "%s", vn);
            snprintf(n->type_name, sizeof(n->type_name), "float");
            snprintf(n->title, sizeof(n->title), "Local %s", vn);
            node_add_pin(alloc, n, false, "In", YSGRAPH_SOCK_FLOW, 0);
            node_add_pin(alloc, n, false, "Value", YSGRAPH_SOCK_FLOAT, "0.0");
            node_add_pin(alloc, n, true, "Out", YSGRAPH_SOCK_FLOW, 0);
        } break;

        case YSGRAPH_NODE_CODE:
            snprintf(n->title, sizeof(n->title), "Code");
            n->raw_code = ys_strdup(alloc, nm[0] ? nm : "# custom code");
            node_add_pin(alloc, n, false, "In", YSGRAPH_SOCK_FLOW, 0);
            node_add_pin(alloc, n, true, "Out", YSGRAPH_SOCK_FLOW, 0);
            break;

        case YSGRAPH_NODE_GET_VAR: {
            const char* vn = nm[0] ? nm : "x";
            snprintf(n->name, sizeof(n->name), "%s", vn);
            snprintf(n->title, sizeof(n->title), "Get %s", vn);
            node_add_pin(alloc, n, true, "Value", YSGRAPH_SOCK_ANY, 0);
        } break;

        case YSGRAPH_NODE_CONST:
            snprintf(n->title, sizeof(n->title), "Const");
            n->raw_code = ys_strdup(alloc, nm[0] ? nm : "0.0");
            node_add_pin(alloc, n, true, "Value", YSGRAPH_SOCK_ANY, 0);
            break;

        case YSGRAPH_NODE_MATH: {
            E_YSGRAPH_OP op = ys_op_from_name(nm);
            n->op = op;
            snprintf(n->name, sizeof(n->name), "%s", ys_op_str(op));
            snprintf(n->title, sizeof(n->title), "%s", ys_op_str(op));
            node_add_pin(alloc, n, false, "A", YSGRAPH_SOCK_ANY, "0.0");
            if (op != YSGRAPH_OP_NEG && op != YSGRAPH_OP_NOT) {
                node_add_pin(alloc, n, false, "B", YSGRAPH_SOCK_ANY, "0.0");
            }
            node_add_pin(alloc, n, true, "Result", (op >= YSGRAPH_OP_EQ && op <= YSGRAPH_OP_OR) ? YSGRAPH_SOCK_BOOL : YSGRAPH_SOCK_ANY, 0);
        } break;

        case YSGRAPH_NODE_MAKE_VEC: {
            const char* vt = is_vec_ctor_name(nm) ? nm : "Vector3";
            u32 arity = vec_ctor_arity(vt);
            snprintf(n->name, sizeof(n->name), "%s", vt);
            snprintf(n->type_name, sizeof(n->type_name), "%s", vt);
            snprintf(n->title, sizeof(n->title), "%s", vt);
            for (u32 a = 0; a < arity; ++a) {
                node_add_pin(alloc, n, false, vec_comp_label(vt, a), YSGRAPH_SOCK_FLOAT, "0.0");
            }
            node_add_pin(alloc, n, true, "Value", strcmp(vt, "Color") == 0 ? YSGRAPH_SOCK_COLOR : YSGRAPH_SOCK_VEC, 0);
        } break;

        case YSGRAPH_NODE_PURE_CALL: {
            const char* callee = nm[0] ? nm : "deg_to_rad";
            const KNOWN_CALL* kc = find_known_call(callee);
            snprintf(n->name, sizeof(n->name), "%s", callee);
            snprintf(n->title, sizeof(n->title), "%s", kc ? kc->title : callee);
            if (kc) {
                for (u32 a = 0; a < kc->arg_count; ++a) {
                    node_add_pin(alloc, n, false, kc->args[a].name, kc->args[a].type, kc->args[a].def);
                }
            }
            node_add_pin(alloc, n, true, "Result", kc ? kc->ret_type : YSGRAPH_SOCK_ANY, 0);
        } break;

        case YSGRAPH_NODE_EXPR:
            snprintf(n->title, sizeof(n->title), "Expression");
            n->raw_code = ys_strdup(alloc, nm[0] ? nm : "0.0");
            node_add_pin(alloc, n, true, "Value", YSGRAPH_SOCK_ANY, 0);
            break;
    }

    return n->id;
}

u32 yscript_graph_node_duplicate(YSCRIPT_GRAPH* graph, u32 node_id, Vector2 offset) {
    if (!graph) return YSGRAPH_NONE;
    const YSGRAPH_NODE* src = node_get_const(graph, node_id);
    if (!src) return YSGRAPH_NONE;
    YSGRAPH_NODE copy_meta = *src;
    u32 new_id = yscript_graph_node_add(graph, copy_meta.kind, copy_meta.name, (Vector2){{{copy_meta.pos.x + offset.x, copy_meta.pos.y + offset.y}}});
    if (new_id == YSGRAPH_NONE) return YSGRAPH_NONE;
    YSGRAPH_NODE* dst = node_get_mut(graph, new_id);
    if (!dst) return YSGRAPH_NONE;
    dst->op = copy_meta.op;
    dst->is_const = copy_meta.is_const;
    dst->has_init = copy_meta.has_init;
    snprintf(dst->type_name, sizeof(dst->type_name), "%s", copy_meta.type_name);
    if (copy_meta.raw_code) {
        ys_strfree(&graph->allocator, &dst->raw_code);
        dst->raw_code = ys_strdup(&graph->allocator, copy_meta.raw_code);
    }
    return new_id;
}

b8 yscript_graph_node_delete(YSCRIPT_GRAPH* graph, u32 node_id) {
    if (!graph) return false;
    i32 idx = yscript_graph_node_find(graph, node_id);
    if (idx < 0) return false;

    // Remove incident links.
    u32 w = 0;
    for (u32 i = 0; i < graph->link_count; ++i) {
        if (graph->links[i].from_node == node_id || graph->links[i].to_node == node_id) continue;
        graph->links[w++] = graph->links[i];
    }
    graph->link_count = w;

    // Remove top-level item if present.
    w = 0;
    for (u32 i = 0; i < graph->top_item_count; ++i) {
        if (!graph->top_items[i].is_var && graph->top_items[i].index_or_node_id == node_id) continue;
        graph->top_items[w++] = graph->top_items[i];
    }
    graph->top_item_count = w;

    node_free_contents(&graph->allocator, &graph->nodes[idx]);
    for (u32 i = (u32)idx + 1U; i < graph->node_count; ++i) graph->nodes[i - 1U] = graph->nodes[i];
    --graph->node_count;
    return true;
}

b8 yscript_graph_node_move(YSCRIPT_GRAPH* graph, u32 node_id, Vector2 pos) {
    YSGRAPH_NODE* n = node_get_mut(graph, node_id);
    if (!n) return false;
    n->pos = pos;
    n->has_explicit_layout = true;
    return true;
}

b8 yscript_graph_node_set_code(YSCRIPT_GRAPH* graph, u32 node_id, const char* raw_code) {
    YSGRAPH_NODE* n = node_get_mut(graph, node_id);
    if (!n) return false;
    ys_strfree(&graph->allocator, &n->raw_code);
    n->raw_code = ys_strdup(&graph->allocator, raw_code ? raw_code : "");
    return true;
}

b8 yscript_graph_pin_set_default(YSCRIPT_GRAPH* graph, u32 node_id, u32 input_pin, const char* expr_text) {
    YSGRAPH_NODE* n = node_get_mut(graph, node_id);
    if (!n || input_pin >= n->input_count) return false;
    ys_strfree(&graph->allocator, &n->inputs[input_pin].default_expr);
    n->inputs[input_pin].default_expr = ys_strdup(&graph->allocator, expr_text ? expr_text : "");
    if (n->kind == YSGRAPH_NODE_RETURN || n->kind == YSGRAPH_NODE_LOCAL_VAR) {
        n->has_init = (expr_text && expr_text[0]);
    }
    return true;
}

b8 yscript_graph_link_disconnect_input(YSCRIPT_GRAPH* graph, u32 to_node, u32 to_pin) {
    if (!graph) return false;
    u32 w = 0;
    b8 removed = false;
    for (u32 i = 0; i < graph->link_count; ++i) {
        if (graph->links[i].to_node == to_node && graph->links[i].to_pin == to_pin) {
            removed = true;
            continue;
        }
        graph->links[w++] = graph->links[i];
    }
    graph->link_count = w;
    return removed;
}

b8 yscript_graph_link_disconnect_output(YSCRIPT_GRAPH* graph, u32 from_node, u32 from_pin) {
    if (!graph) return false;
    u32 w = 0;
    b8 removed = false;
    for (u32 i = 0; i < graph->link_count; ++i) {
        if (graph->links[i].from_node == from_node && graph->links[i].from_pin == from_pin) {
            removed = true;
            continue;
        }
        graph->links[w++] = graph->links[i];
    }
    graph->link_count = w;
    return removed;
}

b8 yscript_graph_link_connect(YSCRIPT_GRAPH* graph, u32 from_node, u32 from_pin, u32 to_node, u32 to_pin, char* err_buf, u32 err_cap) {
    if (!graph) return false;
    if (from_node == to_node) {
        ys_err(err_buf, err_cap, "Cannot connect a node to itself.");
        return false;
    }
    const YSGRAPH_NODE* src = node_get_const(graph, from_node);
    const YSGRAPH_NODE* dst = node_get_const(graph, to_node);
    if (!src || !dst || from_pin >= src->output_count || to_pin >= dst->input_count) {
        ys_err(err_buf, err_cap, "Invalid node or socket.");
        return false;
    }
    E_YSGRAPH_SOCKET_TYPE ot = src->outputs[from_pin].type;
    E_YSGRAPH_SOCKET_TYPE it = dst->inputs[to_pin].type;
    if (!yscript_graph_sockets_compatible(ot, it)) {
        ys_err(err_buf, err_cap, (ot == YSGRAPH_SOCK_FLOW || it == YSGRAPH_SOCK_FLOW)
               ? "Cannot connect Flow socket to Data socket."
               : "Incompatible socket types.");
        return false;
    }
    const b8 is_flow = (ot == YSGRAPH_SOCK_FLOW);
    if (node_reaches(graph, to_node, from_node, is_flow)) {
        ys_err(err_buf, err_cap, is_flow ? "Flow cycle rejected." : "Data cycle rejected.");
        return false;
    }

    if (is_flow) {
        (void)yscript_graph_link_disconnect_output(graph, from_node, from_pin);
    } else {
        (void)yscript_graph_link_disconnect_input(graph, to_node, to_pin);
    }
    return graph_push_link_raw(graph, from_node, from_pin, to_node, to_pin, is_flow);
}

i32 yscript_graph_var_add(YSCRIPT_GRAPH* graph, const char* name, const char* type_name, const char* init_expr, b8 is_const) {
    if (!graph || !name || !name[0]) return -1;
    YSGRAPH_VAR* v = graph_push_var(graph);
    if (!v) return -1;
    u32 idx = graph->var_count - 1U;
    snprintf(v->name, sizeof(v->name), "%s", name);
    snprintf(v->type_name, sizeof(v->type_name), "%s", (type_name && type_name[0]) ? type_name : "float");
    v->is_const = is_const;
    v->has_init = (init_expr && init_expr[0]);
    if (v->has_init) v->init_expr = ys_strdup(&graph->allocator, init_expr);

    // Insert top-level variables before the first function so generated code reads naturally.
    u32 insert_at = graph->top_item_count;
    for (u32 i = 0; i < graph->top_item_count; ++i) {
        if (!graph->top_items[i].is_var) {
            insert_at = i;
            break;
        }
    }
    if (!ys_grow(&graph->allocator, (void**)&graph->top_items, &graph->top_item_cap, sizeof(YSGRAPH_TOP_ITEM), _Alignof(YSGRAPH_TOP_ITEM), graph->top_item_count + 1U)) {
        return -1;
    }
    for (u32 i = graph->top_item_count; i > insert_at; --i) {
        graph->top_items[i] = graph->top_items[i - 1U];
    }
    graph->top_items[insert_at] = (YSGRAPH_TOP_ITEM){.is_var = true, .index_or_node_id = idx};
    ++graph->top_item_count;
    return (i32)idx;
}

b8 yscript_graph_var_delete(YSCRIPT_GRAPH* graph, u32 var_index) {
    if (!graph || var_index >= graph->var_count) return false;
    var_free_contents(&graph->allocator, &graph->vars[var_index]);
    for (u32 i = var_index + 1U; i < graph->var_count; ++i) graph->vars[i - 1U] = graph->vars[i];
    --graph->var_count;

    u32 w = 0;
    for (u32 i = 0; i < graph->top_item_count; ++i) {
        YSGRAPH_TOP_ITEM it = graph->top_items[i];
        if (it.is_var) {
            if (it.index_or_node_id == var_index) continue;
            if (it.index_or_node_id > var_index) --it.index_or_node_id;
        }
        graph->top_items[w++] = it;
    }
    graph->top_item_count = w;
    return true;
}

b8 yscript_graph_var_rename(YSCRIPT_GRAPH* graph, u32 var_index, const char* new_name) {
    if (!graph || var_index >= graph->var_count || !new_name || !new_name[0]) return false;
    char old_name[YSGRAPH_NAME_MAX];
    snprintf(old_name, sizeof(old_name), "%s", graph->vars[var_index].name);
    snprintf(graph->vars[var_index].name, sizeof(graph->vars[var_index].name), "%s", new_name);
    for (u32 i = 0; i < graph->node_count; ++i) {
        YSGRAPH_NODE* n = &graph->nodes[i];
        if ((n->kind == YSGRAPH_NODE_GET_VAR || n->kind == YSGRAPH_NODE_SET_VAR) && strcmp(n->name, old_name) == 0) {
            snprintf(n->name, sizeof(n->name), "%s", new_name);
            if (n->kind == YSGRAPH_NODE_GET_VAR) snprintf(n->title, sizeof(n->title), "Get %s", new_name);
            else snprintf(n->title, sizeof(n->title), "Set %s %s", new_name, ys_op_str(n->op));
        }
    }
    return true;
}

// ---- Live execution highlighting ----

void yscript_graph_mark_active_lines(YSCRIPT_GRAPH* graph, const u32* lines, u32 line_count, f32 duration) {
    if (!graph || !lines || line_count == 0) return;
    if (duration <= 0.0f) duration = 0.35f;
    for (u32 i = 0; i < graph->node_count; ++i) {
        u32 ln = graph->nodes[i].source_line;
        if (ln == 0) continue;
        for (u32 k = 0; k < line_count; ++k) {
            if (lines[k] == ln) {
                graph->nodes[i].exec_highlight = duration;
                break;
            }
        }
    }
}

void yscript_graph_highlight_decay(YSCRIPT_GRAPH* graph, f32 dt) {
    if (!graph || dt <= 0.0f) return;
    for (u32 i = 0; i < graph->node_count; ++i) {
        if (graph->nodes[i].exec_highlight > 0.0f) {
            graph->nodes[i].exec_highlight -= dt;
            if (graph->nodes[i].exec_highlight < 0.0f) graph->nodes[i].exec_highlight = 0.0f;
        }
    }
}

b8 yscript_graph_link_is_active(const YSCRIPT_GRAPH* graph, u32 link_index) {
    if (!graph || link_index >= graph->link_count) return false;
    const YSGRAPH_LINK* lk = &graph->links[link_index];
    const YSGRAPH_NODE* a = node_get_const(graph, lk->from_node);
    const YSGRAPH_NODE* b = node_get_const(graph, lk->to_node);
    return a && b && a->exec_highlight > 0.0f && b->exec_highlight > 0.0f;
}

#endif  // YSCRIPT_GRAPH_ENABLED