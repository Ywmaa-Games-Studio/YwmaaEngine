#include "script_graph_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <scene/scene_tree.h>
#include <scene/yworld.h>
#include <scripting/script_yscript.h>
#include <scripting/yhost_api.h>
#include <scripting/yscript_backend.h>
#include <scripting/yscript_graph_bridge.h>

#include <string.h>

#if defined(YSCRIPT_GRAPH_ENABLED) && YSCRIPT_GRAPH_ENABLED

// ---- Test 1: Lossless text -> graph -> text round-trip ----

static u8 test_script_graph_lossless_roundtrip(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    const char* src =
        "# Leading doc comment\n"
        "@range(0.0, 100.0, 0.5)\n"
        "@label(\"Speed\")\n"
        "var speed: float = 10.0;  # inline speed note\n"
        "const SCALE: float = 2.0;\n"
        "\n"
        "func on_create() {\n"
        "    yhost_log(1, \"ready\");  # boot\n"
        "}\n"
        "\n"
        "func on_update(dt: float) {\n"
        "    var arr: Array = [1, 2, 3];\n"
        "    var first: int = arr[0];\n"
        "    var calc: float = (speed + 5.0) * SCALE;\n"
        "    if (calc > 10.0) {\n"
        "        yhost_translate(self, Vector3(calc * dt, 0.0, 0.0));\n"
        "    } else if (calc < 0.0) {\n"
        "        speed = 1.0;\n"
        "    } else {\n"
        "        speed = 2.0;\n"
        "    }\n"
        "    for (var i: int = 0; i < 3; i += 1) {\n"
        "        if (i == 2) {\n"
        "            break;\n"
        "        }\n"
        "        continue;\n"
        "    }\n"
        "    # Trailing block comment\n"
        "}\n"
        "# EOF note\n";

    const u64 src_len = (u64)strlen(src);
    u64 canon_len = 0;
    char* canon = script_yscript_format_source(src, src_len, 0, &canon_len);
    expect_to_be_true(canon != 0);

    YSCRIPT_GRAPH* g = yscript_graph_from_source(src, src_len, 0);
    expect_to_be_true(g != 0);
    expect_to_be_false(g->has_errors);

    // Ensure fallback Code & Expression nodes were created for `for`, `break`, `continue`, `[1,2,3]`, `arr[0]`.
    u32 code_nodes = 0, expr_nodes = 0;
    for (u32 i = 0; i < g->node_count; ++i) {
        if (g->nodes[i].kind == YSGRAPH_NODE_CODE) ++code_nodes;
        if (g->nodes[i].kind == YSGRAPH_NODE_EXPR) ++expr_nodes;
    }
    expect_to_be_true(code_nodes >= 1U);
    expect_to_be_true(expr_nodes >= 2U);

    u64 emitted_len = 0;
    char* emitted = yscript_graph_to_source(g, 0, &emitted_len);
    expect_to_be_true(emitted != 0);
    expect_to_be_true(strcmp(canon, emitted) == 0);

    // Second pass must remain byte-for-byte identical.
    expect_to_be_true(yscript_graph_sync_from_source(g, emitted, emitted_len));
    u64 emitted2_len = 0;
    char* emitted2 = yscript_graph_to_source(g, 0, &emitted2_len);
    expect_to_be_true(emitted2 != 0);
    expect_to_be_true(strcmp(emitted, emitted2) == 0);

    yfree(canon);
    yfree(emitted);
    yfree(emitted2);
    yscript_graph_destroy(g);

    // Syntax error recovery preserves broken raw line inside a Code node.
    const char* broken =
        "func on_update(dt: float) {\n"
        "    var broken = ;\n"
        "    yhost_log(1, \"kept\");\n"
        "}\n";
    YSCRIPT_GRAPH* bg = yscript_graph_from_source(broken, (u64)strlen(broken), 0);
    expect_to_be_true(bg != 0);
    expect_to_be_true(bg->has_errors);
    u64 b_len = 0;
    char* b_out = yscript_graph_to_source(bg, 0, &b_len);
    expect_to_be_true(b_out != 0);
    expect_to_be_true(strstr(b_out, "var broken = ;") != 0);
    expect_to_be_true(strstr(b_out, "yhost_log(1, \"kept\");") != 0);
    yfree(b_out);
    yscript_graph_destroy(bg);

    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_script_graph_lossless_roundtrip"));
    return true;
}

// ---- Test 2: Compact `# @layout` metadata & live sync auto-layout ----

static u8 test_script_graph_layout_and_sync(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    const char* src =
        "# @layout x=10 y=20\n"
        "var speed: float = 5.0;\n"
        "\n"
        "# @layout x=100 y=120\n"
        "func on_update(dt: float) {\n"
        "    # @layout x=350 y=120 d0=50,240\n"
        "    yhost_translate(self, Vector3(speed * dt, 0.0, 0.0));\n"
        "}\n";

    YSCRIPT_GRAPH* g = yscript_graph_from_source(src, (u64)strlen(src), 0);
    expect_to_be_true(g != 0);

    u64 out_len = 0;
    char* out = yscript_graph_to_source(g, 0, &out_len);
    expect_to_be_true(out != 0);
    expect_to_be_true(strstr(out, "# @layout x=10 y=20\n") != 0);
    expect_to_be_true(strstr(out, "# @layout x=100 y=120\n") != 0);
    expect_to_be_true(strstr(out, "# @layout x=350 y=120 d0=50,240\n") != 0);
    yfree(out);

    // Move on_update node and verify emitted `# @layout` updates deterministically.
    u32 ev_id = YSGRAPH_NONE;
    for (u32 i = 0; i < g->node_count; ++i) {
        if (g->nodes[i].kind == YSGRAPH_NODE_EVENT && strcmp(g->nodes[i].name, "on_update") == 0) {
            ev_id = g->nodes[i].id;
            break;
        }
    }
    expect_to_be_true(ev_id != YSGRAPH_NONE);
    expect_to_be_true(yscript_graph_node_move(g, ev_id, (Vector2){{{222.0f, 333.0f}}}));
    out = yscript_graph_to_source(g, 0, &out_len);
    expect_to_be_true(out != 0 && strstr(out, "# @layout x=222 y=333\n") != 0);

    // Syncing a hand-written new statement preserves the moved node's position and auto-layouts the new node.
    const char* edited =
        "# @layout x=10 y=20\n"
        "var speed: float = 5.0;\n"
        "\n"
        "# @layout x=222 y=333\n"
        "func on_update(dt: float) {\n"
        "    # @layout x=350 y=120 d0=50,240\n"
        "    yhost_translate(self, Vector3(speed * dt, 0.0, 0.0));\n"
        "    yhost_log(1, \"added\");\n"
        "}\n";
    expect_to_be_true(yscript_graph_sync_from_source(g, edited, (u64)strlen(edited)));
    b8 found_ev = false, found_log = false;
    for (u32 i = 0; i < g->node_count; ++i) {
        if (g->nodes[i].kind == YSGRAPH_NODE_EVENT && strcmp(g->nodes[i].name, "on_update") == 0) {
            expect_float_to_be(222.0f, g->nodes[i].pos.x);
            expect_float_to_be(333.0f, g->nodes[i].pos.y);
            found_ev = true;
        } else if (g->nodes[i].kind == YSGRAPH_NODE_CALL && strcmp(g->nodes[i].name, "yhost_log") == 0) {
            expect_to_be_false(g->nodes[i].has_explicit_layout);
            expect_to_be_true(g->nodes[i].pos.x > 0.0f && g->nodes[i].pos.y > 0.0f);
            found_log = true;
        }
    }
    expect_to_be_true(found_ev && found_log);

    yfree(out);
    yscript_graph_destroy(g);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_script_graph_layout_and_sync"));
    return true;
}

// ---- Test 3: Visual authoring (OnUpdate + OnTriggerEnter) -> runnable `.yscript` ----

static u8 test_script_graph_authoring_runs_in_vm(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    YSCRIPT_GRAPH* g = yscript_graph_from_source("", 0, 0);
    expect_to_be_true(g != 0);
    expect_to_be_true(yscript_graph_var_add(g, "speed", "float", "5.0", false) == 0);

    const u32 ev_u = yscript_graph_node_add(g, YSGRAPH_NODE_EVENT, "on_update", (Vector2){{{40.0f, 40.0f}}});
    const u32 call_tr = yscript_graph_node_add(g, YSGRAPH_NODE_CALL, "yhost_translate", (Vector2){{{300.0f, 40.0f}}});
    const u32 vec_n = yscript_graph_node_add(g, YSGRAPH_NODE_MAKE_VEC, "Vector3", (Vector2){{{120.0f, 180.0f}}});
    expect_to_be_true(yscript_graph_pin_set_default(g, vec_n, 0, "speed * dt"));
    expect_to_be_true(yscript_graph_link_connect(g, ev_u, 0, call_tr, 0, 0, 0));
    expect_to_be_true(yscript_graph_link_connect(g, vec_n, 0, call_tr, 2U, 0, 0));

    const u32 ev_trig = yscript_graph_node_add(g, YSGRAPH_NODE_EVENT, "on_trigger_enter", (Vector2){{{40.0f, 320.0f}}});
    const u32 call_log = yscript_graph_node_add(g, YSGRAPH_NODE_CALL, "yhost_log", (Vector2){{{300.0f, 320.0f}}});
    expect_to_be_true(yscript_graph_link_connect(g, ev_trig, 0, call_log, 0, 0, 0));

    u64 src_len = 0;
    char* src = yscript_graph_to_source(g, 0, &src_len);
    expect_to_be_true(src != 0);
    expect_to_be_true(strstr(src, "func on_update(dt: float)") != 0);
    expect_to_be_true(strstr(src, "func on_trigger_enter(other: Entity)") != 0);
    expect_to_be_true(strstr(src, "yhost_translate(self, Vector3(speed * dt, 0.0, 0.0));") != 0);

    // Execute the graph-authored `.yscript` in the VM and verify the entity actually translates.
    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_BACKEND_ID bid = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)script_yscript_backend_register(rt, 0, &bid));
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){0});
    YSCRIPT_WORLD_HANDLE wh = yhost_world_register(rt, &(YHOST_WORLD_BINDING){.world = tree->world, .tree = tree});
    const ENTITY_HANDLE ent = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, 0}}, 1);

    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "authored.yscript", .bytes = (const u8*)src, .byte_size = src_len, .capabilities = YSCRIPT_CAP_SAFE_DEFAULT}, &mod));
    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_create(rt, mod, ent, &inst));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &(YSCRIPT_CALL_ARGS){.entity = ent, .world = wh, .delta_time = 2.0f}));

    const TRANSFORM_COMP* tr = yworld_get(tree->world, ent, tree->transform);
    expect_to_be_true(tr != 0);
    expect_float_to_be(10.0f, tr->position.x);

    (void)yhost_world_unregister(wh);
    yscript_runtime_destroy(rt);
    scene_tree_destroy(tree);
    yfree(src);
    yscript_graph_destroy(g);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_script_graph_authoring_runs_in_vm"));
    return true;
}

// ---- Test 4: Socket compatibility, cycle rejection & VM fuel guard ----

static u8 test_script_graph_validation_and_fuel_guard(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    YSCRIPT_GRAPH* g = yscript_graph_from_source("", 0, 0);
    const u32 a = yscript_graph_node_add(g, YSGRAPH_NODE_CALL, "yhost_log", (Vector2){{{0, 0}}});
    const u32 b = yscript_graph_node_add(g, YSGRAPH_NODE_CALL, "yhost_log", (Vector2){{{200, 0}}});
    const u32 m1 = yscript_graph_node_add(g, YSGRAPH_NODE_MATH, "+", (Vector2){{{0, 200}}});
    const u32 m2 = yscript_graph_node_add(g, YSGRAPH_NODE_MATH, "*", (Vector2){{{200, 200}}});

    char err[128] = {0};
    // Flow -> Data rejected.
    expect_to_be_false(yscript_graph_link_connect(g, a, 0, b, 1U, err, sizeof(err)));
    // Data -> Flow rejected.
    expect_to_be_false(yscript_graph_link_connect(g, m1, 0, b, 0, err, sizeof(err)));
    // Self link rejected.
    expect_to_be_false(yscript_graph_link_connect(g, a, 0, a, 0, err, sizeof(err)));
    // Flow cycle rejected.
    expect_to_be_true(yscript_graph_link_connect(g, a, 0, b, 0, err, sizeof(err)));
    expect_to_be_false(yscript_graph_link_connect(g, b, 0, a, 0, err, sizeof(err)));
    // Data cycle rejected.
    expect_to_be_true(yscript_graph_link_connect(g, m1, 0, m2, 0, err, sizeof(err)));
    expect_to_be_false(yscript_graph_link_connect(g, m2, 0, m1, 0, err, sizeof(err)));

    yscript_graph_destroy(g);

    // Infinite While(true) graph compiles and aborts cleanly under VM fuel budget.
    YSCRIPT_GRAPH* lg = yscript_graph_from_source("", 0, 0);
    const u32 ev = yscript_graph_node_add(lg, YSGRAPH_NODE_EVENT, "on_update", (Vector2){{{0, 0}}});
    const u32 wh = yscript_graph_node_add(lg, YSGRAPH_NODE_WHILE, "", (Vector2){{{200, 0}}});
    expect_to_be_true(yscript_graph_pin_set_default(lg, wh, 1U, "true"));
    expect_to_be_true(yscript_graph_link_connect(lg, ev, 0, wh, 0, 0, 0));
    u64 llen = 0;
    char* lsrc = yscript_graph_to_source(lg, 0, &llen);

    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_BACKEND_ID bid = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)script_yscript_backend_register(rt, 0, &bid));
    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "while_true.yscript", .bytes = (const u8*)lsrc, .byte_size = llen, .tick_fuel_budget = 200U}, &mod));
    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_create(rt, mod, (ENTITY_HANDLE){1, 1}, &inst));
    expect_should_be((long long)YSCRIPT_ERR_FUEL_EXHAUSTED, (long long)yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &(YSCRIPT_CALL_ARGS){.delta_time = 0.016f}));
    yscript_runtime_destroy(rt);
    yfree(lsrc);
    yscript_graph_destroy(lg);

    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_script_graph_validation_and_fuel_guard"));
    return true;
}

// ---- Test 5: Live execution line trace & node/wire highlight ----

static u8 test_script_graph_exec_highlight(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    const char* src =
        "var flag: bool = true;\n"
        "var taken: int = 0;\n"
        "func on_update(dt: float) {\n"
        "    if (flag) {\n"
        "        taken = 1;\n"
        "    } else {\n"
        "        taken = 2;\n"
        "    }\n"
        "}\n";
    YSCRIPT_GRAPH* g = yscript_graph_from_source(src, (u64)strlen(src), 0);
    expect_to_be_true(g != 0);
    u64 clen = 0;
    char* csrc = yscript_graph_to_source(g, 0, &clen);
    expect_to_be_true(csrc != 0);

    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_BACKEND_ID bid = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)script_yscript_backend_register(rt, 0, &bid));
    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "trace.yscript", .bytes = (const u8*)csrc, .byte_size = clen}, &mod));
    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_create(rt, mod, (ENTITY_HANDLE){1, 1}, &inst));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &(YSCRIPT_CALL_ARGS){.delta_time = 0.016f}));

    u32 lines[64];
    u64 seq = 0;
    u32 count = script_yscript_instance_exec_trace(rt, inst, lines, 64U, &seq);
    expect_to_be_true(count > 0 && seq > 0);
    yscript_graph_mark_active_lines(g, lines, count, 1.0f);

    b8 branch_lit = false, taken_lit = false, untaken_lit = false;
    for (u32 i = 0; i < g->node_count; ++i) {
        const YSGRAPH_NODE* n = &g->nodes[i];
        if (n->kind == YSGRAPH_NODE_BRANCH) branch_lit = n->exec_highlight > 0.0f;
        if (n->kind == YSGRAPH_NODE_SET_VAR && n->inputs[1].default_expr && strcmp(n->inputs[1].default_expr, "1") == 0) {
            taken_lit = n->exec_highlight > 0.0f;
        }
        if (n->kind == YSGRAPH_NODE_SET_VAR && n->inputs[1].default_expr && strcmp(n->inputs[1].default_expr, "2") == 0) {
            untaken_lit = n->exec_highlight > 0.0f;
        }
    }
    expect_to_be_true(branch_lit);
    expect_to_be_true(taken_lit);
    expect_to_be_false(untaken_lit);

    b8 any_link_active = false;
    for (u32 i = 0; i < g->link_count; ++i) {
        if (yscript_graph_link_is_active(g, i)) any_link_active = true;
    }
    expect_to_be_true(any_link_active);

    yscript_graph_highlight_decay(g, 1.5f);
    for (u32 i = 0; i < g->node_count; ++i) expect_float_to_be(0.0f, g->nodes[i].exec_highlight);

    yscript_runtime_destroy(rt);
    yfree(csrc);
    yscript_graph_destroy(g);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_script_graph_exec_highlight"));
    return true;
}

void script_graph_register_tests(void) {
    test_manager_register_test(test_script_graph_lossless_roundtrip, "script_graph: lossless text -> graph -> text round-trip and error recovery");
    test_manager_register_test(test_script_graph_layout_and_sync, "script_graph: compact # @layout metadata and live sync auto-layout");
    test_manager_register_test(test_script_graph_authoring_runs_in_vm, "script_graph: visual authoring OnUpdate/OnTriggerEnter runs in VM");
    test_manager_register_test(test_script_graph_validation_and_fuel_guard, "script_graph: socket types, cycle rejection, and While(true) fuel guard");
    test_manager_register_test(test_script_graph_exec_highlight, "script_graph: live execution trace highlighting and decay");
}

#else

static u8 test_script_graph_disabled_stub(void) {
    expect_to_be_false(yscript_graph_is_available());
    return true;
}

void script_graph_register_tests(void) {
    test_manager_register_test(test_script_graph_disabled_stub, "script_graph: disabled opt-out stub returns unavailable");
}

#endif
