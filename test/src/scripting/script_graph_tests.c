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
        "    log(\"ready\");  # boot\n"
        "}\n"
        "\n"
        "func on_update(dt: float) {\n"
        "    var arr: Array = [1, 2, 3];\n"
        "    var first: int = arr[0];\n"
        "    var calc: float = (speed + 5.0) * SCALE;\n"
        "    if (calc > 10.0) {\n"
        "        translate(Vector3(calc * dt, 0.0, 0.0));\n"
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
        "    log(\"kept\");\n"
        "}\n";
    YSCRIPT_GRAPH* bg = yscript_graph_from_source(broken, (u64)strlen(broken), 0);
    expect_to_be_true(bg != 0);
    expect_to_be_true(bg->has_errors);
    u64 b_len = 0;
    char* b_out = yscript_graph_to_source(bg, 0, &b_len);
    expect_to_be_true(b_out != 0);
    expect_to_be_true(strstr(b_out, "var broken = ;") != 0);
    expect_to_be_true(strstr(b_out, "log(\"kept\");") != 0);
    yfree(b_out);
    yscript_graph_destroy(bg);

    // Verify namespaced calls parse as structured CALL/PURE_CALL nodes (not fallback Code/Expression).
    const char* ns_src =
        "func on_update(dt: float) {\n"
        "    if (Input.action_down(\"jump\")) {\n"
        "        Audio.play();\n"
        "        Physics.add_impulse(Vector3(0.0, 5.0, 0.0));\n"
        "        Events.emit(Name(\"jump\"), 1);\n"
        "    }\n"
        "}\n";
    YSCRIPT_GRAPH* nsg = yscript_graph_from_source(ns_src, (u64)strlen(ns_src), 0);
    expect_to_be_true(nsg != 0 && !nsg->has_errors);
    b8 saw_input = false, saw_audio = false, saw_phys = false, saw_ev = false, saw_name = false;
    for (u32 i = 0; i < nsg->node_count; ++i) {
        const YSGRAPH_NODE* n = &nsg->nodes[i];
        expect_to_be_true(n->kind != YSGRAPH_NODE_CODE && n->kind != YSGRAPH_NODE_EXPR);
        if (n->kind == YSGRAPH_NODE_PURE_CALL && strcmp(n->name, "Input.action_down") == 0) saw_input = true;
        if (n->kind == YSGRAPH_NODE_CALL && strcmp(n->name, "Audio.play") == 0) saw_audio = true;
        if (n->kind == YSGRAPH_NODE_CALL && strcmp(n->name, "Physics.add_impulse") == 0) saw_phys = true;
        if (n->kind == YSGRAPH_NODE_CALL && strcmp(n->name, "Events.emit") == 0) saw_ev = true;
        if (n->kind == YSGRAPH_NODE_PURE_CALL && strcmp(n->name, "Name") == 0) saw_name = true;
    }
    expect_to_be_true(saw_input && saw_audio && saw_phys && saw_ev && saw_name);
    u64 ns_len = 0;
    char* ns_out = yscript_graph_to_source(nsg, 0, &ns_len);
    expect_to_be_true(ns_out != 0 && strcmp(ns_src, ns_out) == 0);
    yfree(ns_out);
    yscript_graph_destroy(nsg);

    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_script_graph_lossless_roundtrip"));
    return true;
}

// ---- Test 2: Pure `.yscript`, `.yscript.graph` sidecar, ghost lifecycle hooks & live sync ----

static u8 test_script_graph_layout_and_sync(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    const char* src =
        "var speed: float = 5.0;\n"
        "\n"
        "func on_update(dt: float) {\n"
        "    translate(Vector3(speed * dt, 0.0, 0.0));\n"
        "}\n";

    YSCRIPT_GRAPH* g = yscript_graph_from_source(src, (u64)strlen(src), 0);
    expect_to_be_true(g != 0);

    // All 5 canonical lifecycle hooks exist by default (on_update active, others ghost stubs).
    u32 lc_total = 0, lc_ghost = 0, ev_id = YSGRAPH_NONE;
    for (u32 i = 0; i < g->node_count; ++i) {
        const YSGRAPH_NODE* n = &g->nodes[i];
        if (n->kind == YSGRAPH_NODE_EVENT && n->is_lifecycle) {
            ++lc_total;
            if (n->is_ghost) ++lc_ghost;
            if (strcmp(n->name, "on_update") == 0) {
                ev_id = n->id;
                expect_to_be_false(n->is_ghost);
            }
        }
    }
    expect_should_be(5LL, (long long)lc_total);
    expect_should_be(4LL, (long long)lc_ghost);
    expect_to_be_true(ev_id != YSGRAPH_NONE);

    // Re-adding an existing lifecycle hook reuses it instead of duplicating.
    const u32 reused = yscript_graph_node_add(g, YSGRAPH_NODE_EVENT, "on_create", (Vector2){{{55.0f, 66.0f}}});
    expect_to_be_true(reused != YSGRAPH_NONE);
    u32 create_count = 0;
    for (u32 i = 0; i < g->node_count; ++i) {
        if (g->nodes[i].kind == YSGRAPH_NODE_EVENT && strcmp(g->nodes[i].name, "on_create") == 0) {
            ++create_count;
            expect_to_be_false(g->nodes[i].is_ghost);
        }
    }
    expect_should_be(1LL, (long long)create_count);
    // Deleting a lifecycle hook resets it to ghost instead of removing it.
    expect_to_be_true(yscript_graph_node_delete(g, reused));
    i32 cidx = yscript_graph_node_find(g, reused);
    expect_to_be_true(cidx >= 0 && g->nodes[cidx].is_ghost);

    // Emitted `.yscript` must be pure code with NO `# @layout` or `# @node` comments and no ghost stubs.
    u64 out_len = 0;
    char* out = yscript_graph_to_source(g, 0, &out_len);
    expect_to_be_true(out != 0);
    expect_to_be_true(strstr(out, "# @layout") == 0);
    expect_to_be_true(strstr(out, "# @node") == 0);
    expect_to_be_true(strstr(out, "func on_destroy") == 0);
    expect_to_be_true(strstr(out, "func on_update") != 0);
    yfree(out);

    // Move on_update, collapse it, and add two linked unwired draft nodes.
    expect_to_be_true(yscript_graph_node_move(g, ev_id, (Vector2){{{222.0f, 333.0f}}}));
    g->nodes[yscript_graph_node_find(g, ev_id)].collapsed = true;
    const u32 draft_math = yscript_graph_node_add(g, YSGRAPH_NODE_MATH, "+", (Vector2){{{500.0f, 200.0f}}});
    const u32 draft_call = yscript_graph_node_add(g, YSGRAPH_NODE_CALL, "log", (Vector2){{{760.0f, 200.0f}}});
    expect_to_be_true(yscript_graph_pin_set_default(g, draft_math, 0, "42.0"));
    expect_to_be_true(yscript_graph_link_connect(g, draft_math, 0, draft_call, 1U, 0, 0));
    expect_to_be_true(yscript_graph_has_sidecar_data(g));

    // Reroutes of the draft's link: in the order of the wire, whatever order they are added in.
    YSGRAPH_LINK draft_link = {.from_node = draft_math, .to_node = draft_call, .to_pin = 1U};
    expect_to_be_true(yscript_graph_reroute_insert(g, &draft_link, 0, (Vector2){{{650.0f, 90.0f}}}));
    expect_to_be_true(yscript_graph_reroute_insert(g, &draft_link, 0, (Vector2){{{600.0f, 80.0f}}}));
    draft_link.to_pin = 5U;
    expect_to_be_false(yscript_graph_reroute_insert(g, &draft_link, 0, (Vector2){{{0.0f, 0.0f}}}));
    draft_link.to_pin = 1U;

    // Sidecar path & round-trip serialization.
    char sc_path[128];
    expect_to_be_true(yscript_graph_sidecar_path("res://scripts/demo.yscript", sc_path, sizeof(sc_path)));
    expect_to_be_true(strcmp(sc_path, "res://scripts/demo.yscript.graph") == 0);
    u64 sc_len = 0;
    char* sc_text = yscript_graph_sidecar_to_text(g, 0, &sc_len);
    expect_to_be_true(sc_text != 0 && sc_len > 0);
    expect_to_be_true(strstr(sc_text, "ev:on_update = x=222 y=333 collapsed=1") != 0);
    expect_to_be_true(strstr(sc_text, "[draft_nodes]") != 0);
    expect_to_be_true(strstr(sc_text, "[draft_links]") != 0);
    expect_to_be_true(strstr(sc_text, "[reroutes]") != 0);

    // Load into a fresh graph and verify layout, collapsed, draft nodes, and draft links restore cleanly.
    YSCRIPT_GRAPH* g2 = yscript_graph_from_source(src, (u64)strlen(src), 0);
    expect_to_be_true(yscript_graph_sidecar_apply_text(g2, sc_text, sc_len));
    b8 g2_ev_ok = false, g2_draft_math = false, g2_draft_link = false;
    for (u32 i = 0; i < g2->node_count; ++i) {
        const YSGRAPH_NODE* n = &g2->nodes[i];
        if (n->kind == YSGRAPH_NODE_EVENT && strcmp(n->name, "on_update") == 0) {
            expect_float_to_be(222.0f, n->pos.x);
            expect_float_to_be(333.0f, n->pos.y);
            expect_to_be_true(n->collapsed);
            g2_ev_ok = true;
        }
        if (n->kind == YSGRAPH_NODE_MATH && n->inputs[0].default_expr && strcmp(n->inputs[0].default_expr, "42.0") == 0) {
            expect_float_to_be(500.0f, n->pos.x);
            g2_draft_math = true;
        }
    }
    for (u32 i = 0; i < g2->link_count; ++i) {
        if (!g2->links[i].is_flow && g2->links[i].to_pin == 1U) g2_draft_link = true;
    }
    expect_to_be_true(g2_ev_ok && g2_draft_math && g2_draft_link);
    expect_should_be(2, g2->reroute_count);
    expect_float_to_be(600.0f, g2->reroutes[0].pos.x);
    expect_float_to_be(650.0f, g2->reroutes[1].pos.x);
    expect_float_to_be(90.0f, g2->reroutes[1].pos.y);
    // Without the wire there are none.
    expect_to_be_true(yscript_graph_link_disconnect_input(g2, g2->reroutes[0].link.to_node, 1U));
    expect_should_be(0, g2->reroute_count);
    yfree(sc_text);
    yscript_graph_destroy(g2);

    // Live sync preserves stable node IDs, unwired draft nodes, and existing positions when auto_layout=false.
    const char* edited =
        "var speed: float = 5.0;\n"
        "\n"
        "func on_update(dt: float) {\n"
        "    translate(Vector3(speed * dt, 0.0, 0.0));\n"
        "    log(\"added\");\n"
        "}\n";
    expect_to_be_true(yscript_graph_sync_from_source_ex(g, edited, (u64)strlen(edited), false));
    i32 ev_idx_after = yscript_graph_node_find(g, ev_id);
    expect_to_be_true(ev_idx_after >= 0 && strcmp(g->nodes[ev_idx_after].name, "on_update") == 0);
    expect_float_to_be(222.0f, g->nodes[ev_idx_after].pos.x);
    expect_float_to_be(333.0f, g->nodes[ev_idx_after].pos.y);

    b8 draft_kept = false, log_added = false;
    for (u32 i = 0; i < g->node_count; ++i) {
        if (g->nodes[i].kind == YSGRAPH_NODE_MATH && g->nodes[i].inputs[0].default_expr && strcmp(g->nodes[i].inputs[0].default_expr, "42.0") == 0) {
            draft_kept = true;
        }
        if (g->nodes[i].kind == YSGRAPH_NODE_CALL && strcmp(g->nodes[i].name, "log") == 0 &&
            g->nodes[i].inputs[1].default_expr && strcmp(g->nodes[i].inputs[1].default_expr, "\"added\"") == 0) {
            log_added = true;
        }
    }
    expect_to_be_true(draft_kept && log_added);

    // Editing the text keeps the reroutes too. Only the selected ones are removed, and all when nodes are arranged.
    expect_should_be(2, g->reroute_count);
    g->reroutes[0].selected = false;
    g->reroutes[1].selected = true;
    expect_to_be_true(yscript_graph_reroutes_remove(g, true));
    expect_should_be(1, g->reroute_count);
    expect_float_to_be(600.0f, g->reroutes[0].pos.x);
    expect_to_be_false(yscript_graph_reroutes_remove(g, true));
    yscript_graph_auto_layout(g, true);
    expect_should_be(0, g->reroute_count);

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
    const u32 call_tr = yscript_graph_node_add(g, YSGRAPH_NODE_CALL, "translate", (Vector2){{{300.0f, 40.0f}}});
    const u32 vec_n = yscript_graph_node_add(g, YSGRAPH_NODE_MAKE_VEC, "Vector3", (Vector2){{{120.0f, 180.0f}}});
    expect_to_be_true(yscript_graph_pin_set_default(g, vec_n, 0, "speed * dt"));
    expect_to_be_true(yscript_graph_link_connect(g, ev_u, 0, call_tr, 0, 0, 0));
    expect_to_be_true(yscript_graph_link_connect(g, vec_n, 0, call_tr, 1U, 0, 0));

    const u32 ev_trig = yscript_graph_node_add(g, YSGRAPH_NODE_EVENT, "on_trigger_enter", (Vector2){{{40.0f, 320.0f}}});
    const u32 call_log = yscript_graph_node_add(g, YSGRAPH_NODE_CALL, "log", (Vector2){{{300.0f, 320.0f}}});
    expect_to_be_true(yscript_graph_link_connect(g, ev_trig, 0, call_log, 0, 0, 0));

    u64 src_len = 0;
    char* src = yscript_graph_to_source(g, 0, &src_len);
    expect_to_be_true(src != 0);
    expect_to_be_true(strstr(src, "func on_update(dt: float)") != 0);
    expect_to_be_true(strstr(src, "func on_trigger_enter(other: Entity)") != 0);
    expect_to_be_true(strstr(src, "translate(Vector3(speed * dt, 0.0, 0.0));") != 0);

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
    const u32 a = yscript_graph_node_add(g, YSGRAPH_NODE_CALL, "log", (Vector2){{{0, 0}}});
    const u32 b = yscript_graph_node_add(g, YSGRAPH_NODE_CALL, "log", (Vector2){{{200, 0}}});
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

static u8 test_script_graph_breakpoints_and_debug_sync(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    const char* src =
        "var speed: float = 2.0;\n"
        "func on_update(dt: float) {\n"
        "    translate(Vector3(speed * dt, 0.0, 0.0));\n"
        "}\n";
    YSCRIPT_GRAPH* g = yscript_graph_from_source(src, strlen(src), 0);
    expect_to_be_true(g != 0);

    // Find the `translate` call node and toggle breakpoint via node.
    u32 call_id = YSGRAPH_NONE;
    for (u32 i = 0; i < g->node_count; ++i) {
        if (g->nodes[i].kind == YSGRAPH_NODE_CALL) { call_id = g->nodes[i].id; break; }
    }
    expect_to_be_true(call_id != YSGRAPH_NONE);
    expect_to_be_true(yscript_graph_breakpoint_toggle_node(g, call_id));
    i32 cidx = yscript_graph_node_find(g, call_id);
    expect_to_be_true(cidx >= 0 && g->nodes[cidx].has_breakpoint);
    const u32 orig_line = g->nodes[cidx].source_line;
    expect_to_be_true(yscript_graph_breakpoint_has_line(g, orig_line));

    // Debug current line sets is_debug_current.
    yscript_graph_debug_set_current_line(g, orig_line);
    expect_to_be_true(g->nodes[cidx].is_debug_current);

    // Sync with an inserted blank line at top remaps breakpoint to shifted line.
    const char* shifted =
        "\n"
        "var speed: float = 2.0;\n"
        "func on_update(dt: float) {\n"
        "    translate(Vector3(speed * dt, 0.0, 0.0));\n"
        "}\n";
    expect_to_be_true(yscript_graph_sync_from_source(g, shifted, strlen(shifted)));
    cidx = yscript_graph_node_find(g, call_id);
    expect_to_be_true(cidx >= 0 && g->nodes[cidx].has_breakpoint);
    expect_to_be_true(g->nodes[cidx].source_line == orig_line + 1U);
    expect_to_be_true(yscript_graph_breakpoint_has_line(g, orig_line + 1U));

    yscript_graph_breakpoint_clear_all(g);
    expect_should_be(0, (long long)yscript_graph_breakpoint_lines(g, 0, 0));

    yscript_graph_destroy(g);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_script_graph_breakpoints_and_debug_sync"));
    return true;
}

void script_graph_register_tests(void) {
    test_manager_register_test(test_script_graph_lossless_roundtrip, "script_graph: lossless text -> graph -> text round-trip and error recovery");
    test_manager_register_test(test_script_graph_layout_and_sync, "script_graph: compact # @layout metadata and live sync auto-layout");
    test_manager_register_test(test_script_graph_authoring_runs_in_vm, "script_graph: visual authoring OnUpdate/OnTriggerEnter runs in VM");
    test_manager_register_test(test_script_graph_validation_and_fuel_guard, "script_graph: socket types, cycle rejection, and While(true) fuel guard");
    test_manager_register_test(test_script_graph_exec_highlight, "script_graph: live execution trace highlighting and decay");
    test_manager_register_test(test_script_graph_breakpoints_and_debug_sync, "script_graph: synced breakpoints remap across live sync and debug line");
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
