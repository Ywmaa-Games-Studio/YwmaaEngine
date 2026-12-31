#include "aot_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <core/yreflect.h>
#include <input/input_action.h>
#include <scene/scene_tree.h>
#include <scripting/script_yscript.h>
#include <scripting/yhost_api.h>
#include <scripting/yscript_aot.h>
#include <scripting/yscript_backend.h>
#include <scripting/yscript_graph_bridge.h>
#include <scripting/yscript_transpile.h>

#include <stdio.h>
#include <string.h>

#if defined(YSCRIPT_AOT_TEST_FIXTURES) && YSCRIPT_AOT_TEST_FIXTURES

// Generated at build time by tools/script_transpiler (C99 and Zig).
extern const YSCRIPT_AOT_MODULE* text_kitchen_c99_aot_module(void);
extern const YSCRIPT_AOT_MODULE* graph_mover_c99_aot_module(void);
extern const YSCRIPT_AOT_MODULE* text_kitchen_zig_aot_module(void);
extern const YSCRIPT_AOT_MODULE* graph_mover_zig_aot_module(void);

typedef struct AOT_MOCK_SVC {
    u32 impulse_calls;
    u32 audio_play_calls;
    Vector3 last_impulse;
} AOT_MOCK_SVC;

static b8 aot_mock_impulse(void* ctx, ENTITY_HANDLE e, Vector3 im) {
    (void)e;
    AOT_MOCK_SVC* s = ctx;
    ++s->impulse_calls;
    s->last_impulse = im;
    return true;
}

static b8 aot_mock_audio_play(void* ctx, ENTITY_HANDLE e) {
    (void)e;
    AOT_MOCK_SVC* s = ctx;
    ++s->audio_play_calls;
    return true;
}

static const YHOST_PHYSICS_OPS g_aot_phys_ops = {.impulse_add = aot_mock_impulse};
static const YHOST_AUDIO_OPS g_aot_audio_ops = {.play = aot_mock_audio_play};

typedef struct AOT_RUN_OUTPUT {
    i32 counter;
    i64 last_event_val;
    f32 accum;
    f32 total_dist;
    i32 ticks;
    char label[64];
    Vector3 offset;
    Vector3 entity_pos;
    u32 impulse_calls;
    u32 audio_play_calls;
    u32 event_count;
    u64 snap_size;
    u8 snap[4096];
} AOT_RUN_OUTPUT;

static b8 run_scenario_kitchen(
    YSCRIPT_RUNTIME* rt,
    YSCRIPT_MODULE_HANDLE mod,
    AOT_RUN_OUTPUT* out) {
    memset(out, 0, sizeof(*out));
    SCENE_TREE* tree = scene_tree_create(0);
    if (!tree) return false;

    INPUT_ACTION_MAP imap;
    input_action_map_init(&imap);
    INPUT_ACTION jump_act = input_action_add(&imap, "jump", INPUT_ACTION_BUTTON, 0);
    INPUT_ACTION_SNAPSHOT isnap = {0};
    input_action_snapshot_begin(&isnap, 1);
    input_action_set(&isnap, jump_act, true, (Vector2){{{1.0f, 0.0f}}});

    AOT_MOCK_SVC svc = {0};
    YSCRIPT_WORLD_HANDLE wh = yhost_world_register(rt, &(YHOST_WORLD_BINDING){
        .world = tree->world,
        .tree = tree,
        .input_map = &imap,
        .input_snapshot = &isnap,
        .physics_ops = &g_aot_phys_ops,
        .physics_ops_ctx = &svc,
        .audio_ops = &g_aot_audio_ops,
        .audio_ops_ctx = &svc,
    });
    if (!yscript_world_handle_is_valid(wh)) {
        scene_tree_destroy(tree);
        return false;
    }
    ENTITY_HANDLE ent = yhost_entity_spawn(wh, yname_create("hero"));

    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    E_YSCRIPT_STATUS st = yscript_instance_create(rt, mod, ent, &inst);
    if (st != YSCRIPT_OK) {
        (void)yhost_world_unregister(wh);
        scene_tree_destroy(tree);
        return false;
    }

    // Override reflected `speed` property before running.
    f32 speed_override = 6.0f;
    if (yscript_instance_property_set(rt, inst, yname_hash("speed"), &speed_override, sizeof(speed_override)) != YSCRIPT_OK) {
        (void)yscript_instance_destroy(rt, inst);
        (void)yhost_world_unregister(wh);
        scene_tree_destroy(tree);
        return false;
    }

    const YSCRIPT_CALL_ARGS cargs = {.world = wh, .entity = ent, .delta_time = 0.25f, .time = 0.25, .tick = 1};
    st = yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_CREATE, &cargs);
    if (st == YSCRIPT_OK) st = yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_FIXED_UPDATE, &cargs);
    if (st == YSCRIPT_OK) st = yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &cargs);

    YSCRIPT_EVENT ev = {.name = yname_hash("ping"), .sender = ent};
    ev.payload.i64_val[0] = 7;
    YSCRIPT_CALL_ARGS ecargs = cargs;
    ecargs.event = &ev;
    if (st == YSCRIPT_OK) st = yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_EVENT, &ecargs);

    // Save deterministic "YSSP" snapshot BEFORE on_destroy.
    if (st == YSCRIPT_OK) {
        st = yscript_instance_snapshot_save(rt, inst, out->snap, sizeof(out->snap), &out->snap_size);
    }

    if (st == YSCRIPT_OK) {
        (void)yscript_instance_property_get(rt, inst, yname_hash("counter"), &out->counter, sizeof(out->counter));
        (void)yscript_instance_property_get(rt, inst, yname_hash("last_event_val"), &out->last_event_val, sizeof(out->last_event_val));
        (void)yscript_instance_property_get(rt, inst, yname_hash("accum"), &out->accum, sizeof(out->accum));
        (void)yscript_instance_property_get(rt, inst, yname_hash("label"), out->label, sizeof(out->label));
        (void)yscript_instance_property_get(rt, inst, yname_hash("offset"), &out->offset, sizeof(out->offset));
        (void)yhost_position_get(wh, ent, &out->entity_pos);
    }

    // Drain emitted events.
    YSCRIPT_EVENT popped;
    while (yhost_event_pop(wh, &popped)) ++out->event_count;

    // Test snapshot restore: call on_destroy (mutates active/label), then restore snapshot!
    if (st == YSCRIPT_OK) {
        (void)yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_DESTROY, &cargs);
        st = yscript_instance_snapshot_restore(rt, inst, out->snap, out->snap_size);
        b8 active_after = false;
        (void)yscript_instance_property_get(rt, inst, yname_hash("active"), &active_after, sizeof(active_after));
        if (!active_after) st = YSCRIPT_ERR_RUNTIME_TRAP;
    }

    out->impulse_calls = svc.impulse_calls;
    out->audio_play_calls = svc.audio_play_calls;

    (void)yscript_instance_destroy(rt, inst);
    (void)yhost_world_unregister(wh);
    scene_tree_destroy(tree);
    return st == YSCRIPT_OK;
}

static b8 run_scenario_graph(
    YSCRIPT_RUNTIME* rt,
    YSCRIPT_MODULE_HANDLE mod,
    AOT_RUN_OUTPUT* out) {
    memset(out, 0, sizeof(*out));
    SCENE_TREE* tree = scene_tree_create(0);
    if (!tree) return false;

    INPUT_ACTION_MAP imap;
    input_action_map_init(&imap);
    INPUT_ACTION fire_act = input_action_add(&imap, "fire", INPUT_ACTION_BUTTON, 0);
    INPUT_ACTION_SNAPSHOT isnap = {0};
    input_action_snapshot_begin(&isnap, 1);
    input_action_set(&isnap, fire_act, true, (Vector2){{{1.0f, 0.0f}}});

    AOT_MOCK_SVC svc = {0};
    YSCRIPT_WORLD_HANDLE wh = yhost_world_register(rt, &(YHOST_WORLD_BINDING){
        .world = tree->world,
        .tree = tree,
        .input_map = &imap,
        .input_snapshot = &isnap,
        .audio_ops = &g_aot_audio_ops,
        .audio_ops_ctx = &svc,
    });
    ENTITY_HANDLE ent = yhost_entity_spawn(wh, yname_create("mover"));
    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    E_YSCRIPT_STATUS st = yscript_instance_create(rt, mod, ent, &inst);
    if (st == YSCRIPT_OK) {
        const YSCRIPT_CALL_ARGS cargs = {.world = wh, .entity = ent, .delta_time = 0.5f, .time = 0.5, .tick = 1};
        st = yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_CREATE, &cargs);
        for (u32 i = 0; st == YSCRIPT_OK && i < 4; ++i) {
            st = yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &cargs);
        }
        if (st == YSCRIPT_OK) {
            (void)yscript_instance_property_get(rt, inst, yname_hash("ticks"), &out->ticks, sizeof(out->ticks));
            (void)yscript_instance_property_get(rt, inst, yname_hash("total_dist"), &out->total_dist, sizeof(out->total_dist));
            (void)yhost_position_get(wh, ent, &out->entity_pos);
            st = yscript_instance_snapshot_save(rt, inst, out->snap, sizeof(out->snap), &out->snap_size);
        }
        YSCRIPT_EVENT popped;
        while (yhost_event_pop(wh, &popped)) ++out->event_count;
        (void)yscript_instance_destroy(rt, inst);
    }
    out->audio_play_calls = svc.audio_play_calls;
    (void)yhost_world_unregister(wh);
    scene_tree_destroy(tree);
    return st == YSCRIPT_OK;
}

static u8 test_aot_c99_zig_parity_and_snapshots(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    expect_to_be_true(rt != 0);

    YSCRIPT_BACKEND_ID aot_id = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be(YSCRIPT_OK, yscript_aot_backend_register(rt, 0, &aot_id));

    YSCRIPT_MODULE_HANDLE c99_k = YSCRIPT_MODULE_HANDLE_INVALID;
    YSCRIPT_MODULE_HANDLE zig_k = YSCRIPT_MODULE_HANDLE_INVALID;
    YSCRIPT_MODULE_HANDLE c99_g = YSCRIPT_MODULE_HANDLE_INVALID;
    YSCRIPT_MODULE_HANDLE zig_g = YSCRIPT_MODULE_HANDLE_INVALID;

    expect_should_be(YSCRIPT_OK, yscript_aot_module_load(rt, aot_id, text_kitchen_c99_aot_module(), &c99_k));
    expect_should_be(YSCRIPT_OK, yscript_aot_module_load(rt, aot_id, text_kitchen_zig_aot_module(), &zig_k));
    expect_should_be(YSCRIPT_OK, yscript_aot_module_load(rt, aot_id, graph_mover_c99_aot_module(), &c99_g));
    expect_should_be(YSCRIPT_OK, yscript_aot_module_load(rt, aot_id, graph_mover_zig_aot_module(), &zig_g));

    // Reflected schema must be valid and preserve @old_name and @range metadata.
    const YSTRUCT_DESC* schema = yscript_module_reflect(rt, c99_k);
    expect_to_be_true(schema != 0 && ystruct_check(schema));
    expect_to_be_true(schema->property_count >= 7U);
    expect_to_be_true(schema->properties[0].old_name != 0 && strcmp(schema->properties[0].old_name, "legacy_speed") == 0);
    expect_float_to_be(100.0f, (f32)schema->properties[0].max);

    AOT_RUN_OUTPUT out_c99_k, out_zig_k, out_c99_g, out_zig_g;
    expect_to_be_true(run_scenario_kitchen(rt, c99_k, &out_c99_k));
    expect_to_be_true(run_scenario_kitchen(rt, zig_k, &out_zig_k));
    expect_to_be_true(run_scenario_graph(rt, c99_g, &out_c99_g));
    expect_to_be_true(run_scenario_graph(rt, zig_g, &out_zig_g));

    // Expected: fib(7)=13, len(items)=3, ping payload=7 => counter = 23.
    expect_should_be(23, out_c99_k.counter);
    expect_should_be(out_c99_k.counter, out_zig_k.counter);
    expect_should_be(7LL, out_c99_k.last_event_val);
    expect_should_be(out_c99_k.last_event_val, out_zig_k.last_event_val);
    expect_float_to_be(out_c99_k.accum, out_zig_k.accum);
    expect_to_be_true(strcmp(out_c99_k.label, "ready:go") == 0);
    expect_to_be_true(strcmp(out_c99_k.label, out_zig_k.label) == 0);
    expect_float_to_be(3.0f, out_c99_k.offset.x);
    expect_float_to_be(out_c99_k.offset.x, out_zig_k.offset.x);
    expect_float_to_be(1.5f, out_c99_k.entity_pos.x);
    expect_float_to_be(out_c99_k.entity_pos.x, out_zig_k.entity_pos.x);
    expect_should_be(1U, out_c99_k.impulse_calls);
    expect_should_be(1U, out_zig_k.impulse_calls);
    expect_should_be(1U, out_c99_k.audio_play_calls);
    expect_should_be(1U, out_zig_k.audio_play_calls);
    expect_should_be(1U, out_c99_k.event_count);
    expect_should_be(1U, out_zig_k.event_count);

    // Byte-for-byte identical snapshots between C99 and Zig AOT!
    expect_to_be_true(out_c99_k.snap_size > 0);
    expect_should_be((long long)out_c99_k.snap_size, (long long)out_zig_k.snap_size);
    expect_to_be_true(memcmp(out_c99_k.snap, out_zig_k.snap, (size_t)out_c99_k.snap_size) == 0);

    // Graph-authored fixture: ticks = 1 + 4 = 5, dist = 4 * (2.5 * 0.5) = 5.0.
    expect_should_be(5, out_c99_g.ticks);
    expect_should_be(out_c99_g.ticks, out_zig_g.ticks);
    expect_float_to_be(5.0f, out_c99_g.total_dist);
    expect_float_to_be(out_c99_g.total_dist, out_zig_g.total_dist);
    expect_float_to_be(5.0f, out_c99_g.entity_pos.y);
    expect_float_to_be(out_c99_g.entity_pos.y, out_zig_g.entity_pos.y);
    expect_should_be(4U, out_c99_g.audio_play_calls);
    expect_should_be(4U, out_zig_g.audio_play_calls);
    expect_should_be(4U, out_c99_g.event_count);
    expect_should_be(4U, out_zig_g.event_count);
    expect_should_be((long long)out_c99_g.snap_size, (long long)out_zig_g.snap_size);
    expect_to_be_true(memcmp(out_c99_g.snap, out_zig_g.snap, (size_t)out_c99_g.snap_size) == 0);

#if defined(YSCRIPT_YSCRIPT_ENABLED) && YSCRIPT_YSCRIPT_ENABLED
    // Dual-execution parity against the bytecode VM (including byte-for-byte snapshot match!).
    if (script_yscript_is_available()) {
        YSCRIPT_BACKEND_ID vm_id = YSCRIPT_BACKEND_ID_INVALID;
        expect_should_be(YSCRIPT_OK, script_yscript_backend_register(rt, 0, &vm_id));

        const char* kpath = "test/src/scripting/aot_fixtures/text_kitchen.yscript";
        const char* gpath = "test/src/scripting/aot_fixtures/graph_mover.yscript";
        FILE* fk = fopen(kpath, "rb");
        FILE* fg = fopen(gpath, "rb");
        expect_to_be_true(fk != 0 && fg != 0);
        if (fk && fg) {
            fseek(fk, 0, SEEK_END); long ksz = ftell(fk); fseek(fk, 0, SEEK_SET);
            fseek(fg, 0, SEEK_END); long gsz = ftell(fg); fseek(fg, 0, SEEK_SET);
            char* ksrc = yallocate((u64)ksz + 1U, MEMORY_TAG_STRING);
            char* gsrc = yallocate((u64)gsz + 1U, MEMORY_TAG_STRING);
            size_t kn = fread(ksrc, 1, (size_t)ksz, fk); ksrc[kn] = '\0';
            size_t gn = fread(gsrc, 1, (size_t)gsz, fg); gsrc[gn] = '\0';
            fclose(fk); fclose(fg);

            YSCRIPT_MODULE_HANDLE vm_k = YSCRIPT_MODULE_HANDLE_INVALID;
            YSCRIPT_MODULE_HANDLE vm_g = YSCRIPT_MODULE_HANDLE_INVALID;
            expect_should_be(YSCRIPT_OK, yscript_module_load(rt, vm_id, &(YSCRIPT_MODULE_DESC){
                .name = "text_kitchen_vm", .bytes = (const u8*)ksrc, .byte_size = (u64)kn, .capabilities = YSCRIPT_CAP_SAFE_DEFAULT,
            }, &vm_k));
            expect_should_be(YSCRIPT_OK, yscript_module_load(rt, vm_id, &(YSCRIPT_MODULE_DESC){
                .name = "graph_mover_vm", .bytes = (const u8*)gsrc, .byte_size = (u64)gn, .capabilities = YSCRIPT_CAP_SAFE_DEFAULT,
            }, &vm_g));

            AOT_RUN_OUTPUT out_vm_k, out_vm_g;
            expect_to_be_true(run_scenario_kitchen(rt, vm_k, &out_vm_k));
            expect_to_be_true(run_scenario_graph(rt, vm_g, &out_vm_g));

            expect_should_be(out_vm_k.counter, out_c99_k.counter);
            expect_should_be(out_vm_k.last_event_val, out_c99_k.last_event_val);
            expect_float_to_be(out_vm_k.accum, out_c99_k.accum);
            expect_to_be_true(strcmp(out_vm_k.label, out_c99_k.label) == 0);
            expect_float_to_be(out_vm_k.offset.x, out_c99_k.offset.x);
            expect_float_to_be(out_vm_k.entity_pos.x, out_c99_k.entity_pos.x);
            expect_should_be((long long)out_vm_k.snap_size, (long long)out_c99_k.snap_size);
            expect_to_be_true(memcmp(out_vm_k.snap, out_c99_k.snap, (size_t)out_vm_k.snap_size) == 0);
            expect_to_be_true(memcmp(out_vm_k.snap, out_zig_k.snap, (size_t)out_vm_k.snap_size) == 0);

            expect_should_be(out_vm_g.ticks, out_c99_g.ticks);
            expect_float_to_be(out_vm_g.total_dist, out_c99_g.total_dist);
            expect_should_be((long long)out_vm_g.snap_size, (long long)out_c99_g.snap_size);
            expect_to_be_true(memcmp(out_vm_g.snap, out_c99_g.snap, (size_t)out_vm_g.snap_size) == 0);
            expect_to_be_true(memcmp(out_vm_g.snap, out_zig_g.snap, (size_t)out_vm_g.snap_size) == 0);

            // Verify transpiler determinism (two runs produce byte-for-byte identical C99 and Zig).
            char err[256] = {0};
            u64 c1l = 0, c2l = 0, z1l = 0, z2l = 0;
            const YSCRIPT_TRANSPILE_OPTIONS copts = {.lang = YSCRIPT_TRANSPILE_C99, .source_path = "res://scripts/kitchen.yscript", .symbol_prefix = "det_k", .emit_line_directives = true, .optimize_ir = true};
            const YSCRIPT_TRANSPILE_OPTIONS zopts = {.lang = YSCRIPT_TRANSPILE_ZIG, .source_path = "res://scripts/kitchen.yscript", .symbol_prefix = "det_k", .emit_line_directives = true, .optimize_ir = true};
            char* c1 = yscript_transpile_source(ksrc, (u64)kn, &copts, 0, &c1l, err, sizeof(err));
            char* c2 = yscript_transpile_source(ksrc, (u64)kn, &copts, 0, &c2l, err, sizeof(err));
            char* z1 = yscript_transpile_source(ksrc, (u64)kn, &zopts, 0, &z1l, err, sizeof(err));
            char* z2 = yscript_transpile_source(ksrc, (u64)kn, &zopts, 0, &z2l, err, sizeof(err));
            expect_to_be_true(c1 && c2 && c1l == c2l && memcmp(c1, c2, (size_t)c1l) == 0);
            expect_to_be_true(z1 && z2 && z1l == z2l && memcmp(z1, z2, (size_t)z1l) == 0);
            expect_to_be_true(strstr(c1, "#line ") != 0);
            expect_to_be_true(strstr(z1, "// @yscript ") != 0);
            if (c1) yfree(c1);
            if (c2) yfree(c2);
            if (z1) yfree(z1);
            if (z2) yfree(z2);

#if defined(YSCRIPT_GRAPH_ENABLED) && YSCRIPT_GRAPH_ENABLED
            // Visual Graph round-trip -> C & Zig transpile determinism check.
            if (yscript_graph_is_available()) {
                YSCRIPT_GRAPH* vg = yscript_graph_from_source(gsrc, (u64)gn, 0);
                expect_to_be_true(vg != 0 && !vg->has_errors);
                u64 vg_src_len = 0;
                char* vg_src = yscript_graph_to_source(vg, 0, &vg_src_len);
                expect_to_be_true(vg_src != 0 && vg_src_len > 0);
                u64 vgc1_len = 0, vgc2_len = 0, vgz1_len = 0, vgz2_len = 0;
                const YSCRIPT_TRANSPILE_OPTIONS vg_copts = {.lang = YSCRIPT_TRANSPILE_C99, .source_path = "res://scripts/graph_mover.yscript", .symbol_prefix = "vg_mover", .emit_line_directives = true, .optimize_ir = true};
                const YSCRIPT_TRANSPILE_OPTIONS vg_zopts = {.lang = YSCRIPT_TRANSPILE_ZIG, .source_path = "res://scripts/graph_mover.yscript", .symbol_prefix = "vg_mover", .emit_line_directives = true, .optimize_ir = true};
                char* vgc1 = yscript_transpile_source(vg_src, vg_src_len, &vg_copts, 0, &vgc1_len, err, sizeof(err));
                char* vgc2 = yscript_transpile_source(vg_src, vg_src_len, &vg_copts, 0, &vgc2_len, err, sizeof(err));
                char* vgz1 = yscript_transpile_source(vg_src, vg_src_len, &vg_zopts, 0, &vgz1_len, err, sizeof(err));
                char* vgz2 = yscript_transpile_source(vg_src, vg_src_len, &vg_zopts, 0, &vgz2_len, err, sizeof(err));
                expect_to_be_true(vgc1 && vgc2 && vgc1_len == vgc2_len && memcmp(vgc1, vgc2, (size_t)vgc1_len) == 0);
                expect_to_be_true(vgz1 && vgz2 && vgz1_len == vgz2_len && memcmp(vgz1, vgz2, (size_t)vgz1_len) == 0);
                if (vgc1) yfree(vgc1);
                if (vgc2) yfree(vgc2);
                if (vgz1) yfree(vgz1);
                if (vgz2) yfree(vgz2);
                yfree(vg_src);
                yscript_graph_destroy(vg);
            }
#endif

            (void)yscript_module_unload(rt, vm_k);
            (void)yscript_module_unload(rt, vm_g);
            yfree(ksrc);
            yfree(gsrc);
        }
    }
#else
    expect_to_be_false(yscript_transpiler_is_available());
#endif

    // Registry lookup test (used by script_host when .yscript source is stripped).
    yscript_aot_registry_clear();
    expect_to_be_true(yscript_aot_registry_add(text_kitchen_c99_aot_module()));
    expect_to_be_true(yscript_aot_registry_find_by_id(text_kitchen_c99_aot_module()->asset_id) == text_kitchen_c99_aot_module());
    expect_should_be(1U, yscript_aot_registry_count());
    yscript_aot_registry_remove(text_kitchen_c99_aot_module());
    expect_should_be(0U, yscript_aot_registry_count());

    (void)yscript_module_unload(rt, c99_k);
    (void)yscript_module_unload(rt, zig_k);
    (void)yscript_module_unload(rt, c99_g);
    (void)yscript_module_unload(rt, zig_g);
    yscript_runtime_destroy(rt);

    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_aot_c99_zig_parity_and_snapshots"));
    return true;
}

#endif  // YSCRIPT_AOT_TEST_FIXTURES

void aot_register_tests(void) {
#if defined(YSCRIPT_AOT_TEST_FIXTURES) && YSCRIPT_AOT_TEST_FIXTURES
    test_manager_register_test(test_aot_c99_zig_parity_and_snapshots, "scripting: AOT C99 & Zig parity, snapshots, determinism, and zero-VM execution");
#endif
}
