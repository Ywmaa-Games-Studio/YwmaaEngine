#pragma once
// Live bi-directional visual scripting graph bridge over canonical `.yscript` source.
//
// Pure-C engine module (zero UI dependencies) so lean builds (-Dui=none) and standalone
// tests link cleanly. Compiled out completely when -Dscript-graph=false or -Dscript-yscript=false.
// Never introduces a separate logic file format: graph edits emit canonical `.yscript` text,
// and text edits rebuild/diff the graph live with lossless Code/Expression fallback nodes and
// compact deterministic `# @layout` metadata.

#include "defines.h"
#include "math/math_types.h"
#include "memory/allocator.h"

/** @brief Returns true if the visual script graph bridge is compiled in and available. */
YAPI b8 yscript_graph_is_available(void);

#if defined(YSCRIPT_GRAPH_ENABLED) && YSCRIPT_GRAPH_ENABLED

#define YSGRAPH_NONE       0xFFFFFFFFU
#define YSGRAPH_NAME_MAX   64U
#define YSGRAPH_TYPE_MAX   32U
#define YSGRAPH_PIN_MAX    32U
#define YSGRAPH_MAX_PINS   16U
#define YSGRAPH_MAX_PARAMS 8U
#define YSGRAPH_DIAG_MAX   160U

typedef enum E_YSGRAPH_SOCKET_TYPE {
    YSGRAPH_SOCK_FLOW = 0,
    YSGRAPH_SOCK_BOOL,
    YSGRAPH_SOCK_INT,
    YSGRAPH_SOCK_FLOAT,
    YSGRAPH_SOCK_VEC,
    YSGRAPH_SOCK_COLOR,
    YSGRAPH_SOCK_STRING,
    YSGRAPH_SOCK_ENTITY,
    YSGRAPH_SOCK_NAME,
    YSGRAPH_SOCK_ANY,
} E_YSGRAPH_SOCKET_TYPE;

typedef enum E_YSGRAPH_NODE_KIND {
    // Flow / Entry nodes
    YSGRAPH_NODE_EVENT = 0,
    YSGRAPH_NODE_BRANCH,
    YSGRAPH_NODE_WHILE,
    YSGRAPH_NODE_RETURN,
    YSGRAPH_NODE_CALL,
    YSGRAPH_NODE_SET_VAR,
    YSGRAPH_NODE_LOCAL_VAR,
    YSGRAPH_NODE_CODE,
    // Pure Data / Expression nodes
    YSGRAPH_NODE_GET_VAR,
    YSGRAPH_NODE_CONST,
    YSGRAPH_NODE_MATH,
    YSGRAPH_NODE_MAKE_VEC,
    YSGRAPH_NODE_PURE_CALL,
    YSGRAPH_NODE_EXPR,
} E_YSGRAPH_NODE_KIND;

// Mirrors E_YSCRIPT_AST_OP so callers never need to include private script_yscript headers.
typedef enum E_YSGRAPH_OP {
    YSGRAPH_OP_NONE = 0,
    YSGRAPH_OP_NEG,
    YSGRAPH_OP_NOT,
    YSGRAPH_OP_ADD,
    YSGRAPH_OP_SUB,
    YSGRAPH_OP_MUL,
    YSGRAPH_OP_DIV,
    YSGRAPH_OP_MOD,
    YSGRAPH_OP_EQ,
    YSGRAPH_OP_NE,
    YSGRAPH_OP_LT,
    YSGRAPH_OP_LE,
    YSGRAPH_OP_GT,
    YSGRAPH_OP_GE,
    YSGRAPH_OP_AND,
    YSGRAPH_OP_OR,
    YSGRAPH_OP_ASSIGN,
    YSGRAPH_OP_ADD_ASSIGN,
    YSGRAPH_OP_SUB_ASSIGN,
    YSGRAPH_OP_MUL_ASSIGN,
    YSGRAPH_OP_DIV_ASSIGN,
} E_YSGRAPH_OP;

typedef struct YSGRAPH_PIN {
    char name[YSGRAPH_PIN_MAX];
    E_YSGRAPH_SOCKET_TYPE type;
    b8 is_output;
    char* default_expr;  // Inline raw YScript expression when no data link is connected.
} YSGRAPH_PIN;

typedef struct YSGRAPH_TRIVIA_LINE {
    b8 is_blank;
    char* text;  // Comment text without leading indent or trailing newline (NULL if blank).
} YSGRAPH_TRIVIA_LINE;

typedef struct YSGRAPH_NODE {
    u32 id;
    E_YSGRAPH_NODE_KIND kind;
    char title[YSGRAPH_NAME_MAX];
    char name[YSGRAPH_NAME_MAX];
    char type_name[YSGRAPH_TYPE_MAX];
    u32 op;
    b8 is_const;
    b8 has_init;
    b8 has_else_block;
    b8 else_is_if;
    u8 group_depth;

    u32 param_count;
    char param_names[YSGRAPH_MAX_PARAMS][YSGRAPH_NAME_MAX];
    char param_types[YSGRAPH_MAX_PARAMS][YSGRAPH_TYPE_MAX];

    char* raw_code;

    YSGRAPH_PIN inputs[YSGRAPH_MAX_PINS];
    u32 input_count;
    YSGRAPH_PIN outputs[YSGRAPH_MAX_PINS];
    u32 output_count;

    Vector2 pos;
    b8 has_explicit_layout;
    b8 collapsed;
    b8 selected;
    b8 is_lifecycle;  // True for the 5 built-in engine lifecycle event hooks.
    b8 is_ghost;      // True for unused lifecycle stubs omitted from `.yscript` until wired.
    b8 has_breakpoint;
    b8 is_debug_current;
    u32 source_line;
    f32 exec_highlight;

    YSGRAPH_TRIVIA_LINE* leading_trivia;
    u32 leading_trivia_count;
    char* trailing_comment;
    char* attrs_text;
    YSGRAPH_TRIVIA_LINE* end_trivia;
    u32 end_trivia_count;
    YSGRAPH_TRIVIA_LINE* else_end_trivia;
    u32 else_end_trivia_count;
} YSGRAPH_NODE;

typedef struct YSGRAPH_LINK {
    u32 from_node;
    u32 from_pin;
    u32 to_node;
    u32 to_pin;
    b8 is_flow;
} YSGRAPH_LINK;

// A point that a link goes through, only to keep the graph tidy: the script knows nothing of it. Those of one link are in order.
typedef struct YSGRAPH_REROUTE {
    YSGRAPH_LINK link;
    Vector2 pos;
    b8 selected;
} YSGRAPH_REROUTE;

typedef struct YSGRAPH_VAR {
    char name[YSGRAPH_NAME_MAX];
    char type_name[YSGRAPH_TYPE_MAX];
    b8 is_const;
    b8 has_init;
    char* init_expr;
    char* attrs_text;
    YSGRAPH_TRIVIA_LINE* leading_trivia;
    u32 leading_trivia_count;
    char* trailing_comment;
    u32 source_line;
    Vector2 pos;
    b8 has_explicit_layout;
} YSGRAPH_VAR;

typedef struct YSGRAPH_TOP_ITEM {
    b8 is_var;
    u32 index_or_node_id;
} YSGRAPH_TOP_ITEM;

typedef struct YSGRAPH_DIAG {
    u32 line;
    u32 column;
    char message[YSGRAPH_DIAG_MAX];
} YSGRAPH_DIAG;

typedef struct YSCRIPT_GRAPH {
    ALLOCATOR allocator;

    YSGRAPH_NODE* nodes;
    u32 node_count;
    u32 node_cap;

    YSGRAPH_LINK* links;
    u32 link_count;
    u32 link_cap;

    YSGRAPH_REROUTE* reroutes;
    u32 reroute_count;
    u32 reroute_cap;

    YSGRAPH_VAR* vars;
    u32 var_count;
    u32 var_cap;

    YSGRAPH_TOP_ITEM* top_items;
    u32 top_item_count;
    u32 top_item_cap;

    YSGRAPH_TRIVIA_LINE* eof_trivia;
    u32 eof_trivia_count;

    YSGRAPH_DIAG* diagnostics;
    u32 diagnostic_count;
    u32 diagnostic_cap;

    u32* breakpoints;
    u32 breakpoint_count;
    u32 breakpoint_cap;
    u32 debug_current_line;

    u32 next_node_id;
    b8 has_errors;
} YSCRIPT_GRAPH;

/** @brief Parses `.yscript` source into a lossless bi-directional visual graph. */
YAPI YSCRIPT_GRAPH* yscript_graph_from_source(const char* source, u64 length, const ALLOCATOR* alloc);
/** @brief Frees a YSCRIPT_GRAPH and all owned strings/arrays. */
YAPI void yscript_graph_destroy(YSCRIPT_GRAPH* graph);
/** @brief Emits canonical formatted `.yscript` source (pure code, no `# @layout` comments; ghost lifecycle stubs omitted). */
YAPI char* yscript_graph_to_source(const YSCRIPT_GRAPH* graph, const ALLOCATOR* alloc, u64* out_length);
/** @brief Rebuilds/diffs `graph` live from updated `.yscript` text, preserving stable node IDs, drafts, and UI state. */
YAPI b8 yscript_graph_sync_from_source(YSCRIPT_GRAPH* graph, const char* source, u64 length);
/** @brief Like `yscript_graph_sync_from_source`, with explicit control over auto-layout on live updates. */
YAPI b8 yscript_graph_sync_from_source_ex(YSCRIPT_GRAPH* graph, const char* source, u64 length, b8 auto_layout);
/** @brief Deterministic left-to-right topological layout. When `force_all` is false, only un-positioned nodes are placed. */
YAPI void yscript_graph_auto_layout(YSCRIPT_GRAPH* graph, b8 force_all);
/** @brief Returns true if `name` is one of the 5 built-in engine lifecycle hooks. */
YAPI b8 yscript_graph_is_lifecycle_event(const char* name);

/** @brief Computes the sidecar path (`foo.yscript` -> `foo.yscript.graph`). Returns false if not a `.yscript` path or buffer too small. */
YAPI b8 yscript_graph_sidecar_path(const char* script_path, char* out_path, u32 out_cap);
/** @brief Returns true when any node/var has explicit layout/collapsed state or any non-ghost unwired draft node exists. */
YAPI b8 yscript_graph_has_sidecar_data(const YSCRIPT_GRAPH* graph);
/** @brief Serializes layout metadata, collapsed flags, unwired draft nodes, and draft links into `.yscript.graph` text. */
YAPI char* yscript_graph_sidecar_to_text(const YSCRIPT_GRAPH* graph, const ALLOCATOR* alloc, u64* out_length);
/** @brief Applies `.yscript.graph` sidecar text (layout, collapsed flags, unwired draft nodes, and draft links) onto `graph`. */
YAPI b8 yscript_graph_sidecar_apply_text(YSCRIPT_GRAPH* graph, const char* text, u64 length);

/** @brief Returns the index into `graph->nodes` for `node_id`, or -1 if missing. */
YAPI i32 yscript_graph_node_find(const YSCRIPT_GRAPH* graph, u32 node_id);
/** @brief Adds a new node with standard pins and explicit layout position. Returns new node ID or YSGRAPH_NONE. */
YAPI u32 yscript_graph_node_add(YSCRIPT_GRAPH* graph, E_YSGRAPH_NODE_KIND kind, const char* name, Vector2 pos);
/** @brief Duplicates an existing node at `pos + offset`. Returns new node ID or YSGRAPH_NONE. */
YAPI u32 yscript_graph_node_duplicate(YSCRIPT_GRAPH* graph, u32 node_id, Vector2 offset);
/** @brief Removes a node, its incident links, and any top-level entry. */
YAPI b8 yscript_graph_node_delete(YSCRIPT_GRAPH* graph, u32 node_id);
/** @brief Moves a node and marks it with explicit `# @layout` metadata. */
YAPI b8 yscript_graph_node_move(YSCRIPT_GRAPH* graph, u32 node_id, Vector2 pos);
/** @brief Updates raw code text for a Code, Expression, or Const node. */
YAPI b8 yscript_graph_node_set_code(YSCRIPT_GRAPH* graph, u32 node_id, const char* raw_code);
/** @brief Updates the inline default expression text on a data input pin. */
YAPI b8 yscript_graph_pin_set_default(YSCRIPT_GRAPH* graph, u32 node_id, u32 input_pin, const char* expr_text);

/** @brief Connects output pin to input pin, enforcing Flow/Data separation, type compatibility, and cycle rejection. */
YAPI b8 yscript_graph_link_connect(YSCRIPT_GRAPH* graph, u32 from_node, u32 from_pin, u32 to_node, u32 to_pin, char* err_buf, u32 err_cap);
/** @brief Removes any link(s) targeting `(to_node, to_pin)`. */
YAPI b8 yscript_graph_link_disconnect_input(YSCRIPT_GRAPH* graph, u32 to_node, u32 to_pin);
/** @brief Removes any link(s) originating from `(from_node, from_pin)`. */
YAPI b8 yscript_graph_link_disconnect_output(YSCRIPT_GRAPH* graph, u32 from_node, u32 from_pin);

/** @brief Adds a reroute to a link, selected, before the one that has this index in it. They are saved in the `.yscript.graph` sidecar. */
YAPI b8 yscript_graph_reroute_insert(YSCRIPT_GRAPH* graph, const YSGRAPH_LINK* link, u32 index, Vector2 pos);
/** @brief Removes all reroutes, or only the selected ones. The links stay. Returns whether there were any. */
YAPI b8 yscript_graph_reroutes_remove(YSCRIPT_GRAPH* graph, b8 only_selected);

/** @brief Adds a top-level `var` or `const` declaration. Returns variable index or -1 on failure. */
YAPI i32 yscript_graph_var_add(YSCRIPT_GRAPH* graph, const char* name, const char* type_name, const char* init_expr, b8 is_const);
/** @brief Removes a top-level variable by index. */
YAPI b8 yscript_graph_var_delete(YSCRIPT_GRAPH* graph, u32 var_index);
/** @brief Renames a top-level variable (updating matching Get/Set var nodes in the graph). */
YAPI b8 yscript_graph_var_rename(YSCRIPT_GRAPH* graph, u32 var_index, const char* new_name);
/** @brief Updates a top-level variable's name, type, initializer, and const flag (updating matching Get/Set var nodes if renamed). */
YAPI b8 yscript_graph_var_update(YSCRIPT_GRAPH* graph, u32 var_index, const char* name, const char* type_name, const char* init_expr, b8 is_const);

/** @brief Highlights all nodes matching any executed source line in `lines`. */
YAPI void yscript_graph_mark_active_lines(YSCRIPT_GRAPH* graph, const u32* lines, u32 line_count, f32 duration);
/** @brief Decays active node execution highlights by `dt` seconds. */
YAPI void yscript_graph_highlight_decay(YSCRIPT_GRAPH* graph, f32 dt);
/** @brief Returns true when both endpoint nodes of `link_index` are currently highlighted. */
YAPI b8 yscript_graph_link_is_active(const YSCRIPT_GRAPH* graph, u32 link_index);

/** @brief Returns true if an output socket of `out_type` can wire into an input socket of `in_type`. */
YAPI b8 yscript_graph_sockets_compatible(E_YSGRAPH_SOCKET_TYPE out_type, E_YSGRAPH_SOCKET_TYPE in_type);

// ---- Synced Breakpoints & Debug Current Line ----
YAPI b8 yscript_graph_breakpoint_toggle_line(YSCRIPT_GRAPH* graph, u32 line);
YAPI b8 yscript_graph_breakpoint_set_line(YSCRIPT_GRAPH* graph, u32 line, b8 enabled);
YAPI b8 yscript_graph_breakpoint_has_line(const YSCRIPT_GRAPH* graph, u32 line);
YAPI b8 yscript_graph_breakpoint_toggle_node(YSCRIPT_GRAPH* graph, u32 node_id);
YAPI void yscript_graph_breakpoint_clear_all(YSCRIPT_GRAPH* graph);
YAPI u32 yscript_graph_breakpoint_lines(const YSCRIPT_GRAPH* graph, u32* out_lines, u32 max_lines);
YAPI void yscript_graph_debug_set_current_line(YSCRIPT_GRAPH* graph, u32 line);

#endif  // YSCRIPT_GRAPH_ENABLED