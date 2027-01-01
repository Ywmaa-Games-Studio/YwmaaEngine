#include "anim_graph_doc.h"

#include <core/ymemory.h>
#include <core/ytext.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

//START Small string & buffer helpers
static void str_copy(char* dst, u32 cap, const char* src) {
    if (!dst || !cap) return;
    if (!src) {
        dst[0] = 0;
        return;
    }
    snprintf(dst, cap, "%s", src);
}

static b8 str_eq(const char* a, const char* b) {
    return strcmp(a ? a : "", b ? b : "") == 0;
}

typedef struct STR_BUF {
    char* data;
    u32 len;
    u32 cap;
    b8 oom;
} STR_BUF;

static void sb_append_raw(STR_BUF* sb, const char* s, u32 n) {
    if (sb->oom || !n) return;
    if (sb->len + n + 1U > sb->cap) {
        u32 nc = sb->cap ? sb->cap * 2U : 2048U;
        while (nc < sb->len + n + 1U) nc *= 2U;
        char* nb = yallocate(nc, MEMORY_TAG_STRING);
        if (!nb) {
            sb->oom = true;
            return;
        }
        if (sb->data && sb->len) memcpy(nb, sb->data, sb->len);
        if (sb->data) yfree(sb->data);
        sb->data = nb;
        sb->cap = nc;
    }
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = 0;
}

static void sb_printf(STR_BUF* sb, const char* fmt, ...) {
    if (sb->oom) return;
    char tmp[1024];
    va_list args;
    va_start(args, fmt);
    const int n = vsnprintf(tmp, sizeof(tmp), fmt, args);
    va_end(args);
    if (n <= 0) return;
    if ((u32)n < sizeof(tmp)) {
        sb_append_raw(sb, tmp, (u32)n);
        return;
    }
    char* big = yallocate((u64)n + 1U, MEMORY_TAG_STRING);
    if (!big) {
        sb->oom = true;
        return;
    }
    va_start(args, fmt);
    vsnprintf(big, (u64)n + 1U, fmt, args);
    va_end(args);
    sb_append_raw(sb, big, (u32)n);
    yfree(big);
}

static void sb_append_quoted(STR_BUF* sb, const char* s) {
    sb_append_raw(sb, "\"", 1);
    for (const char* p = s ? s : ""; *p; ++p) {
        if (*p == '\\') sb_append_raw(sb, "\\\\", 2);
        else if (*p == '"') sb_append_raw(sb, "\\\"", 2);
        else if (*p == '\n') sb_append_raw(sb, "\\n", 2);
        else if (*p == '\r') sb_append_raw(sb, "\\r", 2);
        else if (*p == '\t') sb_append_raw(sb, "\\t", 2);
        else sb_append_raw(sb, p, 1);
    }
    sb_append_raw(sb, "\"", 1);
}

static const char* param_type_str(E_YANIM_PARAM_TYPE t) {
    switch (t) {
        case YANIM_PARAM_FLOAT: return "float";
        case YANIM_PARAM_BOOL: return "bool";
        case YANIM_PARAM_INT: return "int";
        case YANIM_PARAM_TRIGGER: return "trigger";
    }
    return "float";
}

static E_YANIM_PARAM_TYPE param_type_parse(const char* s) {
    if (!s) return YANIM_PARAM_FLOAT;
    if (strcmp(s, "bool") == 0) return YANIM_PARAM_BOOL;
    if (strcmp(s, "int") == 0) return YANIM_PARAM_INT;
    if (strcmp(s, "trigger") == 0) return YANIM_PARAM_TRIGGER;
    return YANIM_PARAM_FLOAT;
}

static const char* node_type_str(E_YANIM_NODE_TYPE t) {
    switch (t) {
        case YANIM_NODE_CLIP: return "clip";
        case YANIM_NODE_BLEND_1D: return "blend_1d";
        case YANIM_NODE_BLEND_2D: return "blend_2d";
        case YANIM_NODE_STATE_MACHINE: return "state_machine";
        case YANIM_NODE_LAYERED: return "layered";
        case YANIM_NODE_ADDITIVE: return "additive";
        case YANIM_NODE_SLOT: return "slot";
    }
    return "clip";
}

static E_YANIM_NODE_TYPE node_type_parse(const char* s) {
    if (!s) return YANIM_NODE_CLIP;
    if (strcmp(s, "blend_1d") == 0) return YANIM_NODE_BLEND_1D;
    if (strcmp(s, "blend_2d") == 0) return YANIM_NODE_BLEND_2D;
    if (strcmp(s, "state_machine") == 0) return YANIM_NODE_STATE_MACHINE;
    if (strcmp(s, "layered") == 0) return YANIM_NODE_LAYERED;
    if (strcmp(s, "additive") == 0) return YANIM_NODE_ADDITIVE;
    if (strcmp(s, "slot") == 0) return YANIM_NODE_SLOT;
    return YANIM_NODE_CLIP;
}

const char* anim_graph_doc_node_type_label(E_YANIM_NODE_TYPE type) {
    switch (type) {
        case YANIM_NODE_CLIP: return "Clip";
        case YANIM_NODE_BLEND_1D: return "Blend 1D";
        case YANIM_NODE_BLEND_2D: return "Blend 2D";
        case YANIM_NODE_STATE_MACHINE: return "State Machine";
        case YANIM_NODE_LAYERED: return "Layered";
        case YANIM_NODE_ADDITIVE: return "Additive";
        case YANIM_NODE_SLOT: return "Slot";
    }
    return "Clip";
}

static const char* additive_str(E_YANIM_ADDITIVE_SPACE s) {
    switch (s) {
        case YANIM_ADDITIVE_LOCAL: return "local";
        case YANIM_ADDITIVE_MESH: return "mesh";
        default: return "none";
    }
}

static E_YANIM_ADDITIVE_SPACE additive_parse(const char* s) {
    if (!s) return YANIM_ADDITIVE_NONE;
    if (strcmp(s, "local") == 0) return YANIM_ADDITIVE_LOCAL;
    if (strcmp(s, "mesh") == 0) return YANIM_ADDITIVE_MESH;
    return YANIM_ADDITIVE_NONE;
}

static const char* cmp_op_str(E_YANIM_COMPARE_OP op) {
    switch (op) {
        case YANIM_CMP_EQ: return "eq";
        case YANIM_CMP_NEQ: return "neq";
        case YANIM_CMP_GT: return "gt";
        case YANIM_CMP_GTE: return "gte";
        case YANIM_CMP_LT: return "lt";
        case YANIM_CMP_LTE: return "lte";
        case YANIM_CMP_IS_TRUE: return "is_true";
        case YANIM_CMP_IS_FALSE: return "is_false";
        case YANIM_CMP_TRIGGERED: return "triggered";
    }
    return "eq";
}

static E_YANIM_COMPARE_OP cmp_op_parse(const char* s) {
    if (!s) return YANIM_CMP_EQ;
    if (strcmp(s, "neq") == 0) return YANIM_CMP_NEQ;
    if (strcmp(s, "gt") == 0) return YANIM_CMP_GT;
    if (strcmp(s, "gte") == 0) return YANIM_CMP_GTE;
    if (strcmp(s, "lt") == 0) return YANIM_CMP_LT;
    if (strcmp(s, "lte") == 0) return YANIM_CMP_LTE;
    if (strcmp(s, "is_true") == 0) return YANIM_CMP_IS_TRUE;
    if (strcmp(s, "is_false") == 0) return YANIM_CMP_IS_FALSE;
    if (strcmp(s, "triggered") == 0) return YANIM_CMP_TRIGGERED;
    return YANIM_CMP_EQ;
}

static b8 read_pos2(const YTEXT_TABLE* tbl, const char* key, Vector2* out_pos) {
    const YTEXT_VALUE* v = ytext_get(tbl, key);
    if (!v || v->type != YTEXT_TYPE_ARRAY || v->count < 2) return false;
    if (v->items[0].type != YTEXT_TYPE_FLOAT && v->items[0].type != YTEXT_TYPE_INT) return false;
    if (v->items[1].type != YTEXT_TYPE_FLOAT && v->items[1].type != YTEXT_TYPE_INT) return false;
    const f32 x = v->items[0].type == YTEXT_TYPE_FLOAT ? (f32)v->items[0].real : (f32)v->items[0].integer;
    const f32 y = v->items[1].type == YTEXT_TYPE_FLOAT ? (f32)v->items[1].real : (f32)v->items[1].integer;
    *out_pos = (Vector2){{{x, y}}};
    return true;
}

static void sm_alloc_storage(ANIM_DOC_NODE* n) {
    if (!n || n->type != YANIM_NODE_STATE_MACHINE) return;
    if (!n->sm.states) {
        n->sm.states = yallocate_aligned(sizeof(ANIM_DOC_STATE) * ANIM_DOC_MAX_STATES, 16, MEMORY_TAG_GAME);
        if (n->sm.states) yzero_memory(n->sm.states, sizeof(ANIM_DOC_STATE) * ANIM_DOC_MAX_STATES);
    }
    if (!n->sm.transitions) {
        n->sm.transitions = yallocate_aligned(sizeof(ANIM_DOC_TRANSITION) * ANIM_DOC_MAX_TRANSITIONS, 16, MEMORY_TAG_GAME);
        if (n->sm.transitions) yzero_memory(n->sm.transitions, sizeof(ANIM_DOC_TRANSITION) * ANIM_DOC_MAX_TRANSITIONS);
    }
}

static void node_free_storage(ANIM_DOC_NODE* n) {
    if (!n || n->type != YANIM_NODE_STATE_MACHINE) return;
    if (n->sm.states) {
        yfree(n->sm.states);
        n->sm.states = 0;
    }
    if (n->sm.transitions) {
        yfree(n->sm.transitions);
        n->sm.transitions = 0;
    }
    n->sm.state_count = 0;
    n->sm.transition_count = 0;
}

static int cmp_blend1d(const void* a, const void* b) {
    const ANIM_DOC_BLEND1D_SAMPLE* sa = a;
    const ANIM_DOC_BLEND1D_SAMPLE* sb = b;
    if (sa->x < sb->x) return -1;
    if (sa->x > sb->x) return 1;
    return 0;
}

static f32 clamp_f32(f32 v, f32 lo, f32 hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void make_unique_name(const char* base, char out_name[ANIM_DOC_NAME_MAX], b8 (*exists_fn)(const void*, const char*), const void* ctx) {
    char clean[ANIM_DOC_NAME_MAX];
    str_copy(clean, sizeof(clean), (base && base[0]) ? base : "item");
    if (!exists_fn(ctx, clean)) {
        str_copy(out_name, ANIM_DOC_NAME_MAX, clean);
        return;
    }
    char candidate[ANIM_DOC_NAME_MAX];
    for (u32 i = 2; i < 10000; ++i) {
        snprintf(candidate, sizeof(candidate), "%.54s_%u", clean, i);
        if (!exists_fn(ctx, candidate)) {
            str_copy(out_name, ANIM_DOC_NAME_MAX, candidate);
            return;
        }
    }
    str_copy(out_name, ANIM_DOC_NAME_MAX, clean);
}
//END helpers

//START Lookup
i32 anim_graph_doc_node_find(const ANIM_GRAPH_DOC* doc, const char* name) {
    if (!doc || !name || !name[0]) return -1;
    for (u32 i = 0; i < doc->node_count; ++i) {
        if (strcmp(doc->nodes[i].name, name) == 0) return (i32)i;
    }
    return -1;
}

i32 anim_graph_doc_param_find(const ANIM_GRAPH_DOC* doc, const char* name) {
    if (!doc || !name || !name[0]) return -1;
    for (u32 i = 0; i < doc->param_count; ++i) {
        if (strcmp(doc->params[i].name, name) == 0) return (i32)i;
    }
    return -1;
}

i32 anim_graph_doc_mask_find(const ANIM_GRAPH_DOC* doc, const char* name) {
    if (!doc || !name || !name[0]) return -1;
    for (u32 i = 0; i < doc->mask_count; ++i) {
        if (strcmp(doc->masks[i].name, name) == 0) return (i32)i;
    }
    return -1;
}

i32 anim_graph_doc_sm_state_find(const ANIM_DOC_NODE* sm_node, const char* name) {
    if (!sm_node || sm_node->type != YANIM_NODE_STATE_MACHINE || !sm_node->sm.states || !name || !name[0]) return -1;
    for (u32 i = 0; i < sm_node->sm.state_count; ++i) {
        if (strcmp(sm_node->sm.states[i].name, name) == 0) return (i32)i;
    }
    return -1;
}

static b8 node_exists_cb(const void* ctx, const char* name) { return anim_graph_doc_node_find(ctx, name) >= 0; }
static b8 param_exists_cb(const void* ctx, const char* name) { return anim_graph_doc_param_find(ctx, name) >= 0; }
static b8 mask_exists_cb(const void* ctx, const char* name) { return anim_graph_doc_mask_find(ctx, name) >= 0; }
static b8 state_exists_cb(const void* ctx, const char* name) { return str_eq(name, "*") || anim_graph_doc_sm_state_find(ctx, name) >= 0; }
//END Lookup

//START Lifecycle
ANIM_GRAPH_DOC* anim_graph_doc_create(void) {
    ANIM_GRAPH_DOC* doc = yallocate_aligned(sizeof(ANIM_GRAPH_DOC), 16, MEMORY_TAG_GAME);
    if (!doc) return 0;
    yzero_memory(doc, sizeof(*doc));
    return doc;
}

void anim_graph_doc_destroy(ANIM_GRAPH_DOC* doc) {
    if (!doc) return;
    for (u32 i = 0; i < doc->node_count; ++i) {
        node_free_storage(&doc->nodes[i]);
    }
    yfree(doc);
}

ANIM_GRAPH_DOC* anim_graph_doc_create_default(ASSET_ID id) {
    ANIM_GRAPH_DOC* doc = anim_graph_doc_create();
    if (!doc) return 0;
    doc->id = id;
    const i32 p = anim_graph_doc_param_add(doc, YANIM_PARAM_FLOAT, "speed");
    if (p >= 0) {
        doc->params[p].min = 0.0f;
        doc->params[p].max = 6.0f;
    }
    const i32 sm = anim_graph_doc_node_add(doc, YANIM_NODE_STATE_MACHINE, "main_sm", (Vector2){{{220.0f, 120.0f}}});
    if (sm >= 0) {
        ANIM_DOC_NODE* sm_node = &doc->nodes[sm];
        const i32 st = anim_graph_doc_sm_state_add(sm_node, "idle", (Vector2){{{280.0f, 160.0f}}});
        if (st >= 0) {
            str_copy(sm_node->sm.states[st].clip, ANIM_DOC_NAME_MAX, "Idle");
            str_copy(sm_node->sm.entry_state, ANIM_DOC_NAME_MAX, "idle");
        }
        str_copy(doc->output_node, ANIM_DOC_NAME_MAX, sm_node->name);
    }
    anim_graph_doc_auto_layout(doc);
    return doc;
}
//END Lifecycle

//START Inputs & Reroutes
u32 anim_graph_doc_input_count(const ANIM_DOC_NODE* n) {
    switch (n->type) {
        case YANIM_NODE_CLIP:          return 0;
        case YANIM_NODE_BLEND_1D:      return n->blend1d.sample_count;
        case YANIM_NODE_BLEND_2D:      return n->blend2d.sample_count;
        case YANIM_NODE_STATE_MACHINE: return n->sm.state_count;
        case YANIM_NODE_LAYERED:       return 2;
        case YANIM_NODE_ADDITIVE:      return 2;
        case YANIM_NODE_SLOT:          return 1;
    }
    return 0;
}

const char* anim_graph_doc_input_target(const ANIM_DOC_NODE* n, u32 sock) {
    switch (n->type) {
        case YANIM_NODE_LAYERED:       return sock == 0 ? n->layered.base_node : sock == 1 ? n->layered.overlay_node : "";
        case YANIM_NODE_ADDITIVE:      return sock == 0 ? n->additive.base_node : sock == 1 ? n->additive.additive_node : "";
        case YANIM_NODE_SLOT:          return sock == 0 ? n->slot.source_node : "";
        case YANIM_NODE_BLEND_1D:      return sock < n->blend1d.sample_count ? n->blend1d.samples[sock].node : "";
        case YANIM_NODE_BLEND_2D:      return sock < n->blend2d.sample_count ? n->blend2d.samples[sock].node : "";
        case YANIM_NODE_STATE_MACHINE: return (n->sm.states && sock < n->sm.state_count) ? n->sm.states[sock].node : "";
        case YANIM_NODE_CLIP:          return "";
    }
    return "";
}

// The source of a reroute's wire must still be there. Inputs can have got another number, as samples are kept in order.
void anim_graph_doc_reroutes_update(ANIM_GRAPH_DOC* doc) {
    if (!doc) return;
    u32 kept = 0;
    for (u32 i = 0; i < doc->reroute_count; ++i) {
        ANIM_DOC_REROUTE reroute = doc->reroutes[i];
        b8 is_used = false;
        if (!reroute.to[0]) {
            is_used = strcmp(doc->output_node, reroute.from) == 0;
        } else {
            const i32 to = anim_graph_doc_node_find(doc, reroute.to);
            if (to < 0) continue;
            const u32 count = anim_graph_doc_input_count(&doc->nodes[to]);
            is_used = reroute.to_socket < count && strcmp(anim_graph_doc_input_target(&doc->nodes[to], reroute.to_socket), reroute.from) == 0;
            for (u32 s = 0; s < count && !is_used; ++s) {
                if (strcmp(anim_graph_doc_input_target(&doc->nodes[to], s), reroute.from) != 0) continue;
                reroute.to_socket = s;
                is_used = true;
            }
        }
        if (is_used && anim_graph_doc_node_find(doc, reroute.from) >= 0) doc->reroutes[kept++] = reroute;
    }
    doc->reroute_count = kept;
}

b8 anim_graph_doc_reroute_insert(ANIM_GRAPH_DOC* doc, const ANIM_DOC_REROUTE* reroute, u32 index) {
    if (!doc || !reroute || doc->reroute_count >= ANIM_DOC_MAX_REROUTES) return false;
    u32 at = 0, before = 0;
    while (at < doc->reroute_count && !(strcmp(doc->reroutes[at].to, reroute->to) == 0 && doc->reroutes[at].to_socket == reroute->to_socket && before++ == index)) ++at;
    for (u32 i = doc->reroute_count++; i > at; --i) doc->reroutes[i] = doc->reroutes[i - 1];
    doc->reroutes[at] = *reroute;
    return true;
}

b8 anim_graph_doc_reroutes_remove(ANIM_GRAPH_DOC* doc, b8 only_selected) {
    if (!doc) return false;
    const u32 count = doc->reroute_count;
    u32 kept = 0;
    for (u32 i = 0; i < count; ++i) if (only_selected && !doc->reroutes[i].selected) doc->reroutes[kept++] = doc->reroutes[i];
    doc->reroute_count = kept;
    return kept != count;
}
//END Inputs & Reroutes

//START Parsing & Writing
ANIM_GRAPH_DOC* anim_graph_doc_parse(const char* text, u64 length, const char* source_name) {
    if (!text) return 0;
    YTEXT* yt = ytext_parse(text, length, source_name ? source_name : "anim_graph", false);
    if (!yt) return 0;
    ANIM_GRAPH_DOC* doc = anim_graph_doc_create();
    if (!doc) {
        ytext_destroy(yt);
        return 0;
    }

    const YTEXT_TABLE* root = ytext_root(yt);
    doc->id = ytext_get_id(root, "id");
    str_copy(doc->output_node, ANIM_DOC_NAME_MAX, ytext_get_string(root, "output", ""));
    doc->root_motion_mode = yanim_root_motion_mode_parse(ytext_get_string(root, "root_motion", "off"));
    str_copy(doc->root_joint, ANIM_DOC_NAME_MAX, ytext_get_string(root, "root_joint", ""));
    doc->has_output_pos = read_pos2(root, "output_pos", &doc->output_pos);
    const YTEXT_VALUE* reroutes = ytext_get(root, "reroutes");
    for (u32 i = 0; reroutes && reroutes->type == YTEXT_TYPE_ARRAY && i < reroutes->count && doc->reroute_count < ANIM_DOC_MAX_REROUTES; ++i) {
        if (reroutes->items[i].type != YTEXT_TYPE_TABLE) continue;
        const YTEXT_TABLE* table = reroutes->items[i].table;
        ANIM_DOC_REROUTE* reroute = &doc->reroutes[doc->reroute_count];
        str_copy(reroute->from, ANIM_DOC_NAME_MAX, ytext_get_string(table, "from", ""));
        str_copy(reroute->to, ANIM_DOC_NAME_MAX, ytext_get_string(table, "to", ""));
        reroute->to_socket = (u32)ytext_get_u64(table, "socket", 0);
        if (read_pos2(table, "at", &reroute->pos)) ++doc->reroute_count;
    }

    // Pass 1: params, masks, nodes.
    const YTEXT_SECTION* node_secs[ANIM_DOC_MAX_NODES] = {0};
    for (YTEXT_SECTION* sec = ytext_sections(yt); sec; sec = sec->next) {
        if (strcmp(sec->name, "param") == 0 && doc->param_count < ANIM_DOC_MAX_PARAMS) {
            ANIM_DOC_PARAM* p = &doc->params[doc->param_count++];
            str_copy(p->name, ANIM_DOC_NAME_MAX, ytext_get_string(&sec->attributes, "name", ""));
            p->type = param_type_parse(ytext_get_string(&sec->values, "type", "float"));
            if (p->type == YANIM_PARAM_FLOAT) p->default_value.f = (f32)ytext_get_f64(&sec->values, "default", 0.0);
            else if (p->type == YANIM_PARAM_BOOL) p->default_value.b = ytext_get_b8(&sec->values, "default", false);
            else if (p->type == YANIM_PARAM_INT) p->default_value.i = (i32)ytext_get_i64(&sec->values, "default", 0);
            p->min = (f32)ytext_get_f64(&sec->values, "min", 0.0);
            p->max = (f32)ytext_get_f64(&sec->values, "max", 0.0);
        } else if (strcmp(sec->name, "mask") == 0 && doc->mask_count < ANIM_DOC_MAX_MASKS) {
            ANIM_DOC_MASK* m = &doc->masks[doc->mask_count++];
            str_copy(m->name, ANIM_DOC_NAME_MAX, ytext_get_string(&sec->attributes, "name", ""));
            const YTEXT_VALUE* arr = ytext_get(&sec->values, "rules");
            if (arr && arr->type == YTEXT_TYPE_ARRAY) {
                for (u32 i = 0; i < arr->count && m->rule_count < ANIM_DOC_MAX_MASK_RULES; ++i) {
                    if (arr->items[i].type != YTEXT_TYPE_TABLE) continue;
                    const YTEXT_TABLE* rt = arr->items[i].table;
                    ANIM_DOC_MASK_RULE* r = &m->rules[m->rule_count++];
                    str_copy(r->joint, ANIM_DOC_NAME_MAX, ytext_get_string(rt, "joint", ""));
                    r->weight = (f32)ytext_get_f64(rt, "weight", 1.0);
                    r->fade_depth = (u8)ytext_get_u64(rt, "fade_depth", 0);
                    r->include_children = ytext_get_b8(rt, "include_children", true);
                }
            }
        } else if (strcmp(sec->name, "node") == 0 && doc->node_count < ANIM_DOC_MAX_NODES) {
            const u32 idx = doc->node_count++;
            ANIM_DOC_NODE* n = &doc->nodes[idx];
            node_secs[idx] = sec;
            str_copy(n->name, ANIM_DOC_NAME_MAX, ytext_get_string(&sec->attributes, "name", ""));
            n->type = node_type_parse(ytext_get_string(&sec->attributes, "type", "clip"));
            n->has_pos = read_pos2(&sec->values, "editor_pos", &n->pos);
            if (n->type == YANIM_NODE_STATE_MACHINE) {
                sm_alloc_storage(n);
                n->sm.has_any_pos = read_pos2(&sec->values, "any_pos", &n->sm.any_state_pos);
            }
        }
    }

    // Pass 2: node bodies.
    for (u32 i = 0; i < doc->node_count; ++i) {
        ANIM_DOC_NODE* n = &doc->nodes[i];
        const YTEXT_TABLE* v = &node_secs[i]->values;
        n->event_policy = strcmp(ytext_get_string(v, "events", "leader"), "all") == 0 ? YANIM_EVENT_ALL : YANIM_EVENT_LEADER;
        str_copy(n->sync_group, ANIM_DOC_NAME_MAX, ytext_get_string(v, "sync_group", ""));
        const YTEXT_VALUE* m_arr = ytext_get(v, "sync_markers");
        if (m_arr && m_arr->type == YTEXT_TYPE_ARRAY) {
            for (u32 k = 0; k < m_arr->count && n->marker_count < ANIM_DOC_MAX_MARKERS; ++k) {
                if (m_arr->items[k].type == YTEXT_TYPE_STRING && m_arr->items[k].string[0]) {
                    str_copy(n->markers[n->marker_count++], ANIM_DOC_NAME_MAX, m_arr->items[k].string);
                }
            }
        }
        switch (n->type) {
            case YANIM_NODE_CLIP:
                str_copy(n->clip.clip, ANIM_DOC_NAME_MAX, ytext_get_string(v, "clip", ""));
                n->clip.loop = ytext_get_b8(v, "loop", true);
                n->clip.speed = (f32)ytext_get_f64(v, "speed", 1.0);
                if (n->clip.speed == 0.0f) n->clip.speed = 1.0f;
                str_copy(n->clip.speed_param, ANIM_DOC_NAME_MAX, ytext_get_string(v, "speed_param", ""));
                n->clip.distance_mode = yanim_distance_match_mode_parse(ytext_get_string(v, "distance_mode", "none"));
                str_copy(n->clip.distance_param, ANIM_DOC_NAME_MAX, ytext_get_string(v, "distance_param", ""));
                n->clip.min_rate = (f32)ytext_get_f64(v, "min_rate", 0.0);
                n->clip.max_rate = (f32)ytext_get_f64(v, "max_rate", 0.0);
                break;
            case YANIM_NODE_BLEND_1D: {
                str_copy(n->blend1d.param, ANIM_DOC_NAME_MAX, ytext_get_string(v, "param", ""));
                const YTEXT_VALUE* arr = ytext_get(v, "samples");
                if (arr && arr->type == YTEXT_TYPE_ARRAY) {
                    for (u32 k = 0; k < arr->count && n->blend1d.sample_count < ANIM_DOC_MAX_SAMPLES; ++k) {
                        if (arr->items[k].type != YTEXT_TYPE_TABLE) continue;
                        const YTEXT_TABLE* st = arr->items[k].table;
                        ANIM_DOC_BLEND1D_SAMPLE* s = &n->blend1d.samples[n->blend1d.sample_count++];
                        s->x = (f32)ytext_get_f64(st, "x", 0.0);
                        str_copy(s->node, ANIM_DOC_NAME_MAX, ytext_get_string(st, "node", ""));
                        if (!s->node[0]) str_copy(s->clip, ANIM_DOC_NAME_MAX, ytext_get_string(st, "clip", ""));
                        s->speed = (f32)ytext_get_f64(st, "speed", 1.0);
                        if (s->speed == 0.0f) s->speed = 1.0f;
                    }
                    if (n->blend1d.sample_count > 1) qsort(n->blend1d.samples, n->blend1d.sample_count, sizeof(ANIM_DOC_BLEND1D_SAMPLE), cmp_blend1d);
                }
                break;
            }
            case YANIM_NODE_BLEND_2D: {
                str_copy(n->blend2d.param_x, ANIM_DOC_NAME_MAX, ytext_get_string(v, "param_x", ""));
                str_copy(n->blend2d.param_y, ANIM_DOC_NAME_MAX, ytext_get_string(v, "param_y", ""));
                n->blend2d.mode = strcmp(ytext_get_string(v, "mode", "directional"), "cartesian") == 0 ? YANIM_BLEND2D_CARTESIAN : YANIM_BLEND2D_DIRECTIONAL;
                const YTEXT_VALUE* arr = ytext_get(v, "samples");
                if (arr && arr->type == YTEXT_TYPE_ARRAY) {
                    for (u32 k = 0; k < arr->count && n->blend2d.sample_count < ANIM_DOC_MAX_SAMPLES; ++k) {
                        if (arr->items[k].type != YTEXT_TYPE_TABLE) continue;
                        const YTEXT_TABLE* st = arr->items[k].table;
                        ANIM_DOC_BLEND2D_SAMPLE* s = &n->blend2d.samples[n->blend2d.sample_count++];
                        s->x = (f32)ytext_get_f64(st, "x", 0.0);
                        s->y = (f32)ytext_get_f64(st, "y", 0.0);
                        str_copy(s->node, ANIM_DOC_NAME_MAX, ytext_get_string(st, "node", ""));
                        if (!s->node[0]) str_copy(s->clip, ANIM_DOC_NAME_MAX, ytext_get_string(st, "clip", ""));
                        s->speed = (f32)ytext_get_f64(st, "speed", 1.0);
                        if (s->speed == 0.0f) s->speed = 1.0f;
                    }
                }
                break;
            }
            case YANIM_NODE_STATE_MACHINE:
                str_copy(n->sm.entry_state, ANIM_DOC_NAME_MAX, ytext_get_string(v, "entry", ""));
                break;
            case YANIM_NODE_LAYERED:
                str_copy(n->layered.base_node, ANIM_DOC_NAME_MAX, ytext_get_string(v, "base", ""));
                str_copy(n->layered.overlay_node, ANIM_DOC_NAME_MAX, ytext_get_string(v, "overlay", ""));
                str_copy(n->layered.mask, ANIM_DOC_NAME_MAX, ytext_get_string(v, "mask", ""));
                n->layered.weight = clamp_f32((f32)ytext_get_f64(v, "weight", 1.0), 0.0f, 1.0f);
                str_copy(n->layered.weight_param, ANIM_DOC_NAME_MAX, ytext_get_string(v, "weight_param", ""));
                n->layered.additive_space = additive_parse(ytext_get_string(v, "additive", "none"));
                n->layered.ref_pose = strcmp(ytext_get_string(v, "ref_pose", "rest"), "clip_start") == 0 ? YANIM_REF_CLIP_START : YANIM_REF_REST;
                break;
            case YANIM_NODE_ADDITIVE:
                str_copy(n->additive.base_node, ANIM_DOC_NAME_MAX, ytext_get_string(v, "base", ""));
                str_copy(n->additive.additive_node, ANIM_DOC_NAME_MAX, ytext_get_string(v, "additive", ""));
                str_copy(n->additive.ref_clip, ANIM_DOC_NAME_MAX, ytext_get_string(v, "ref_clip", ""));
                n->additive.space = additive_parse(ytext_get_string(v, "space", "local"));
                if (n->additive.space == YANIM_ADDITIVE_NONE) n->additive.space = YANIM_ADDITIVE_LOCAL;
                n->additive.weight = clamp_f32((f32)ytext_get_f64(v, "weight", 1.0), 0.0f, 1.0f);
                str_copy(n->additive.weight_param, ANIM_DOC_NAME_MAX, ytext_get_string(v, "weight_param", ""));
                str_copy(n->additive.mask, ANIM_DOC_NAME_MAX, ytext_get_string(v, "mask", ""));
                break;
            case YANIM_NODE_SLOT: {
                const char* slot_s = ytext_get_string(v, "slot", "");
                str_copy(n->slot.slot_name, ANIM_DOC_NAME_MAX, slot_s[0] ? slot_s : n->name);
                str_copy(n->slot.source_node, ANIM_DOC_NAME_MAX, ytext_get_string(v, "source", ""));
                str_copy(n->slot.mask, ANIM_DOC_NAME_MAX, ytext_get_string(v, "mask", ""));
                n->slot.blend_in = (f32)ytext_get_f64(v, "blend_in", 0.1);
                n->slot.blend_out = (f32)ytext_get_f64(v, "blend_out", 0.15);
                n->slot.additive_space = additive_parse(ytext_get_string(v, "additive", "none"));
                n->slot.ref_pose = strcmp(ytext_get_string(v, "ref_pose", "rest"), "clip_start") == 0 ? YANIM_REF_CLIP_START : YANIM_REF_REST;
                break;
            }
        }
    }

    // Pass 3: states and transitions.
    for (YTEXT_SECTION* sec = ytext_sections(yt); sec; sec = sec->next) {
        if (strcmp(sec->name, "state") == 0) {
            const i32 sm_idx = anim_graph_doc_node_find(doc, ytext_get_string(&sec->attributes, "machine", ""));
            if (sm_idx < 0 || doc->nodes[sm_idx].type != YANIM_NODE_STATE_MACHINE || !doc->nodes[sm_idx].sm.states) continue;
            ANIM_DOC_NODE* sm = &doc->nodes[sm_idx];
            if (sm->sm.state_count >= ANIM_DOC_MAX_STATES) continue;
            ANIM_DOC_STATE* st = &sm->sm.states[sm->sm.state_count++];
            str_copy(st->name, ANIM_DOC_NAME_MAX, ytext_get_string(&sec->attributes, "name", ""));
            str_copy(st->node, ANIM_DOC_NAME_MAX, ytext_get_string(&sec->values, "node", ""));
            if (!st->node[0]) str_copy(st->clip, ANIM_DOC_NAME_MAX, ytext_get_string(&sec->values, "clip", ""));
            st->loop = ytext_get_b8(&sec->values, "loop", true);
            st->speed = (f32)ytext_get_f64(&sec->values, "speed", 1.0);
            if (st->speed == 0.0f) st->speed = 1.0f;
            str_copy(st->sync_group, ANIM_DOC_NAME_MAX, ytext_get_string(&sec->values, "sync_group", ""));
            st->distance_mode = yanim_distance_match_mode_parse(ytext_get_string(&sec->values, "distance_mode", "none"));
            str_copy(st->distance_param, ANIM_DOC_NAME_MAX, ytext_get_string(&sec->values, "distance_param", ""));
            st->min_rate = (f32)ytext_get_f64(&sec->values, "min_rate", 0.0);
            st->max_rate = (f32)ytext_get_f64(&sec->values, "max_rate", 0.0);
            st->has_pos = read_pos2(&sec->values, "editor_pos", &st->pos);
        } else if (strcmp(sec->name, "transition") == 0) {
            const i32 sm_idx = anim_graph_doc_node_find(doc, ytext_get_string(&sec->attributes, "machine", ""));
            if (sm_idx < 0 || doc->nodes[sm_idx].type != YANIM_NODE_STATE_MACHINE || !doc->nodes[sm_idx].sm.transitions) continue;
            ANIM_DOC_NODE* sm = &doc->nodes[sm_idx];
            if (sm->sm.transition_count >= ANIM_DOC_MAX_TRANSITIONS) continue;
            ANIM_DOC_TRANSITION* tr = &sm->sm.transitions[sm->sm.transition_count++];
            str_copy(tr->from_state, ANIM_DOC_NAME_MAX, ytext_get_string(&sec->attributes, "from", "*"));
            str_copy(tr->to_state, ANIM_DOC_NAME_MAX, ytext_get_string(&sec->attributes, "to", ""));
            tr->duration = (f32)ytext_get_f64(&sec->values, "duration", 0.15);
            tr->blend_mode = strcmp(ytext_get_string(&sec->values, "blend", "dead_blend"), "crossfade") == 0 ? YANIM_TRANSITION_CROSSFADE : YANIM_TRANSITION_DEAD_BLEND;
            tr->priority = (i16)ytext_get_i64(&sec->values, "priority", 0);
            const YTEXT_VALUE* exit_v = ytext_get(&sec->values, "exit_time");
            tr->has_exit_time = exit_v != 0;
            tr->exit_time = tr->has_exit_time ? (f32)ytext_get_f64(&sec->values, "exit_time", 1.0) : 0.0f;
            tr->sync_phase = ytext_get_b8(&sec->values, "sync_phase", false);
            tr->can_transition_to_self = ytext_get_b8(&sec->values, "to_self", false);
            const YTEXT_VALUE* carr = ytext_get(&sec->values, "conditions");
            if (carr && carr->type == YTEXT_TYPE_ARRAY) {
                for (u32 k = 0; k < carr->count && tr->cond_count < ANIM_DOC_MAX_CONDS; ++k) {
                    if (carr->items[k].type != YTEXT_TYPE_TABLE) continue;
                    const YTEXT_TABLE* ct = carr->items[k].table;
                    ANIM_DOC_COND* c = &tr->conds[tr->cond_count++];
                    str_copy(c->param, ANIM_DOC_NAME_MAX, ytext_get_string(ct, "param", ""));
                    c->op = cmp_op_parse(ytext_get_string(ct, "op", "eq"));
                    const i32 pid = anim_graph_doc_param_find(doc, c->param);
                    if (pid >= 0) {
                        if (doc->params[pid].type == YANIM_PARAM_FLOAT) c->value.f = (f32)ytext_get_f64(ct, "value", 0.0);
                        else if (doc->params[pid].type == YANIM_PARAM_INT) c->value.i = (i32)ytext_get_i64(ct, "value", 0);
                        else if (doc->params[pid].type == YANIM_PARAM_BOOL) c->value.b = ytext_get_b8(ct, "value", false);
                    } else {
                        c->value.f = (f32)ytext_get_f64(ct, "value", 0.0);
                    }
                }
            }
        }
    }

    ytext_destroy(yt);

    // Fill missing positions via deterministic auto-layout.
    b8 missing_pose = !doc->has_output_pos;
    for (u32 i = 0; i < doc->node_count; ++i) {
        if (!doc->nodes[i].has_pos) missing_pose = true;
        if (doc->nodes[i].type == YANIM_NODE_STATE_MACHINE && doc->nodes[i].sm.states) {
            b8 missing_sm = !doc->nodes[i].sm.has_any_pos;
            for (u32 s = 0; s < doc->nodes[i].sm.state_count; ++s) {
                if (!doc->nodes[i].sm.states[s].has_pos) missing_sm = true;
            }
            if (missing_sm) anim_graph_doc_sm_auto_layout(&doc->nodes[i]);
        }
    }
    if (missing_pose) {
        Vector2 saved_pos[ANIM_DOC_MAX_NODES];
        b8 saved_has[ANIM_DOC_MAX_NODES];
        const Vector2 saved_out = doc->output_pos;
        const b8 saved_has_out = doc->has_output_pos;
        for (u32 i = 0; i < doc->node_count; ++i) {
            saved_pos[i] = doc->nodes[i].pos;
            saved_has[i] = doc->nodes[i].has_pos;
        }
        anim_graph_doc_auto_layout(doc);
        // Preserve positions that were explicitly stored in the file.
        if (saved_has_out) {
            doc->output_pos = saved_out;
            doc->has_output_pos = true;
        }
        for (u32 i = 0; i < doc->node_count; ++i) {
            if (saved_has[i]) {
                doc->nodes[i].pos = saved_pos[i];
                doc->nodes[i].has_pos = true;
            }
        }
    }
    return doc;
}

static void sb_append_str(STR_BUF* sb, const char* s) {
    if (s) sb_append_raw(sb, s, (u32)strlen(s));
}

static void sb_append_kv_str(STR_BUF* sb, const char* key, const char* val) {
    sb_printf(sb, "%s = ", key);
    sb_append_quoted(sb, val);
    sb_append_str(sb, "\n");
}

char* anim_graph_doc_write(const ANIM_GRAPH_DOC* doc, b8 include_layout, u64* out_length) {
    if (!doc) return 0;
    STR_BUF sb = {0};
    sb_printf(&sb, "!version = 1\n");
    if (asset_id_is_valid(doc->id)) {
        char id_str[UUID_TEXT_SIZE];
        asset_id_to_string(doc->id, id_str);
        sb_append_kv_str(&sb, "id", id_str);
    }
    if (doc->output_node[0]) sb_append_kv_str(&sb, "output", doc->output_node);
    if (include_layout && doc->has_output_pos) {
        sb_printf(&sb, "output_pos = [%d, %d]\n", (i32)lroundf(doc->output_pos.x), (i32)lroundf(doc->output_pos.y));
    }
    if (include_layout && doc->reroute_count) {
        sb_append_str(&sb, "reroutes = [");
        for (u32 i = 0; i < doc->reroute_count; ++i) {
            const ANIM_DOC_REROUTE* reroute = &doc->reroutes[i];
            sb_printf(&sb, "%s{ at = [%d, %d], from = ", i ? ", " : "", (i32)lroundf(reroute->pos.x), (i32)lroundf(reroute->pos.y));
            sb_append_quoted(&sb, reroute->from);
            sb_printf(&sb, ", socket = %u, to = ", reroute->to_socket);
            sb_append_quoted(&sb, reroute->to);
            sb_append_str(&sb, " }");
        }
        sb_append_str(&sb, "]\n");
    }
    if (doc->root_joint[0]) sb_append_kv_str(&sb, "root_joint", doc->root_joint);
    if (doc->root_motion_mode != YANIM_ROOT_MOTION_OFF) {
        sb_append_kv_str(&sb, "root_motion", yanim_root_motion_mode_name(doc->root_motion_mode));
    }

    for (u32 i = 0; i < doc->param_count; ++i) {
        const ANIM_DOC_PARAM* p = &doc->params[i];
        sb_append_str(&sb, "\n[param name=");
        sb_append_quoted(&sb, p->name);
        sb_append_str(&sb, "]\n");
        if (p->type == YANIM_PARAM_FLOAT && p->default_value.f != 0.0f) sb_printf(&sb, "default = %.6g\n", (f64)p->default_value.f);
        if (p->type == YANIM_PARAM_BOOL && p->default_value.b) sb_printf(&sb, "default = true\n");
        if (p->type == YANIM_PARAM_INT && p->default_value.i != 0) sb_printf(&sb, "default = %d\n", p->default_value.i);
        if (p->min != 0.0f || p->max != 0.0f) sb_printf(&sb, "max = %.6g\nmin = %.6g\n", (f64)p->max, (f64)p->min);
        sb_append_kv_str(&sb, "type", param_type_str(p->type));
    }

    for (u32 i = 0; i < doc->mask_count; ++i) {
        const ANIM_DOC_MASK* m = &doc->masks[i];
        sb_append_str(&sb, "\n[mask name=");
        sb_append_quoted(&sb, m->name);
        sb_append_str(&sb, "]\nrules = [");
        for (u32 k = 0; k < m->rule_count; ++k) {
            const ANIM_DOC_MASK_RULE* r = &m->rules[k];
            sb_printf(&sb, "%s{ fade_depth = %u, include_children = %s, joint = ", k ? ", " : "", (u32)r->fade_depth, r->include_children ? "true" : "false");
            sb_append_quoted(&sb, r->joint);
            sb_printf(&sb, ", weight = %.6g }", (f64)r->weight);
        }
        sb_append_str(&sb, "]\n");
    }

    for (u32 i = 0; i < doc->node_count; ++i) {
        const ANIM_DOC_NODE* n = &doc->nodes[i];
        sb_append_str(&sb, "\n[node name=");
        sb_append_quoted(&sb, n->name);
        sb_append_str(&sb, " type=");
        sb_append_quoted(&sb, node_type_str(n->type));
        sb_append_str(&sb, "]\n");
        if (include_layout && n->type == YANIM_NODE_STATE_MACHINE && n->sm.has_any_pos) {
            sb_printf(&sb, "any_pos = [%d, %d]\n", (i32)lroundf(n->sm.any_state_pos.x), (i32)lroundf(n->sm.any_state_pos.y));
        }
        if (include_layout && n->has_pos) {
            sb_printf(&sb, "editor_pos = [%d, %d]\n", (i32)lroundf(n->pos.x), (i32)lroundf(n->pos.y));
        }
        if (n->event_policy == YANIM_EVENT_ALL) sb_append_kv_str(&sb, "events", "all");
        if (n->sync_group[0]) sb_append_kv_str(&sb, "sync_group", n->sync_group);
        if (n->marker_count) {
            sb_append_str(&sb, "sync_markers = [");
            for (u32 k = 0; k < n->marker_count; ++k) {
                if (k) sb_append_str(&sb, ", ");
                sb_append_quoted(&sb, n->markers[k]);
            }
            sb_append_str(&sb, "]\n");
        }
        switch (n->type) {
            case YANIM_NODE_CLIP:
                if (n->clip.clip[0]) sb_append_kv_str(&sb, "clip", n->clip.clip);
                if (n->clip.distance_mode != YANIM_DIST_MATCH_NONE) sb_append_kv_str(&sb, "distance_mode", yanim_distance_match_mode_name(n->clip.distance_mode));
                if (n->clip.distance_param[0]) sb_append_kv_str(&sb, "distance_param", n->clip.distance_param);
                if (!n->clip.loop) sb_printf(&sb, "loop = false\n");
                if (n->clip.max_rate > 0.0f) sb_printf(&sb, "max_rate = %.6g\n", (f64)n->clip.max_rate);
                if (n->clip.min_rate > 0.0f) sb_printf(&sb, "min_rate = %.6g\n", (f64)n->clip.min_rate);
                if (n->clip.speed != 1.0f) sb_printf(&sb, "speed = %.6g\n", (f64)n->clip.speed);
                if (n->clip.speed_param[0]) sb_append_kv_str(&sb, "speed_param", n->clip.speed_param);
                break;
            case YANIM_NODE_BLEND_1D:
                if (n->blend1d.param[0]) sb_append_kv_str(&sb, "param", n->blend1d.param);
                sb_append_str(&sb, "samples = [");
                for (u32 k = 0; k < n->blend1d.sample_count; ++k) {
                    const ANIM_DOC_BLEND1D_SAMPLE* s = &n->blend1d.samples[k];
                    sb_printf(&sb, "%s{ ", k ? ", " : "");
                    if (s->node[0]) {
                        sb_append_str(&sb, "node = ");
                        sb_append_quoted(&sb, s->node);
                        sb_append_str(&sb, ", ");
                    } else if (s->clip[0]) {
                        sb_append_str(&sb, "clip = ");
                        sb_append_quoted(&sb, s->clip);
                        sb_append_str(&sb, ", ");
                    }
                    if (s->speed != 1.0f && s->speed != 0.0f) sb_printf(&sb, "speed = %.6g, ", (f64)s->speed);
                    sb_printf(&sb, "x = %.6g }", (f64)s->x);
                }
                sb_append_str(&sb, "]\n");
                break;
            case YANIM_NODE_BLEND_2D:
                sb_append_kv_str(&sb, "mode", n->blend2d.mode == YANIM_BLEND2D_CARTESIAN ? "cartesian" : "directional");
                if (n->blend2d.param_x[0]) sb_append_kv_str(&sb, "param_x", n->blend2d.param_x);
                if (n->blend2d.param_y[0]) sb_append_kv_str(&sb, "param_y", n->blend2d.param_y);
                sb_append_str(&sb, "samples = [");
                for (u32 k = 0; k < n->blend2d.sample_count; ++k) {
                    const ANIM_DOC_BLEND2D_SAMPLE* s = &n->blend2d.samples[k];
                    sb_printf(&sb, "%s{ ", k ? ", " : "");
                    if (s->node[0]) {
                        sb_append_str(&sb, "node = ");
                        sb_append_quoted(&sb, s->node);
                        sb_append_str(&sb, ", ");
                    } else if (s->clip[0]) {
                        sb_append_str(&sb, "clip = ");
                        sb_append_quoted(&sb, s->clip);
                        sb_append_str(&sb, ", ");
                    }
                    if (s->speed != 1.0f && s->speed != 0.0f) sb_printf(&sb, "speed = %.6g, ", (f64)s->speed);
                    sb_printf(&sb, "x = %.6g, y = %.6g }", (f64)s->x, (f64)s->y);
                }
                sb_append_str(&sb, "]\n");
                break;
            case YANIM_NODE_STATE_MACHINE:
                if (n->sm.entry_state[0]) sb_append_kv_str(&sb, "entry", n->sm.entry_state);
                break;
            case YANIM_NODE_LAYERED:
                if (n->layered.additive_space != YANIM_ADDITIVE_NONE) sb_append_kv_str(&sb, "additive", additive_str(n->layered.additive_space));
                if (n->layered.base_node[0]) sb_append_kv_str(&sb, "base", n->layered.base_node);
                if (n->layered.mask[0]) sb_append_kv_str(&sb, "mask", n->layered.mask);
                if (n->layered.overlay_node[0]) sb_append_kv_str(&sb, "overlay", n->layered.overlay_node);
                if (n->layered.ref_pose == YANIM_REF_CLIP_START) sb_append_kv_str(&sb, "ref_pose", "clip_start");
                if (n->layered.weight != 1.0f) sb_printf(&sb, "weight = %.6g\n", (f64)n->layered.weight);
                if (n->layered.weight_param[0]) sb_append_kv_str(&sb, "weight_param", n->layered.weight_param);
                break;
            case YANIM_NODE_ADDITIVE:
                if (n->additive.additive_node[0]) sb_append_kv_str(&sb, "additive", n->additive.additive_node);
                if (n->additive.base_node[0]) sb_append_kv_str(&sb, "base", n->additive.base_node);
                if (n->additive.mask[0]) sb_append_kv_str(&sb, "mask", n->additive.mask);
                if (n->additive.ref_clip[0]) sb_append_kv_str(&sb, "ref_clip", n->additive.ref_clip);
                sb_append_kv_str(&sb, "space", additive_str(n->additive.space));
                if (n->additive.weight != 1.0f) sb_printf(&sb, "weight = %.6g\n", (f64)n->additive.weight);
                if (n->additive.weight_param[0]) sb_append_kv_str(&sb, "weight_param", n->additive.weight_param);
                break;
            case YANIM_NODE_SLOT:
                if (n->slot.additive_space != YANIM_ADDITIVE_NONE) sb_append_kv_str(&sb, "additive", additive_str(n->slot.additive_space));
                sb_printf(&sb, "blend_in = %.6g\nblend_out = %.6g\n", (f64)n->slot.blend_in, (f64)n->slot.blend_out);
                if (n->slot.mask[0]) sb_append_kv_str(&sb, "mask", n->slot.mask);
                if (n->slot.ref_pose == YANIM_REF_CLIP_START) sb_append_kv_str(&sb, "ref_pose", "clip_start");
                sb_append_kv_str(&sb, "slot", n->slot.slot_name[0] ? n->slot.slot_name : n->name);
                if (n->slot.source_node[0]) sb_append_kv_str(&sb, "source", n->slot.source_node);
                break;
        }
    }

    for (u32 ni = 0; ni < doc->node_count; ++ni) {
        const ANIM_DOC_NODE* n = &doc->nodes[ni];
        if (n->type != YANIM_NODE_STATE_MACHINE) continue;
        for (u32 s = 0; n->sm.states && s < n->sm.state_count; ++s) {
            const ANIM_DOC_STATE* st = &n->sm.states[s];
            sb_append_str(&sb, "\n[state machine=");
            sb_append_quoted(&sb, n->name);
            sb_append_str(&sb, " name=");
            sb_append_quoted(&sb, st->name);
            sb_append_str(&sb, "]\n");
            if (st->node[0]) sb_append_kv_str(&sb, "node", st->node);
            else if (st->clip[0]) sb_append_kv_str(&sb, "clip", st->clip);
            if (st->distance_mode != YANIM_DIST_MATCH_NONE) sb_append_kv_str(&sb, "distance_mode", yanim_distance_match_mode_name(st->distance_mode));
            if (st->distance_param[0]) sb_append_kv_str(&sb, "distance_param", st->distance_param);
            if (include_layout && st->has_pos) {
                sb_printf(&sb, "editor_pos = [%d, %d]\n", (i32)lroundf(st->pos.x), (i32)lroundf(st->pos.y));
            }
            if (!st->loop) sb_printf(&sb, "loop = false\n");
            if (st->max_rate > 0.0f) sb_printf(&sb, "max_rate = %.6g\n", (f64)st->max_rate);
            if (st->min_rate > 0.0f) sb_printf(&sb, "min_rate = %.6g\n", (f64)st->min_rate);
            if (st->speed != 1.0f && st->speed != 0.0f) sb_printf(&sb, "speed = %.6g\n", (f64)st->speed);
            if (st->sync_group[0]) sb_append_kv_str(&sb, "sync_group", st->sync_group);
        }
        for (u32 t = 0; n->sm.transitions && t < n->sm.transition_count; ++t) {
            const ANIM_DOC_TRANSITION* tr = &n->sm.transitions[t];
            sb_append_str(&sb, "\n[transition machine=");
            sb_append_quoted(&sb, n->name);
            sb_append_str(&sb, " from=");
            sb_append_quoted(&sb, tr->from_state[0] ? tr->from_state : "*");
            sb_append_str(&sb, " to=");
            sb_append_quoted(&sb, tr->to_state);
            sb_append_str(&sb, "]\n");
            if (tr->blend_mode == YANIM_TRANSITION_CROSSFADE) sb_append_kv_str(&sb, "blend", "crossfade");
            if (tr->cond_count) {
                sb_append_str(&sb, "conditions = [");
                for (u32 k = 0; k < tr->cond_count; ++k) {
                    const ANIM_DOC_COND* c = &tr->conds[k];
                    const i32 pid = anim_graph_doc_param_find(doc, c->param);
                    const E_YANIM_PARAM_TYPE pt = pid >= 0 ? doc->params[pid].type : YANIM_PARAM_FLOAT;
                    sb_printf(&sb, "%s{ op = ", k ? ", " : "");
                    sb_append_quoted(&sb, cmp_op_str(c->op));
                    sb_append_str(&sb, ", param = ");
                    sb_append_quoted(&sb, c->param);
                    if (c->op != YANIM_CMP_TRIGGERED && c->op != YANIM_CMP_IS_TRUE && c->op != YANIM_CMP_IS_FALSE) {
                        if (pt == YANIM_PARAM_FLOAT) sb_printf(&sb, ", value = %.6g", (f64)c->value.f);
                        else if (pt == YANIM_PARAM_INT) sb_printf(&sb, ", value = %d", c->value.i);
                        else if (pt == YANIM_PARAM_BOOL) sb_printf(&sb, ", value = %s", c->value.b ? "true" : "false");
                    }
                    sb_append_str(&sb, " }");
                }
                sb_append_str(&sb, "]\n");
            }
            sb_printf(&sb, "duration = %.6g\n", (f64)tr->duration);
            if (tr->has_exit_time) sb_printf(&sb, "exit_time = %.6g\n", (f64)tr->exit_time);
            if (tr->priority) sb_printf(&sb, "priority = %d\n", (i32)tr->priority);
            if (tr->sync_phase) sb_printf(&sb, "sync_phase = true\n");
            if (tr->can_transition_to_self) sb_printf(&sb, "to_self = true\n");
        }
    }

    if (sb.oom || !sb.data) {
        if (sb.data) yfree(sb.data);
        return 0;
    }
    YTEXT* canonical = ytext_parse(sb.data, sb.len, "anim_graph", false);
    yfree(sb.data);
    if (!canonical) return 0;
    char* out = ytext_write(canonical, out_length);
    ytext_destroy(canonical);
    return out;
}
//END Parsing & Writing

//START Auto-layout & Validation
void anim_graph_doc_sm_auto_layout(ANIM_DOC_NODE* sm_node) {
    if (!sm_node || sm_node->type != YANIM_NODE_STATE_MACHINE) return;
    sm_node->sm.any_state_pos = (Vector2){{{40.0f, 30.0f}}};
    sm_node->sm.has_any_pos = true;
    const u32 sc = sm_node->sm.state_count;
    if (!sm_node->sm.states || !sc) return;

    u32 col_idx = 0;
    for (u32 i = 0; i < sc; ++i) {
        ANIM_DOC_STATE* st = &sm_node->sm.states[i];
        if (sm_node->sm.entry_state[0] && strcmp(st->name, sm_node->sm.entry_state) == 0) {
            st->pos = (Vector2){{{40.0f, 180.0f}}};
            st->has_pos = true;
        } else {
            const u32 col = col_idx % 3U;
            const u32 row = col_idx / 3U;
            st->pos = (Vector2){{{280.0f + (f32)col * 240.0f, 60.0f + (f32)row * 160.0f}}};
            st->has_pos = true;
            ++col_idx;
        }
    }
}

static void add_dep_edge(const ANIM_GRAPH_DOC* doc, u32 node_idx, const char* child_name, u32* depth, b8* changed) {
    const i32 ci = anim_graph_doc_node_find(doc, child_name);
    if (ci < 0 || (u32)ci == node_idx) return;
    if (depth[node_idx] < depth[ci] + 1U && depth[ci] + 1U < ANIM_DOC_MAX_NODES) {
        depth[node_idx] = depth[ci] + 1U;
        *changed = true;
    }
}

void anim_graph_doc_auto_layout(ANIM_GRAPH_DOC* doc) {
    if (!doc) return;
    doc->reroute_count = 0;  // they were for the places that the nodes had
    u32 depth[ANIM_DOC_MAX_NODES] = {0};
    for (u32 pass = 0; pass < doc->node_count + 1U; ++pass) {
        b8 changed = false;
        for (u32 i = 0; i < doc->node_count; ++i) {
            const ANIM_DOC_NODE* n = &doc->nodes[i];
            switch (n->type) {
                case YANIM_NODE_CLIP: break;
                case YANIM_NODE_BLEND_1D:
                    for (u32 k = 0; k < n->blend1d.sample_count; ++k) {
                        if (n->blend1d.samples[k].node[0]) add_dep_edge(doc, i, n->blend1d.samples[k].node, depth, &changed);
                    }
                    break;
                case YANIM_NODE_BLEND_2D:
                    for (u32 k = 0; k < n->blend2d.sample_count; ++k) {
                        if (n->blend2d.samples[k].node[0]) add_dep_edge(doc, i, n->blend2d.samples[k].node, depth, &changed);
                    }
                    break;
                case YANIM_NODE_STATE_MACHINE:
                    for (u32 s = 0; n->sm.states && s < n->sm.state_count; ++s) {
                        if (n->sm.states[s].node[0]) add_dep_edge(doc, i, n->sm.states[s].node, depth, &changed);
                    }
                    break;
                case YANIM_NODE_LAYERED:
                    add_dep_edge(doc, i, n->layered.base_node, depth, &changed);
                    add_dep_edge(doc, i, n->layered.overlay_node, depth, &changed);
                    break;
                case YANIM_NODE_ADDITIVE:
                    add_dep_edge(doc, i, n->additive.base_node, depth, &changed);
                    add_dep_edge(doc, i, n->additive.additive_node, depth, &changed);
                    break;
                case YANIM_NODE_SLOT:
                    add_dep_edge(doc, i, n->slot.source_node, depth, &changed);
                    break;
            }
        }
        if (!changed) break;
    }

    u32 max_col = 0;
    u32 col_rows[ANIM_DOC_MAX_NODES] = {0};
    for (u32 i = 0; i < doc->node_count; ++i) {
        const u32 col = depth[i];
        if (col > max_col) max_col = col;
        doc->nodes[i].pos = (Vector2){{{40.0f + (f32)col * 250.0f, 50.0f + (f32)col_rows[col] * 170.0f}}};
        doc->nodes[i].has_pos = true;
        col_rows[col]++;
    }
    doc->output_pos = (Vector2){{{40.0f + (f32)(doc->node_count ? max_col + 1U : 1U) * 250.0f, 110.0f}}};
    doc->has_output_pos = true;

    for (u32 i = 0; i < doc->node_count; ++i) {
        if (doc->nodes[i].type == YANIM_NODE_STATE_MACHINE) anim_graph_doc_sm_auto_layout(&doc->nodes[i]);
    }
}

b8 anim_graph_doc_validate(const ANIM_GRAPH_DOC* doc, char* out_msg, u32 cap) {
    if (!doc) {
        str_copy(out_msg, cap, "No graph loaded.");
        return false;
    }
    if (!doc->node_count) {
        str_copy(out_msg, cap, "Graph has no nodes.");
        return false;
    }
    if (!doc->output_node[0] || anim_graph_doc_node_find(doc, doc->output_node) < 0) {
        str_copy(out_msg, cap, "Output node is missing or disconnected.");
        return false;
    }
    for (u32 i = 0; i < doc->node_count; ++i) {
        if (!doc->nodes[i].name[0]) {
            str_copy(out_msg, cap, "A node has an empty name.");
            return false;
        }
        for (u32 j = i + 1; j < doc->node_count; ++j) {
            if (strcmp(doc->nodes[i].name, doc->nodes[j].name) == 0) {
                if (out_msg && cap) snprintf(out_msg, cap, "Duplicate node name '%s'.", doc->nodes[i].name);
                return false;
            }
        }
    }
    for (u32 i = 0; i < doc->param_count; ++i) {
        if (!doc->params[i].name[0]) {
            str_copy(out_msg, cap, "A parameter has an empty name.");
            return false;
        }
        for (u32 j = i + 1; j < doc->param_count; ++j) {
            if (strcmp(doc->params[i].name, doc->params[j].name) == 0) {
                if (out_msg && cap) snprintf(out_msg, cap, "Duplicate parameter '%s'.", doc->params[i].name);
                return false;
            }
        }
    }
    for (u32 i = 0; i < doc->mask_count; ++i) {
        for (u32 j = i + 1; j < doc->mask_count; ++j) {
            if (strcmp(doc->masks[i].name, doc->masks[j].name) == 0) {
                if (out_msg && cap) snprintf(out_msg, cap, "Duplicate mask '%s'.", doc->masks[i].name);
                return false;
            }
        }
    }
    u64 len = 0;
    char* text = anim_graph_doc_write(doc, false, &len);
    if (!text) {
        str_copy(out_msg, cap, "Failed to serialize graph.");
        return false;
    }
    YANIM_GRAPH* compiled = yanim_graph_parse(text, len, "validate.y_anim_graph");
    yfree(text);
    if (!compiled) {
        str_copy(out_msg, cap, "Compile failed (check for cycles or invalid links).");
        return false;
    }
    yanim_graph_destroy(compiled);
    str_copy(out_msg, cap, "Valid");
    return true;
}
//END Auto-layout & Validation

//START Reference-safe mutations
static void rename_ref(char field[ANIM_DOC_NAME_MAX], const char* old_name, const char* new_name) {
    if (strcmp(field, old_name) == 0) str_copy(field, ANIM_DOC_NAME_MAX, new_name);
}

i32 anim_graph_doc_node_add(ANIM_GRAPH_DOC* doc, E_YANIM_NODE_TYPE type, const char* preferred_name, Vector2 pos) {
    if (!doc || doc->node_count >= ANIM_DOC_MAX_NODES) return -1;
    const char* base = (preferred_name && preferred_name[0]) ? preferred_name : node_type_str(type);
    const u32 idx = doc->node_count++;
    ANIM_DOC_NODE* n = &doc->nodes[idx];
    yzero_memory(n, sizeof(*n));
    make_unique_name(base, n->name, node_exists_cb, doc);
    n->type = type;
    n->event_policy = YANIM_EVENT_LEADER;
    n->pos = pos;
    n->has_pos = true;
    switch (type) {
        case YANIM_NODE_CLIP:
            n->clip.loop = true;
            n->clip.speed = 1.0f;
            break;
        case YANIM_NODE_BLEND_1D:
            if (doc->param_count) str_copy(n->blend1d.param, ANIM_DOC_NAME_MAX, doc->params[0].name);
            break;
        case YANIM_NODE_BLEND_2D:
            n->blend2d.mode = YANIM_BLEND2D_DIRECTIONAL;
            if (doc->param_count) str_copy(n->blend2d.param_x, ANIM_DOC_NAME_MAX, doc->params[0].name);
            if (doc->param_count > 1) str_copy(n->blend2d.param_y, ANIM_DOC_NAME_MAX, doc->params[1].name);
            break;
        case YANIM_NODE_STATE_MACHINE:
            sm_alloc_storage(n);
            n->sm.any_state_pos = (Vector2){{{40.0f, 30.0f}}};
            n->sm.has_any_pos = true;
            break;
        case YANIM_NODE_LAYERED:
            n->layered.weight = 1.0f;
            break;
        case YANIM_NODE_ADDITIVE:
            n->additive.space = YANIM_ADDITIVE_LOCAL;
            n->additive.weight = 1.0f;
            break;
        case YANIM_NODE_SLOT:
            str_copy(n->slot.slot_name, ANIM_DOC_NAME_MAX, n->name);
            n->slot.blend_in = 0.1f;
            n->slot.blend_out = 0.15f;
            break;
    }
    return (i32)idx;
}

i32 anim_graph_doc_node_duplicate(ANIM_GRAPH_DOC* doc, u32 index) {
    if (!doc || index >= doc->node_count || doc->node_count >= ANIM_DOC_MAX_NODES) return -1;
    const u32 new_idx = doc->node_count++;
    ANIM_DOC_NODE* src = &doc->nodes[index];
    ANIM_DOC_NODE* dst = &doc->nodes[new_idx];
    *dst = *src;
    dst->pos.x += 40.0f;
    dst->pos.y += 40.0f;
    dst->has_pos = true;
    dst->selected = true;
    if (src->type == YANIM_NODE_STATE_MACHINE) {
        dst->sm.states = 0;
        dst->sm.transitions = 0;
        sm_alloc_storage(dst);
        if (dst->sm.states && src->sm.states && src->sm.state_count) {
            memcpy(dst->sm.states, src->sm.states, sizeof(ANIM_DOC_STATE) * src->sm.state_count);
        }
        if (dst->sm.transitions && src->sm.transitions && src->sm.transition_count) {
            memcpy(dst->sm.transitions, src->sm.transitions, sizeof(ANIM_DOC_TRANSITION) * src->sm.transition_count);
        }
    }
    dst->name[0] = 0;
    make_unique_name(src->name, dst->name, node_exists_cb, doc);
    src->selected = false;
    return (i32)new_idx;
}

static void doc_replace_node_refs(ANIM_GRAPH_DOC* doc, const char* old_name, const char* new_name) {
    rename_ref(doc->output_node, old_name, new_name);
    for (u32 i = 0; i < doc->node_count; ++i) {
        ANIM_DOC_NODE* n = &doc->nodes[i];
        switch (n->type) {
            case YANIM_NODE_CLIP: break;
            case YANIM_NODE_BLEND_1D:
                for (u32 k = 0; k < n->blend1d.sample_count; ++k) rename_ref(n->blend1d.samples[k].node, old_name, new_name);
                break;
            case YANIM_NODE_BLEND_2D:
                for (u32 k = 0; k < n->blend2d.sample_count; ++k) rename_ref(n->blend2d.samples[k].node, old_name, new_name);
                break;
            case YANIM_NODE_STATE_MACHINE:
                for (u32 s = 0; n->sm.states && s < n->sm.state_count; ++s) rename_ref(n->sm.states[s].node, old_name, new_name);
                break;
            case YANIM_NODE_LAYERED:
                rename_ref(n->layered.base_node, old_name, new_name);
                rename_ref(n->layered.overlay_node, old_name, new_name);
                break;
            case YANIM_NODE_ADDITIVE:
                rename_ref(n->additive.base_node, old_name, new_name);
                rename_ref(n->additive.additive_node, old_name, new_name);
                break;
            case YANIM_NODE_SLOT:
                rename_ref(n->slot.source_node, old_name, new_name);
                break;
        }
    }
}

b8 anim_graph_doc_node_delete(ANIM_GRAPH_DOC* doc, u32 index) {
    if (!doc || index >= doc->node_count) return false;
    char old_name[ANIM_DOC_NAME_MAX];
    str_copy(old_name, sizeof(old_name), doc->nodes[index].name);
    node_free_storage(&doc->nodes[index]);
    for (u32 i = index + 1; i < doc->node_count; ++i) doc->nodes[i - 1] = doc->nodes[i];
    doc->node_count--;
    yzero_memory(&doc->nodes[doc->node_count], sizeof(ANIM_DOC_NODE));
    doc_replace_node_refs(doc, old_name, "");
    return true;
}

b8 anim_graph_doc_node_rename(ANIM_GRAPH_DOC* doc, u32 index, const char* new_name) {
    if (!doc || index >= doc->node_count || !new_name || !new_name[0]) return false;
    const i32 existing = anim_graph_doc_node_find(doc, new_name);
    if (existing >= 0 && (u32)existing != index) return false;
    char old_name[ANIM_DOC_NAME_MAX];
    str_copy(old_name, sizeof(old_name), doc->nodes[index].name);
    if (strcmp(old_name, new_name) == 0) return false;
    str_copy(doc->nodes[index].name, ANIM_DOC_NAME_MAX, new_name);
    doc_replace_node_refs(doc, old_name, doc->nodes[index].name);
    for (u32 i = 0; i < doc->reroute_count; ++i) {
        rename_ref(doc->reroutes[i].from, old_name, doc->nodes[index].name);
        rename_ref(doc->reroutes[i].to, old_name, doc->nodes[index].name);
    }
    return true;
}

static void doc_replace_param_refs(ANIM_GRAPH_DOC* doc, const char* old_name, const char* new_name) {
    for (u32 i = 0; i < doc->node_count; ++i) {
        ANIM_DOC_NODE* n = &doc->nodes[i];
        switch (n->type) {
            case YANIM_NODE_CLIP:
                rename_ref(n->clip.speed_param, old_name, new_name);
                rename_ref(n->clip.distance_param, old_name, new_name);
                break;
            case YANIM_NODE_BLEND_1D:
                rename_ref(n->blend1d.param, old_name, new_name);
                break;
            case YANIM_NODE_BLEND_2D:
                rename_ref(n->blend2d.param_x, old_name, new_name);
                rename_ref(n->blend2d.param_y, old_name, new_name);
                break;
            case YANIM_NODE_STATE_MACHINE:
                for (u32 s = 0; n->sm.states && s < n->sm.state_count; ++s) rename_ref(n->sm.states[s].distance_param, old_name, new_name);
                for (u32 t = 0; n->sm.transitions && t < n->sm.transition_count; ++t) {
                    for (u32 c = 0; c < n->sm.transitions[t].cond_count; ++c) rename_ref(n->sm.transitions[t].conds[c].param, old_name, new_name);
                }
                break;
            case YANIM_NODE_LAYERED:
                rename_ref(n->layered.weight_param, old_name, new_name);
                break;
            case YANIM_NODE_ADDITIVE:
                rename_ref(n->additive.weight_param, old_name, new_name);
                break;
            case YANIM_NODE_SLOT: break;
        }
    }
}

i32 anim_graph_doc_param_add(ANIM_GRAPH_DOC* doc, E_YANIM_PARAM_TYPE type, const char* preferred_name) {
    if (!doc || doc->param_count >= ANIM_DOC_MAX_PARAMS) return -1;
    const u32 idx = doc->param_count++;
    ANIM_DOC_PARAM* p = &doc->params[idx];
    yzero_memory(p, sizeof(*p));
    make_unique_name((preferred_name && preferred_name[0]) ? preferred_name : "param", p->name, param_exists_cb, doc);
    p->type = type;
    if (type == YANIM_PARAM_FLOAT) {
        p->min = 0.0f;
        p->max = 1.0f;
    }
    return (i32)idx;
}

b8 anim_graph_doc_param_delete(ANIM_GRAPH_DOC* doc, u32 index) {
    if (!doc || index >= doc->param_count) return false;
    char old_name[ANIM_DOC_NAME_MAX];
    str_copy(old_name, sizeof(old_name), doc->params[index].name);
    for (u32 i = index + 1; i < doc->param_count; ++i) doc->params[i - 1] = doc->params[i];
    doc->param_count--;
    doc_replace_param_refs(doc, old_name, "");
    // Drop transition conditions referencing removed parameter.
    for (u32 i = 0; i < doc->node_count; ++i) {
        ANIM_DOC_NODE* n = &doc->nodes[i];
        if (n->type != YANIM_NODE_STATE_MACHINE || !n->sm.transitions) continue;
        for (u32 t = 0; t < n->sm.transition_count; ++t) {
            ANIM_DOC_TRANSITION* tr = &n->sm.transitions[t];
            u32 dst = 0;
            for (u32 c = 0; c < tr->cond_count; ++c) {
                if (tr->conds[c].param[0]) tr->conds[dst++] = tr->conds[c];
            }
            tr->cond_count = dst;
        }
    }
    return true;
}

b8 anim_graph_doc_param_rename(ANIM_GRAPH_DOC* doc, u32 index, const char* new_name) {
    if (!doc || index >= doc->param_count || !new_name || !new_name[0]) return false;
    const i32 existing = anim_graph_doc_param_find(doc, new_name);
    if (existing >= 0 && (u32)existing != index) return false;
    char old_name[ANIM_DOC_NAME_MAX];
    str_copy(old_name, sizeof(old_name), doc->params[index].name);
    if (strcmp(old_name, new_name) == 0) return false;
    str_copy(doc->params[index].name, ANIM_DOC_NAME_MAX, new_name);
    doc_replace_param_refs(doc, old_name, doc->params[index].name);
    return true;
}

static void doc_replace_mask_refs(ANIM_GRAPH_DOC* doc, const char* old_name, const char* new_name) {
    for (u32 i = 0; i < doc->node_count; ++i) {
        ANIM_DOC_NODE* n = &doc->nodes[i];
        if (n->type == YANIM_NODE_LAYERED) rename_ref(n->layered.mask, old_name, new_name);
        else if (n->type == YANIM_NODE_ADDITIVE) rename_ref(n->additive.mask, old_name, new_name);
        else if (n->type == YANIM_NODE_SLOT) rename_ref(n->slot.mask, old_name, new_name);
    }
}

i32 anim_graph_doc_mask_add(ANIM_GRAPH_DOC* doc, const char* preferred_name) {
    if (!doc || doc->mask_count >= ANIM_DOC_MAX_MASKS) return -1;
    const u32 idx = doc->mask_count++;
    ANIM_DOC_MASK* m = &doc->masks[idx];
    yzero_memory(m, sizeof(*m));
    make_unique_name((preferred_name && preferred_name[0]) ? preferred_name : "UpperBody", m->name, mask_exists_cb, doc);
    return (i32)idx;
}

b8 anim_graph_doc_mask_delete(ANIM_GRAPH_DOC* doc, u32 index) {
    if (!doc || index >= doc->mask_count) return false;
    char old_name[ANIM_DOC_NAME_MAX];
    str_copy(old_name, sizeof(old_name), doc->masks[index].name);
    for (u32 i = index + 1; i < doc->mask_count; ++i) doc->masks[i - 1] = doc->masks[i];
    doc->mask_count--;
    doc_replace_mask_refs(doc, old_name, "");
    return true;
}

b8 anim_graph_doc_mask_rename(ANIM_GRAPH_DOC* doc, u32 index, const char* new_name) {
    if (!doc || index >= doc->mask_count || !new_name || !new_name[0]) return false;
    const i32 existing = anim_graph_doc_mask_find(doc, new_name);
    if (existing >= 0 && (u32)existing != index) return false;
    char old_name[ANIM_DOC_NAME_MAX];
    str_copy(old_name, sizeof(old_name), doc->masks[index].name);
    if (strcmp(old_name, new_name) == 0) return false;
    str_copy(doc->masks[index].name, ANIM_DOC_NAME_MAX, new_name);
    doc_replace_mask_refs(doc, old_name, doc->masks[index].name);
    return true;
}

i32 anim_graph_doc_sm_state_add(ANIM_DOC_NODE* sm_node, const char* preferred_name, Vector2 pos) {
    if (!sm_node || sm_node->type != YANIM_NODE_STATE_MACHINE) return -1;
    sm_alloc_storage(sm_node);
    if (!sm_node->sm.states || sm_node->sm.state_count >= ANIM_DOC_MAX_STATES) return -1;
    const u32 idx = sm_node->sm.state_count++;
    ANIM_DOC_STATE* st = &sm_node->sm.states[idx];
    yzero_memory(st, sizeof(*st));
    make_unique_name((preferred_name && preferred_name[0]) ? preferred_name : "state", st->name, state_exists_cb, sm_node);
    st->loop = true;
    st->speed = 1.0f;
    st->pos = pos;
    st->has_pos = true;
    if (sm_node->sm.state_count == 1 && !sm_node->sm.entry_state[0]) {
        str_copy(sm_node->sm.entry_state, ANIM_DOC_NAME_MAX, st->name);
    }
    return (i32)idx;
}

b8 anim_graph_doc_sm_state_delete(ANIM_DOC_NODE* sm_node, u32 state_index) {
    if (!sm_node || sm_node->type != YANIM_NODE_STATE_MACHINE || !sm_node->sm.states || state_index >= sm_node->sm.state_count) return false;
    char old_name[ANIM_DOC_NAME_MAX];
    str_copy(old_name, sizeof(old_name), sm_node->sm.states[state_index].name);
    for (u32 i = state_index + 1; i < sm_node->sm.state_count; ++i) sm_node->sm.states[i - 1] = sm_node->sm.states[i];
    sm_node->sm.state_count--;
    if (strcmp(sm_node->sm.entry_state, old_name) == 0) {
        str_copy(sm_node->sm.entry_state, ANIM_DOC_NAME_MAX, sm_node->sm.state_count ? sm_node->sm.states[0].name : "");
    }
    u32 dst = 0;
    for (u32 t = 0; sm_node->sm.transitions && t < sm_node->sm.transition_count; ++t) {
        const ANIM_DOC_TRANSITION* tr = &sm_node->sm.transitions[t];
        if (strcmp(tr->from_state, old_name) == 0 || strcmp(tr->to_state, old_name) == 0) continue;
        sm_node->sm.transitions[dst++] = *tr;
    }
    sm_node->sm.transition_count = dst;
    return true;
}

b8 anim_graph_doc_sm_state_rename(ANIM_DOC_NODE* sm_node, u32 state_index, const char* new_name) {
    if (!sm_node || sm_node->type != YANIM_NODE_STATE_MACHINE || !sm_node->sm.states || state_index >= sm_node->sm.state_count) return false;
    if (!new_name || !new_name[0] || str_eq(new_name, "*")) return false;
    const i32 existing = anim_graph_doc_sm_state_find(sm_node, new_name);
    if (existing >= 0 && (u32)existing != state_index) return false;
    char old_name[ANIM_DOC_NAME_MAX];
    str_copy(old_name, sizeof(old_name), sm_node->sm.states[state_index].name);
    if (strcmp(old_name, new_name) == 0) return false;
    str_copy(sm_node->sm.states[state_index].name, ANIM_DOC_NAME_MAX, new_name);
    rename_ref(sm_node->sm.entry_state, old_name, sm_node->sm.states[state_index].name);
    for (u32 t = 0; sm_node->sm.transitions && t < sm_node->sm.transition_count; ++t) {
        rename_ref(sm_node->sm.transitions[t].from_state, old_name, sm_node->sm.states[state_index].name);
        rename_ref(sm_node->sm.transitions[t].to_state, old_name, sm_node->sm.states[state_index].name);
    }
    return true;
}

i32 anim_graph_doc_sm_transition_add(ANIM_DOC_NODE* sm_node, const char* from_state, const char* to_state) {
    if (!sm_node || sm_node->type != YANIM_NODE_STATE_MACHINE || !to_state || !to_state[0]) return -1;
    sm_alloc_storage(sm_node);
    if (!sm_node->sm.transitions || sm_node->sm.transition_count >= ANIM_DOC_MAX_TRANSITIONS) return -1;
    const u32 idx = sm_node->sm.transition_count++;
    ANIM_DOC_TRANSITION* tr = &sm_node->sm.transitions[idx];
    yzero_memory(tr, sizeof(*tr));
    str_copy(tr->from_state, ANIM_DOC_NAME_MAX, (from_state && from_state[0]) ? from_state : "*");
    str_copy(tr->to_state, ANIM_DOC_NAME_MAX, to_state);
    tr->duration = 0.15f;
    tr->blend_mode = YANIM_TRANSITION_DEAD_BLEND;
    return (i32)idx;
}

b8 anim_graph_doc_sm_transition_delete(ANIM_DOC_NODE* sm_node, u32 trans_index) {
    if (!sm_node || sm_node->type != YANIM_NODE_STATE_MACHINE || !sm_node->sm.transitions || trans_index >= sm_node->sm.transition_count) return false;
    for (u32 i = trans_index + 1; i < sm_node->sm.transition_count; ++i) sm_node->sm.transitions[i - 1] = sm_node->sm.transitions[i];
    sm_node->sm.transition_count--;
    return true;
}

b8 anim_graph_doc_wire_connect(ANIM_GRAPH_DOC* doc, u32 from_node, u32 to_node, u32 to_socket) {
    if (!doc || from_node >= doc->node_count) return false;
    const char* from_name = doc->nodes[from_node].name;
    if (to_node == ANIM_DOC_OUTPUT_NODE_ID) {
        str_copy(doc->output_node, ANIM_DOC_NAME_MAX, from_name);
        return true;
    }
    if (to_node >= doc->node_count || from_node == to_node) return false;
    ANIM_DOC_NODE* dst = &doc->nodes[to_node];
    switch (dst->type) {
        case YANIM_NODE_LAYERED:
            if (to_socket == 0) str_copy(dst->layered.base_node, ANIM_DOC_NAME_MAX, from_name);
            else if (to_socket == 1) str_copy(dst->layered.overlay_node, ANIM_DOC_NAME_MAX, from_name);
            else return false;
            return true;
        case YANIM_NODE_ADDITIVE:
            if (to_socket == 0) str_copy(dst->additive.base_node, ANIM_DOC_NAME_MAX, from_name);
            else if (to_socket == 1) str_copy(dst->additive.additive_node, ANIM_DOC_NAME_MAX, from_name);
            else return false;
            return true;
        case YANIM_NODE_SLOT:
            if (to_socket == 0) str_copy(dst->slot.source_node, ANIM_DOC_NAME_MAX, from_name);
            else return false;
            return true;
        case YANIM_NODE_BLEND_1D:
            if (to_socket < dst->blend1d.sample_count) {
                str_copy(dst->blend1d.samples[to_socket].node, ANIM_DOC_NAME_MAX, from_name);
                dst->blend1d.samples[to_socket].clip[0] = 0;
                return true;
            }
            return false;
        case YANIM_NODE_BLEND_2D:
            if (to_socket < dst->blend2d.sample_count) {
                str_copy(dst->blend2d.samples[to_socket].node, ANIM_DOC_NAME_MAX, from_name);
                dst->blend2d.samples[to_socket].clip[0] = 0;
                return true;
            }
            return false;
        case YANIM_NODE_STATE_MACHINE:
            if (dst->sm.states && to_socket < dst->sm.state_count) {
                str_copy(dst->sm.states[to_socket].node, ANIM_DOC_NAME_MAX, from_name);
                dst->sm.states[to_socket].clip[0] = 0;
                return true;
            }
            return false;
        case YANIM_NODE_CLIP:
            return false;
    }
    return false;
}

b8 anim_graph_doc_wire_disconnect(ANIM_GRAPH_DOC* doc, u32 to_node, u32 to_socket) {
    if (!doc) return false;
    if (to_node == ANIM_DOC_OUTPUT_NODE_ID) {
        if (!doc->output_node[0]) return false;
        doc->output_node[0] = 0;
        return true;
    }
    if (to_node >= doc->node_count) return false;
    ANIM_DOC_NODE* dst = &doc->nodes[to_node];
    switch (dst->type) {
        case YANIM_NODE_LAYERED:
            if (to_socket == 0) dst->layered.base_node[0] = 0;
            else if (to_socket == 1) dst->layered.overlay_node[0] = 0;
            else return false;
            return true;
        case YANIM_NODE_ADDITIVE:
            if (to_socket == 0) dst->additive.base_node[0] = 0;
            else if (to_socket == 1) dst->additive.additive_node[0] = 0;
            else return false;
            return true;
        case YANIM_NODE_SLOT:
            if (to_socket == 0) dst->slot.source_node[0] = 0;
            else return false;
            return true;
        case YANIM_NODE_BLEND_1D:
            if (to_socket < dst->blend1d.sample_count) {
                dst->blend1d.samples[to_socket].node[0] = 0;
                return true;
            }
            return false;
        case YANIM_NODE_BLEND_2D:
            if (to_socket < dst->blend2d.sample_count) {
                dst->blend2d.samples[to_socket].node[0] = 0;
                return true;
            }
            return false;
        case YANIM_NODE_STATE_MACHINE:
            if (dst->sm.states && to_socket < dst->sm.state_count) {
                dst->sm.states[to_socket].node[0] = 0;
                return true;
            }
            return false;
        case YANIM_NODE_CLIP:
            return false;
    }
    return false;
}
//END Reference-safe mutations
