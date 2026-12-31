#include "yscript_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <input/input_action.h>
#include <math/ymath.h>
#include <scene/scene_tree.h>
#include <scene/yworld.h>
#include <scripting/script_components.h>
#include <scripting/script_yscript.h>
#include <scripting/yhost_api.h>
#include <scripting/yscript_analysis.h>
#include <scripting/yscript_backend.h>

#include <string.h>

#if defined(YSCRIPT_YSCRIPT_ENABLED) && YSCRIPT_YSCRIPT_ENABLED

#include <scripting/yscript_ir.h>
#include <yscript_ast.h>

// ---- Injectable physics/audio ops for standalone verification ----

typedef struct YS_TEST_SERVICES {
    u32 impulse_calls;
    u32 audio_play_calls;
    u32 audio_stop_calls;
    b8 audio_playing;
    Vector3 last_impulse;
} YS_TEST_SERVICES;

static b8 ys_svc_impulse(void* ctx, ENTITY_HANDLE e, Vector3 im) {
    (void)e;
    YS_TEST_SERVICES* s = ctx;
    ++s->impulse_calls;
    s->last_impulse = im;
    return true;
}

static b8 ys_svc_play(void* ctx, ENTITY_HANDLE e) {
    (void)e;
    YS_TEST_SERVICES* s = ctx;
    ++s->audio_play_calls;
    s->audio_playing = true;
    return true;
}

static b8 ys_svc_stop(void* ctx, ENTITY_HANDLE e) {
    (void)e;
    YS_TEST_SERVICES* s = ctx;
    ++s->audio_stop_calls;
    s->audio_playing = false;
    return true;
}

static b8 ys_svc_is_playing(void* ctx, ENTITY_HANDLE e) {
    (void)e;
    return ((YS_TEST_SERVICES*)ctx)->audio_playing;
}

static const YHOST_PHYSICS_OPS g_ys_phys_ops = {.impulse_add = ys_svc_impulse};
static const YHOST_AUDIO_OPS g_ys_audio_ops = {.play = ys_svc_play, .stop = ys_svc_stop, .is_playing = ys_svc_is_playing};

// ---- Test 1: Lossless parse & canonical formatter idempotent round-trip ----

static u8 test_yscript_parse_format_idempotent(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    const char* src =
        "# @layout node=0 x=10 y=20\n"
        "@range(0.0, 100.0, 0.5)\n"
        "@tooltip(\"Movement speed\")\n"
        "var speed : float = 12.5;  # inline note\n"
        "var   count:int=3\n"
        "const PI : float = 3.14159;\n"
        "var v3 : Vector3 = Vector3(1,2,3);\n"
        "var arr : Array = [50, [v3, PI], \"hello\"];\n"
        "\n\n\n"
        "# This function does addition\n"
        "func add(a:int,b:int)->int{\n"
        "return a+b;\n"
        "}\n"
        "\n"
        "func on_update(dt: float) {\n"
        "    if (count > 0 && true) {\n"
        "        # inner comment\n"
        "        translate(speed * dt, 0.0, 0.0);\n"
        "    } else {\n"
        "        count += 1;\n"
        "    }\n"
        "    for (var i: int = 0; i < 4; i += 1) {\n"
        "        if (i == 2) { continue; }\n"
        "        count += add(i, 1);\n"
        "    }\n"
        "}\n"
        "# eof comment\n";

    YSCRIPT_AST* ast1 = yscript_parse(src, strlen(src), 0);
    expect_to_be_true(ast1 != 0);
    expect_should_be(0LL, (long long)ast1->diagnostic_count);

    u64 len1 = 0;
    char* fmt1 = yscript_ast_format(ast1, 0, &len1);
    expect_to_be_true(fmt1 != 0 && len1 > 0);
    // Comments, layout metadata, attributes, and exact literal spellings must survive.
    expect_to_be_true(strstr(fmt1, "# @layout node=0 x=10 y=20") != 0);
    expect_to_be_true(strstr(fmt1, "# inline note") != 0);
    expect_to_be_true(strstr(fmt1, "# This function does addition") != 0);
    expect_to_be_true(strstr(fmt1, "# inner comment") != 0);
    expect_to_be_true(strstr(fmt1, "# eof comment") != 0);
    expect_to_be_true(strstr(fmt1, "@range(0.0, 100.0, 0.5)") != 0);
    expect_to_be_true(strstr(fmt1, "@tooltip(\"Movement speed\")") != 0);
    expect_to_be_true(strstr(fmt1, "3.14159") != 0);

    // Second format pass must be byte-for-byte identical.
    YSCRIPT_AST* ast2 = yscript_parse(fmt1, len1, 0);
    expect_to_be_true(ast2 != 0);
    expect_should_be(0LL, (long long)ast2->diagnostic_count);

    u64 len2 = 0;
    char* fmt2 = yscript_ast_format(ast2, 0, &len2);
    expect_to_be_true(fmt2 != 0);
    expect_should_be((long long)len1, (long long)len2);
    expect_to_be_true(memcmp(fmt1, fmt2, (size_t)len1) == 0);

    u64 len3 = 0;
    char* fmt3 = script_yscript_format_source(fmt1, len1, 0, &len3);
    expect_to_be_true(fmt3 != 0);
    expect_should_be((long long)len1, (long long)len3);
    expect_to_be_true(memcmp(fmt1, fmt3, (size_t)len1) == 0);

    yfree(fmt3);
    yfree(fmt2);
    yfree(fmt1);
    yscript_ast_destroy(ast2);
    yscript_ast_destroy(ast1);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_yscript_parse_format_idempotent"));
    return true;
}

// ---- Test 2: Forgiving error recovery preserves surrounding code ----

static u8 test_yscript_error_recovery(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    const char* broken =
        "var ok_before: int = 10;\n"
        "var = 123;  # broken decl\n"
        "??? garbage tokens\n"
        "# valid function must still parse\n"
        "func keep_me(a: int) -> int {\n"
        "    return a + 1;\n"
        "}\n";

    YSCRIPT_AST* ast = yscript_parse(broken, strlen(broken), 0);
    expect_to_be_true(ast != 0);
    expect_to_be_true(ast->diagnostic_count >= 2U);

    u64 len1 = 0;
    char* fmt1 = yscript_ast_format(ast, 0, &len1);
    expect_to_be_true(fmt1 != 0);
    expect_to_be_true(strstr(fmt1, "var ok_before: int = 10;") != 0);
    expect_to_be_true(strstr(fmt1, "# broken decl") != 0);
    expect_to_be_true(strstr(fmt1, "??? garbage tokens") != 0);
    expect_to_be_true(strstr(fmt1, "func keep_me(a: int) -> int") != 0);

    // Format of recovered AST must also be idempotent.
    YSCRIPT_AST* ast2 = yscript_parse(fmt1, len1, 0);
    expect_to_be_true(ast2 != 0);
    u64 len2 = 0;
    char* fmt2 = yscript_ast_format(ast2, 0, &len2);
    expect_should_be((long long)len1, (long long)len2);
    expect_to_be_true(memcmp(fmt1, fmt2, (size_t)len1) == 0);

    // Lowering must cleanly refuse ASTs with syntax errors.
    YSCRIPT_IR* ir = 0;
    char err[160] = {0};
    expect_to_be_false(yscript_ir_lower_ast(ast, 0, &ir, err, sizeof(err)));
    expect_to_be_true(ir == 0);
    expect_to_be_true(err[0] != '\0');

    yfree(fmt2);
    yfree(fmt1);
    yscript_ast_destroy(ast2);
    yscript_ast_destroy(ast);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_yscript_error_recovery"));
    return true;
}

// ---- Test 3: YSCRIPT_IR lowering, constant folding, DCE, and deterministic dump ----

static u8 test_yscript_ir_lower_fold_dce_dump(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    const char* src =
        "var speed: float = 5.0;\n"
        "func compute(x: int) -> int {\n"
        "    var folded: int = (2 + 3) * 4;\n"
        "    var unused: int = 999;\n"
        "    return x + folded;\n"
        "    var dead: int = 123;\n"
        "}\n";

    YSCRIPT_AST* ast = yscript_parse(src, strlen(src), 0);
    expect_to_be_true(ast != 0 && ast->diagnostic_count == 0);

    YSCRIPT_IR* ir = 0;
    char err[160] = {0};
    expect_to_be_true(yscript_ir_lower_ast(ast, 0, &ir, err, sizeof(err)));
    expect_to_be_true(ir != 0);
    expect_to_be_true(yscript_ir_validate(ir, err, sizeof(err)));

    u64 dump_len1 = 0, dump_len2 = 0;
    char* dump1 = yscript_ir_dump(ir, 0, &dump_len1);
    char* dump2 = yscript_ir_dump(ir, 0, &dump_len2);
    expect_to_be_true(dump1 != 0 && dump2 != 0);
    expect_should_be((long long)dump_len1, (long long)dump_len2);
    expect_to_be_true(memcmp(dump1, dump2, (size_t)dump_len1) == 0);
    // Constant folding should have folded (2 + 3) * 4 -> 20.
    expect_to_be_true(strstr(dump1, "const_i32 20") != 0);
    // DCE should have eliminated unused 999 and dead 123.
    expect_to_be_true(strstr(dump1, "const_i32 999") == 0);
    expect_to_be_true(strstr(dump1, "const_i32 123") == 0);

    yfree(dump2);
    yfree(dump1);
    yscript_ir_destroy(ir);
    yscript_ast_destroy(ast);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_yscript_ir_lower_fold_dce_dump"));
    return true;
}

// ---- Test 4: VM execution, GDScript-style API, auto-dirty, events, capabilities, and top-level script ----

static u8 test_yscript_vm_execution_and_yhost(void) {
    expect_to_be_true(yname_system_init());
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    SCENE_TREE* tree = scene_tree_create(0);
    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    COMPONENT_ID script_id = tree->script;

    YSCRIPT_BACKEND_ID bid = YSCRIPT_BACKEND_ID_INVALID;
    expect_to_be_true(script_yscript_is_available());
    expect_should_be((long long)YSCRIPT_OK, (long long)script_yscript_backend_register(rt, 0, &bid));

    INPUT_ACTION_MAP map;
    input_action_map_init(&map);
    INPUT_ACTION jump_act = input_action_add(&map, "jump", INPUT_ACTION_BUTTON, 0);
    INPUT_ACTION_SNAPSHOT snap = {0};
    input_action_snapshot_begin(&snap, 1);
    input_action_set(&snap, jump_act, true, (Vector2){{{1.0f, 0.0f}}});

    YS_TEST_SERVICES svcs = {0};
    YSCRIPT_WORLD_HANDLE host = yhost_world_register(rt, &(YHOST_WORLD_BINDING){
        .tree = tree,
        .input_map = &map,
        .input_snapshot = &snap,
        .physics_ops = &g_ys_phys_ops,
        .physics_ops_ctx = &svcs,
        .audio_ops = &g_ys_audio_ops,
        .audio_ops_ctx = &svcs,
    });

    const char* mover_src =
        "var speed: float = 10.0;\n"
        "var ticks: int = 0;\n"
        "var boosted: bool = false;\n"
        "var spawned_alive: bool = false;\n"
        "var found_self: bool = false;\n"
        "var despawn_ok: bool = false;\n"
        "func on_create() {\n"
        "    Audio.play();\n"
        "    var tmp: Entity = Entity.spawn(\"Temp\");\n"
        "    spawned_alive = Entity.is_alive(tmp);\n"
        "    var found: Entity = Entity.find(\"Temp\");\n"
        "    found_self = Entity.is_alive(found);\n"
        "    despawn_ok = Entity.despawn(tmp) && !Entity.is_alive(tmp);\n"
        "}\n"
        "func on_update(dt: float) {\n"
        "    ticks += 1;\n"
        "    var delta: Vector3 = Vector3(speed * dt, 0.0, 0.0);\n"
        "    translate(delta);\n"
        "    rotate_axis_angle(0.0, 1.0, 0.0, deg_to_rad(90.0 * dt));\n"
        "    if (ticks == 1 && Input.action_down(\"jump\")) {\n"
        "        Physics.add_impulse(Vector3(0.0, 5.0, 0.0));\n"
        "        Events.emit(\"boost\", 5);\n"
        "    }\n"
        "}\n"
        "func on_event(name: Name, sender: Entity, payload: int64) {\n"
        "    if (name == Name(\"boost\")) {\n"
        "        speed += payload;\n"
        "        boosted = true;\n"
        "    }\n"
        "}\n";

    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "mover.yscript",
        .bytes = (const u8*)mover_src,
        .byte_size = strlen(mover_src),
        .capabilities = YSCRIPT_CAP_SAFE_DEFAULT,
    }, &mod));

    // Verify IR accessor works.
    expect_to_be_true(script_yscript_module_ir(rt, mod) != 0);

    ENTITY_HANDLE ent = yhost_entity_spawn(host, yname_create("Runner"));
    SCRIPT_COMP sc = SCRIPT_COMP_DEFAULT;
    sc.module_handle = mod;
    expect_to_be_true(yworld_add(tree->world, ent, script_id, &sc));

    SCRIPT_WORLD_RUNNER* runner = script_world_runner_create(rt, host, tree->world, script_id);
    script_world_runner_update(runner, 0.5f, 0.5, 1);

    // Entity must have moved +5.0 along X and marked tree->dirty.
    Vector3 pos = {0};
    expect_to_be_true(yhost_position_get(host, ent, &pos));
    expect_float_to_be(5.0f, pos.x);
    expect_to_be_true(yworld_has(tree->world, ent, tree->dirty));
    scene_tree_update(tree);
    WORLD_TRANSFORM_COMP* wt = yworld_get(tree->world, ent, tree->world_transform);
    expect_to_be_true(wt != 0);
    expect_float_to_be(5.0f, wt->matrix.data[12]);

    // Input, physics, audio, and event dispatch all ran cleanly.
    expect_should_be(1LL, (long long)svcs.impulse_calls);
    expect_float_to_be(5.0f, svcs.last_impulse.y);
    expect_should_be(1LL, (long long)svcs.audio_play_calls);
    expect_to_be_true(svcs.audio_playing);

    SCRIPT_COMP* live = yworld_get(tree->world, ent, script_id);
    f32 got_speed = 0.0f;
    b8 got_boosted = false;
    b8 got_spawned_alive = false;
    b8 got_found_self = false;
    b8 got_despawn_ok = false;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live->instance_handle, yname_hash("speed"), &got_speed, sizeof(got_speed)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live->instance_handle, yname_hash("boosted"), &got_boosted, sizeof(got_boosted)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live->instance_handle, yname_hash("spawned_alive"), &got_spawned_alive, sizeof(got_spawned_alive)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live->instance_handle, yname_hash("found_self"), &got_found_self, sizeof(got_found_self)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live->instance_handle, yname_hash("despawn_ok"), &got_despawn_ok, sizeof(got_despawn_ok)));
    expect_float_to_be(15.0f, got_speed);
    expect_to_be_true(got_boosted);
    expect_to_be_true(got_spawned_alive);
    expect_to_be_true(got_found_self);
    expect_to_be_true(got_despawn_ok);
    expect_to_be_true(script_yscript_instance_last_fuel_used(rt, live->instance_handle) > 0);

    // Second tick uses boosted speed (15.0 * 0.5 = +7.5 -> 12.5).
    script_world_runner_update(runner, 0.5f, 1.0, 2);
    expect_to_be_true(yhost_position_get(host, ent, &pos));
    expect_float_to_be(12.5f, pos.x);

    // Capability enforcement: read-only script cannot write position.
    const char* ro_src =
        "var write_ok: bool = true;\n"
        "var err_code: int = 0;\n"
        "func on_update(dt: float) {\n"
        "    write_ok = set_position(Vector3(99.0, 0.0, 0.0));\n"
        "    err_code = last_error();\n"
        "}\n";
    YSCRIPT_MODULE_HANDLE ro_mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "ro.yscript",
        .bytes = (const u8*)ro_src,
        .byte_size = strlen(ro_src),
        .capabilities = YSCRIPT_CAP_WORLD_READ,
    }, &ro_mod));
    YSCRIPT_INSTANCE_HANDLE ro_inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_create(rt, ro_mod, ent, &ro_inst));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_call(rt, ro_inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &(YSCRIPT_CALL_ARGS){.world = host, .entity = ent, .delta_time = 0.016f}));
    b8 write_ok = true;
    i32 err_code = 0;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, ro_inst, yname_hash("write_ok"), &write_ok, sizeof(write_ok)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, ro_inst, yname_hash("err_code"), &err_code, sizeof(err_code)));
    expect_to_be_false(write_ok);
    expect_should_be((long long)YSCRIPT_ERR_CAPABILITY_DENIED, (long long)err_code);

    // fc8b047-style top-level script with Vector/Array/func/return.
    const char* legacy_src =
        "var x: int = 2;\n"
        "var y: int = 4;\n"
        "var g: int = 15;\n"
        "const PI: float = 3.14;\n"
        "var v1: Vector3 = Vector3(1, 2, 3);\n"
        "var v2: Vector3 = Vector3(4, 5, 6);\n"
        "var sum_v: Vector3 = Vector3(0, 0, 0);\n"
        "var result: int = 0;\n"
        "var test_array: Array = [50, 20, PI];\n"
        "func add(a: int, b: int) -> int { return a + b; }\n"
        "sum_v = v1 + v2;\n"
        "result = add(test_array[0], test_array[0]) * add(g, y);\n"
        "return 0;\n";
    YSCRIPT_MODULE_HANDLE leg_mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "legacy.yscript",
        .bytes = (const u8*)legacy_src,
        .byte_size = strlen(legacy_src),
        .capabilities = YSCRIPT_CAP_SAFE_DEFAULT,
    }, &leg_mod));
    YSCRIPT_INSTANCE_HANDLE leg_inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_create(rt, leg_mod, ent, &leg_inst));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_call(rt, leg_inst, YSCRIPT_LIFECYCLE_ON_CREATE, &(YSCRIPT_CALL_ARGS){.world = host, .entity = ent}));
    i32 got_res = 0;
    Vector3 got_sum = {0};
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, leg_inst, yname_hash("result"), &got_res, sizeof(got_res)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, leg_inst, yname_hash("sum_v"), &got_sum, sizeof(got_sum)));
    expect_should_be(1900LL, (long long)got_res);  // (50 + 50) * (15 + 4) = 1900
    expect_float_to_be(5.0f, got_sum.x);
    expect_float_to_be(7.0f, got_sum.y);
    expect_float_to_be(9.0f, got_sum.z);

    // Legacy internal yhost_* prefix is cleanly rejected in YScript (no aliases).
    const char* old_prefix_src =
        "func on_update(dt: float) {\n"
        "    yhost_translate(self, Vector3(1.0, 0.0, 0.0));\n"
        "}\n";
    YSCRIPT_MODULE_HANDLE old_mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_ERR_LOAD_FAILED, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "old_prefix.yscript",
        .bytes = (const u8*)old_prefix_src,
        .byte_size = strlen(old_prefix_src),
        .capabilities = YSCRIPT_CAP_SAFE_DEFAULT,
    }, &old_mod));

    script_world_runner_destroy(runner);
    yhost_world_unregister(host);
    yscript_runtime_destroy(rt);
    scene_tree_destroy(tree);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_yscript_vm_execution_and_yhost"));
    return true;
}

// ---- Test 5: Reflected var properties, overrides, reset, and snapshots ----

static u8 test_yscript_properties_overrides_snapshots(void) {
    expect_to_be_true(yname_system_init());
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_BACKEND_ID bid = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)script_yscript_backend_register(rt, 0, &bid));

    const char* src =
        "@range(0.0, 50.0, 0.5)\n"
        "@label(\"Move Speed\")\n"
        "var speed: float = 10.0;\n"
        "var count: int = 3;\n"
        "var active: bool = true;\n"
        "var offset: Vector3 = Vector3(1.0, 2.0, 3.0);\n"
        "var title: string = \"default\";\n"
        "const SECRET: int = 7;\n"
        "@hidden\n"
        "var internal_flag: bool = false;\n";

    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "props.yscript",
        .bytes = (const u8*)src,
        .byte_size = strlen(src),
        .capabilities = YSCRIPT_CAP_SAFE_DEFAULT,
    }, &mod));

    const YSTRUCT_DESC* schema = yscript_module_reflect(rt, mod);
    expect_to_be_true(schema != 0);
    expect_should_be(5LL, (long long)schema->property_count);  // const & @hidden excluded
    expect_to_be_true(ystruct_property_find(schema, yname_hash("SECRET")) == 0);
    expect_to_be_true(ystruct_property_find(schema, yname_hash("internal_flag")) == 0);
    const YPROPERTY_DESC* spd_prop = ystruct_property_find(schema, yname_hash("speed"));
    expect_to_be_true(spd_prop != 0);
    expect_float_to_be(50.0f, (f32)spd_prop->max);
    expect_to_be_true(spd_prop->label && strcmp(spd_prop->label, "Move Speed") == 0);

    YWORLD* world = yworld_create(0);
    COMPONENT_ID script_id = script_components_register(world);
    SCRIPT_COMP sc = SCRIPT_COMP_DEFAULT;
    sc.module_handle = mod;
    f32 ov_speed = 33.5f;
    char ov_title[32] = "override";
    expect_to_be_true(script_override_set(&sc, yname_hash("speed"), YPROPERTY_TYPE_F32, &ov_speed, sizeof(ov_speed)));
    expect_to_be_true(script_override_set(&sc, yname_hash("title"), YPROPERTY_TYPE_STRING, ov_title, (u32)strlen(ov_title)));
    ENTITY_HANDLE ent = yworld_spawn(world, (COMPONENT_VALUE[]){{script_id, &sc}}, 1);

    SCRIPT_WORLD_RUNNER* runner = script_world_runner_create(rt, YSCRIPT_WORLD_HANDLE_INVALID, world, script_id);
    script_world_runner_sync(runner);

    SCRIPT_COMP* live = yworld_get(world, ent, script_id);
    f32 got_spd = 0.0f;
    char got_title[64] = {0};
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live->instance_handle, yname_hash("speed"), &got_spd, sizeof(got_spd)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live->instance_handle, yname_hash("title"), got_title, sizeof(got_title)));
    expect_float_to_be(33.5f, got_spd);
    expect_to_be_true(strcmp(got_title, "override") == 0);

    // Snapshot save & restore.
    u8 snap_buf[2048];
    u64 snap_sz = 0;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_snapshot_save(rt, live->instance_handle, snap_buf, sizeof(snap_buf), &snap_sz));
    expect_to_be_true(snap_sz > 0);

    // Reset restores default 10.0f.
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_reset(rt, live->instance_handle, yname_hash("speed")));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live->instance_handle, yname_hash("speed"), &got_spd, sizeof(got_spd)));
    expect_float_to_be(10.0f, got_spd);

    // Restore brings back 33.5f.
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_snapshot_restore(rt, live->instance_handle, snap_buf, snap_sz));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, live->instance_handle, yname_hash("speed"), &got_spd, sizeof(got_spd)));
    expect_float_to_be(33.5f, got_spd);

    // Capture back into SCRIPT_COMP overrides.
    expect_should_be((long long)YSCRIPT_OK, (long long)script_override_capture_all(rt, live));
    const SCRIPT_PROPERTY_OVERRIDE* cap = script_override_find(live, yname_hash("speed"));
    expect_to_be_true(cap != 0);
    expect_float_to_be(33.5f, (f32)cap->f64_val);

    script_world_runner_destroy(runner);
    yworld_destroy(world);
    yscript_runtime_destroy(rt);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_yscript_properties_overrides_snapshots"));
    return true;
}

// ---- Test 6: Hot-reload migration (v1 -> v2) and failure rollback ----

static u8 test_yscript_hot_reload_migration_and_rollback(void) {
    expect_to_be_true(yname_system_init());
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_BACKEND_ID bid = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)script_yscript_backend_register(rt, 0, &bid));

    const char* v1 =
        "var speed: float = 10.0;\n"
        "var count: int = 3;\n"
        "var active: bool = true;\n"
        "var label: string = \"v1\";\n"
        "var dropped: float = 9.0;\n";

    const char* broken =
        "var speed = ;\n";

    const char* v2 =
        "@old_name(\"speed\")\n"
        "var velocity: float = 1.0;\n"
        "var count: float = 0.0;\n"
        "var active: bool = false;\n"
        "var bonus: float = 42.5;\n"
        "var label: string = \"v2\";\n";

    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "hot.yscript", .bytes = (const u8*)v1, .byte_size = strlen(v1), .capabilities = YSCRIPT_CAP_SAFE_DEFAULT}, &mod));

    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_create(rt, mod, (ENTITY_HANDLE){1, 1}, &inst));

    f32 speed = 88.25f;
    i32 count = 17;
    b8 active = false;
    char label[64] = "kept";
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("speed"), &speed, sizeof(speed)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("count"), &count, sizeof(count)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("active"), &active, sizeof(active)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_set(rt, inst, yname_hash("label"), label, sizeof(label)));

    // 1. Broken reload rolls back cleanly without losing live state.
    expect_should_be((long long)YSCRIPT_ERR_LOAD_FAILED, (long long)yscript_module_reload(rt, mod, &(YSCRIPT_MODULE_DESC){
        .name = "hot.yscript", .bytes = (const u8*)broken, .byte_size = strlen(broken), .capabilities = YSCRIPT_CAP_SAFE_DEFAULT}));
    expect_to_be_true(yscript_instance_is_valid(rt, inst));
    f32 got_spd = 0.0f;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("speed"), &got_spd, sizeof(got_spd)));
    expect_float_to_be(88.25f, got_spd);

    // 2. Migrating reload v1 -> v2 preserves renamed, widened, and unchanged fields, defaults new fields.
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_reload(rt, mod, &(YSCRIPT_MODULE_DESC){
        .name = "hot.yscript", .bytes = (const u8*)v2, .byte_size = strlen(v2), .capabilities = YSCRIPT_CAP_SAFE_DEFAULT}));
    expect_to_be_true(yscript_instance_is_valid(rt, inst));

    f32 got_vel = 0.0f, got_cnt = 0.0f, got_bonus = 0.0f;
    b8 got_act = true;
    char got_lbl[64] = {0};
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("velocity"), &got_vel, sizeof(got_vel)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("count"), &got_cnt, sizeof(got_cnt)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("bonus"), &got_bonus, sizeof(got_bonus)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("active"), &got_act, sizeof(got_act)));
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_property_get(rt, inst, yname_hash("label"), got_lbl, sizeof(got_lbl)));

    expect_float_to_be(88.25f, got_vel);
    expect_float_to_be(17.0f, got_cnt);
    expect_float_to_be(42.5f, got_bonus);
    expect_to_be_false(got_act);
    expect_to_be_true(strcmp(got_lbl, "kept") == 0);

    yscript_runtime_destroy(rt);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_yscript_hot_reload_migration_and_rollback"));
    return true;
}

// ---- Test 7: Fuel/loop guards and runtime safety traps ----

static u8 test_yscript_fuel_and_traps(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_BACKEND_ID bid = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)script_yscript_backend_register(rt, &(SCRIPT_YSCRIPT_CONFIG){.max_call_depth = 16U}, &bid));

    const char* loop_src =
        "func on_update(dt: float) {\n"
        "    while (true) { }\n"
        "}\n";
    YSCRIPT_MODULE_HANDLE loop_mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "loop.yscript", .bytes = (const u8*)loop_src, .byte_size = strlen(loop_src), .tick_fuel_budget = 250U}, &loop_mod));
    YSCRIPT_INSTANCE_HANDLE loop_inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_create(rt, loop_mod, (ENTITY_HANDLE){1, 1}, &loop_inst));
    expect_should_be((long long)YSCRIPT_ERR_FUEL_EXHAUSTED, (long long)yscript_instance_call(rt, loop_inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &(YSCRIPT_CALL_ARGS){.delta_time = 0.016f}));
    expect_should_be(250LL, (long long)script_yscript_instance_last_fuel_used(rt, loop_inst));

    const char* rec_src =
        "func dive(n: int) -> int { return dive(n + 1); }\n"
        "func on_update(dt: float) { dive(0); }\n";
    YSCRIPT_MODULE_HANDLE rec_mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "rec.yscript", .bytes = (const u8*)rec_src, .byte_size = strlen(rec_src)}, &rec_mod));
    YSCRIPT_INSTANCE_HANDLE rec_inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_create(rt, rec_mod, (ENTITY_HANDLE){1, 1}, &rec_inst));
    expect_should_be((long long)YSCRIPT_ERR_RUNTIME_TRAP, (long long)yscript_instance_call(rt, rec_inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &(YSCRIPT_CALL_ARGS){.delta_time = 0.016f}));

    const char* div_src =
        "var zero: int = 0;\n"
        "func on_update(dt: float) { var x: int = 10 / zero; }\n";
    YSCRIPT_MODULE_HANDLE div_mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "div.yscript", .bytes = (const u8*)div_src, .byte_size = strlen(div_src)}, &div_mod));
    YSCRIPT_INSTANCE_HANDLE div_inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_create(rt, div_mod, (ENTITY_HANDLE){1, 1}, &div_inst));
    expect_should_be((long long)YSCRIPT_ERR_RUNTIME_TRAP, (long long)yscript_instance_call(rt, div_inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &(YSCRIPT_CALL_ARGS){.delta_time = 0.016f}));

    const char* oob_src =
        "var a: Array = [1, 2];\n"
        "func on_update(dt: float) { var x: int = a[5]; }\n";
    YSCRIPT_MODULE_HANDLE oob_mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "oob.yscript", .bytes = (const u8*)oob_src, .byte_size = strlen(oob_src)}, &oob_mod));
    YSCRIPT_INSTANCE_HANDLE oob_inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_create(rt, oob_mod, (ENTITY_HANDLE){1, 1}, &oob_inst));
    expect_should_be((long long)YSCRIPT_ERR_RUNTIME_TRAP, (long long)yscript_instance_call(rt, oob_inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &(YSCRIPT_CALL_ARGS){.delta_time = 0.016f}));

    yscript_runtime_destroy(rt);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_yscript_fuel_and_traps"));
    return true;
}

static u8 test_yscript_live_typing_no_hang(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    static const char* const inputs[] = {
        "var x =\nfunc on_update(dt: float) {\n    log(\"hi\");\n}\n",
        "var x: float =\nfunc on_update(dt: float) {\n}\n",
        "@\nfunc on_update(dt: float) {\n}\n",
        "var func on_update(dt: float) {\n}\n",
        "}\n",
        "func a() {}\n}\n",
        "var\n",
        "var x:\nfunc on_update(dt: float) {}\n",
        "const x =\nfunc on_update(dt: float) {}\n",
        "var speed: float = 1.0;\nfunc on_update(dt: float) {\n    speed =\n}\n",
        "@export\n",
        "func on_update(dt: float) {\n    @\n}\n",
        "var broken = ;\nfunc keep_me() {\n    log(\"ok\");\n}\n",
    };

    const u32 count = (u32)(sizeof(inputs) / sizeof(inputs[0]));
    for (u32 i = 0; i < count; ++i) {
        YSCRIPT_AST* ast = yscript_parse(inputs[i], strlen(inputs[i]), 0);
        expect_to_be_true(ast != 0);
        expect_to_be_true(ast->diagnostic_count >= 1U);
        if (strstr(inputs[i], "func on_update") != 0 || strstr(inputs[i], "func keep_me") != 0) {
            u64 flen = 0;
            char* fmt = yscript_ast_format(ast, 0, &flen);
            expect_to_be_true(fmt != 0);
            expect_to_be_true(strstr(fmt, "func ") != 0);
            yfree(fmt);
        }
        yscript_ast_destroy(ast);
    }

    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_yscript_live_typing_no_hang"));
    return true;
}

// ---- Test 9: Syntax highlighting, forgiving AST/IR code intel, and API catalog ----

typedef struct YS_TEST_HEALTH {
    f32 hp;
    i32 max_hp;
} YS_TEST_HEALTH;

static const YPROPERTY_DESC ys_test_health_props[] = {
    {.name = "hp", .type = YPROPERTY_TYPE_F32, .offset = offsetof(YS_TEST_HEALTH, hp), .size = sizeof(f32), .tooltip = "Current health points"},
    {.name = "max_hp", .type = YPROPERTY_TYPE_I32, .offset = offsetof(YS_TEST_HEALTH, max_hp), .size = sizeof(i32), .tooltip = "Maximum health points"},
};
static const YS_TEST_HEALTH ys_test_health_default = {.hp = 100.0f, .max_hp = 100};
static const YSTRUCT_DESC ys_test_health_struct = {
    .name = "Health",
    .size = sizeof(YS_TEST_HEALTH),
    .alignment = _Alignof(YS_TEST_HEALTH),
    .property_count = 2U,
    .properties = ys_test_health_props,
    .default_value = &ys_test_health_default,
};

static u8 test_yscript_analysis_highlight_intel_and_api_catalog(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    const char* src =
        "# Header comment\n"
        "@range(0.0, 10.0, 0.5)\n"
        "var speed: float = 2.0;\n"
        "func move_me(dt: float) -> float {\n"
        "    var dir: Vector3 = Vector3(1.0, 0.0, 0.0);\n"
        "    translate(dir);\n"
        "    return clamp(speed * dt, 0.0, 1.0);\n"
        "}\n";
    const u64 len = strlen(src);

    // Lexer highlighting tokens cover comment, attribute, keyword, type, builtin, number.
    YSCRIPT_HIGHLIGHT_SPAN spans[128];
    const u32 sc = yscript_analysis_tokenize(src, len, spans, 128U);
    expect_to_be_true(sc > 10U);
    b8 saw_comment = false, saw_attr = false, saw_kw = false, saw_type = false, saw_builtin = false, saw_num = false;
    for (u32 i = 0; i < sc; ++i) {
        if (spans[i].kind == YSCRIPT_HL_COMMENT) saw_comment = true;
        if (spans[i].kind == YSCRIPT_HL_ATTRIBUTE) saw_attr = true;
        if (spans[i].kind == YSCRIPT_HL_KEYWORD) saw_kw = true;
        if (spans[i].kind == YSCRIPT_HL_TYPE) saw_type = true;
        if (spans[i].kind == YSCRIPT_HL_BUILTIN) saw_builtin = true;
        if (spans[i].kind == YSCRIPT_HL_NUMBER) saw_num = true;
    }
    expect_to_be_true(saw_comment && saw_attr && saw_kw && saw_type && saw_builtin && saw_num);

    // API catalog populated from both YWORLD YPROPERTY_DESC and JSON.
    YWORLD* world = yworld_create(0);
    expect_to_be_true(world != 0);
    COMPONENT_DESC hdesc = {.name = "Health", .size = sizeof(YS_TEST_HEALTH), .alignment = _Alignof(YS_TEST_HEALTH), .properties = &ys_test_health_struct};
    expect_to_be_true(yworld_component_register(world, &hdesc) != COMPONENT_ID_INVALID);

    YSCRIPT_API_CATALOG api;
    yscript_api_catalog_init(&api, 0);
    expect_to_be_true(yscript_api_catalog_load_world(&api, world) >= 1U);
    const char* api_json =
        "{\"components\":[{\"name\":\"Inventory\",\"doc\":\"Player bag\",\"properties\":[{\"name\":\"slots\",\"type\":\"int\",\"doc\":\"Slot count\"}]}],"
        "\"functions\":[{\"name\":\"spawn_fx\",\"params\":[\"name: string\",\"pos: Vector3\"],\"return_type\":\"bool\",\"doc\":\"Spawns a particle effect.\"}]}";
    expect_to_be_true(yscript_api_catalog_load_json(&api, api_json, strlen(api_json)));

    // Forgiving partial input diagnostics + symbols + autocomplete + hover + signature help.
    YSCRIPT_DOC_ANALYSIS* doc = yscript_analysis_create(src, len, 0);
    expect_to_be_true(doc != 0);
    const YSCRIPT_ANALYSIS_DIAG* diags = 0;
    expect_should_be(0, (long long)yscript_analysis_diagnostics(doc, &diags));

    // Autocomplete local/global inside move_me.
    const char* clamp_pos = strstr(src, "clamp(");
    expect_to_be_true(clamp_pos != 0);
    YSCRIPT_COMPLETION items[16];
    u32 rs = 0, re = 0;
    const u32 c_cnt = yscript_analysis_complete(doc, &api, (u32)(clamp_pos - src) + 2U, items, 16U, &rs, &re);
    b8 found_clamp = false;
    for (u32 i = 0; i < c_cnt; ++i) {
        if (strcmp(items[i].label, "clamp") == 0) found_clamp = true;
    }
    expect_to_be_true(found_clamp);

    // Signature help active parameter tracking inside clamp(speed * dt, 0.0, 1.0).
    YSCRIPT_SIGNATURE_HELP sig = {0};
    const char* arg2 = strstr(clamp_pos, ", 0.0");
    expect_to_be_true(arg2 != 0);
    expect_to_be_true(yscript_analysis_signature_help(doc, &api, (u32)(arg2 - src) + 2U, &sig));
    expect_to_be_true(strcmp(sig.callee, "clamp") == 0);
    expect_should_be(1, (long long)sig.active_param);
    expect_should_be(3, (long long)sig.param_count);

    // Hover docs on built-in `translate`.
    const char* tr_pos = strstr(src, "translate(");
    expect_to_be_true(tr_pos != 0);
    YSCRIPT_HOVER_INFO hov = {0};
    expect_to_be_true(yscript_analysis_hover(doc, &api, (u32)(tr_pos - src) + 2U, &hov));
    expect_to_be_true(strstr(hov.title, "translate") != 0);
    yscript_analysis_destroy(doc);

    // Member completion for namespace `Input.` and vector `dir.`.
    const char* ns_src =
        "func on_update(dt: float) {\n"
        "    var dir: Vector3 = Vector3(1.0, 2.0, 3.0);\n"
        "    dir.\n"
        "    Input.\n"
        "    get_property_float(\"Health\", \"h\");\n"
        "    has_component(\"Inv\");\n"
        "    @\n"
        "}\n";
    YSCRIPT_DOC_ANALYSIS* ns_doc = yscript_analysis_create(ns_src, strlen(ns_src), 0);
    expect_to_be_true(ns_doc != 0);

    const char* vec_dot = strstr(ns_src, "dir.") + 4;
    u32 vc = yscript_analysis_complete(ns_doc, &api, (u32)(vec_dot - ns_src), items, 16U, &rs, &re);
    b8 saw_x = false;
    for (u32 i = 0; i < vc; ++i) if (strcmp(items[i].label, "x") == 0) saw_x = true;
    expect_to_be_true(saw_x);

    const char* inp_dot = strstr(ns_src, "Input.") + 6;
    u32 ic = yscript_analysis_complete(ns_doc, &api, (u32)(inp_dot - ns_src), items, 16U, &rs, &re);
    b8 saw_down = false;
    for (u32 i = 0; i < ic; ++i) if (strcmp(items[i].label, "action_down") == 0) saw_down = true;
    expect_to_be_true(saw_down);

    const char* prop_cur = strstr(ns_src, "\"h\"") + 2;
    u32 pc = yscript_analysis_complete(ns_doc, &api, (u32)(prop_cur - ns_src), items, 16U, &rs, &re);
    b8 saw_hp = false;
    for (u32 i = 0; i < pc; ++i) if (strcmp(items[i].label, "hp") == 0) saw_hp = true;
    expect_to_be_true(saw_hp);

    const char* comp_cur = strstr(ns_src, "\"Inv\"") + 4;
    u32 cc = yscript_analysis_complete(ns_doc, &api, (u32)(comp_cur - ns_src), items, 16U, &rs, &re);
    b8 saw_inv = false;
    for (u32 i = 0; i < cc; ++i) if (strcmp(items[i].label, "Inventory") == 0) saw_inv = true;
    expect_to_be_true(saw_inv);

    const char* attr_cur = strstr(ns_src, "@") + 1;
    u32 ac = yscript_analysis_complete(ns_doc, &api, (u32)(attr_cur - ns_src), items, 16U, &rs, &re);
    b8 saw_range = false;
    for (u32 i = 0; i < ac; ++i) if (strcmp(items[i].label, "range") == 0) saw_range = true;
    expect_to_be_true(saw_range);

    yscript_analysis_destroy(ns_doc);
    yscript_api_catalog_destroy(&api);
    yworld_destroy(world);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_yscript_analysis_highlight_intel_and_api_catalog"));
    return true;
}

// ---- Test 10: Register bytecode VM debugger (breakpoints, step into/over/out, locals, watch) ----

static u8 test_yscript_vm_debugger_breakpoints_step_locals_watch(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();

    const char* src =
        "var speed: float = 4.0;\n"          // line 1
        "func helper(v: float) -> float {\n" // line 2
        "    var doubled: float = v * 2.0;\n"// line 3
        "    return doubled + 1.0;\n"        // line 4
        "}\n"                                // line 5
        "func on_update(dt: float) {\n"      // line 6
        "    var step: float = speed * dt;\n"// line 7
        "    var out: float = helper(step);\n"// line 8
        "    var total: float = out;\n"      // line 9
        "    var i: int = 0;\n"              // line 10
        "    while (i < 2) {\n"              // line 11
        "        total += 1.0;\n"            // line 12
        "        i += 1;\n"                  // line 13
        "    }\n"                            // line 14
        "    speed = total;\n"               // line 15
        "}\n";                               // line 16

    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_BACKEND_ID bid = YSCRIPT_BACKEND_ID_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)script_yscript_backend_register(rt, 0, &bid));

    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = "dbg_test.yscript",
        .bytes = (const u8*)src,
        .byte_size = strlen(src),
        .capabilities = YSCRIPT_CAP_SAFE_DEFAULT,
    }, &mod));

    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    expect_should_be((long long)YSCRIPT_OK, (long long)yscript_instance_create(rt, mod, ENTITY_HANDLE_INVALID, &inst));
    expect_to_be_true(script_yscript_debug_set_enabled(rt, inst, true));
    const u32 bps[] = {8U, 12U};
    expect_to_be_true(script_yscript_debug_set_breakpoints(rt, inst, bps, 2U));

    // Hit breakpoint at line 8.
    expect_should_be((long long)YSCRIPT_STATUS_PAUSED, (long long)yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &(YSCRIPT_CALL_ARGS){.delta_time = 0.5f}));
    YSCRIPT_DEBUG_STATE ds = {0};
    expect_to_be_true(script_yscript_debug_state_get(rt, inst, &ds));
    expect_to_be_true(ds.paused && ds.paused_line == 8U);

    // Watch expression reads live param + local + global without mutating state.
    char wval[128], wtype[32];
    expect_to_be_true(script_yscript_debug_eval_watch(rt, inst, 0, "speed * dt", wval, sizeof(wval), wtype, sizeof(wtype)));
    expect_to_be_true(strcmp(wval, "2") == 0);
    expect_to_be_true(script_yscript_debug_eval_watch(rt, inst, 0, "step", wval, sizeof(wval), wtype, sizeof(wtype)));
    expect_to_be_true(strcmp(wval, "2") == 0);

    // Step Into enters `helper` (stack depth 2).
    expect_should_be((long long)YSCRIPT_STATUS_PAUSED, (long long)script_yscript_debug_resume(rt, inst, YSCRIPT_DEBUG_STEP_INTO));
    YSCRIPT_DEBUG_FRAME frames[8];
    u32 fc = script_yscript_debug_callstack_get(rt, inst, frames, 8U);
    expect_should_be(2, (long long)fc);
    expect_to_be_true(strcmp(frames[0].func_name, "helper") == 0);
    expect_to_be_true(strcmp(frames[1].func_name, "on_update") == 0);

    // Locals on helper frame include param `v = 2`.
    YSCRIPT_DEBUG_VAR vars[16];
    u32 vc = script_yscript_debug_locals_get(rt, inst, 0, vars, 16U);
    b8 saw_v = false;
    for (u32 i = 0; i < vc; ++i) {
        if (strcmp(vars[i].name, "v") == 0 && strcmp(vars[i].value, "2") == 0 && vars[i].is_param) saw_v = true;
    }
    expect_to_be_true(saw_v);

    // Step Out returns to `on_update` (depth 1).
    expect_should_be((long long)YSCRIPT_STATUS_PAUSED, (long long)script_yscript_debug_resume(rt, inst, YSCRIPT_DEBUG_STEP_OUT));
    fc = script_yscript_debug_callstack_get(rt, inst, frames, 8U);
    expect_should_be(1, (long long)fc);
    expect_to_be_true(strcmp(frames[0].func_name, "on_update") == 0);

    // Continue hits loop breakpoint on line 12 twice (i=0, then i=1), then finishes.
    expect_should_be((long long)YSCRIPT_STATUS_PAUSED, (long long)script_yscript_debug_resume(rt, inst, YSCRIPT_DEBUG_CONTINUE));
    expect_to_be_true(script_yscript_debug_state_get(rt, inst, &ds) && ds.paused_line == 12U);
    expect_to_be_true(script_yscript_debug_eval_watch(rt, inst, 0, "i", wval, sizeof(wval), wtype, sizeof(wtype)));
    expect_to_be_true(strcmp(wval, "0") == 0);

    expect_should_be((long long)YSCRIPT_STATUS_PAUSED, (long long)script_yscript_debug_resume(rt, inst, YSCRIPT_DEBUG_CONTINUE));
    expect_to_be_true(script_yscript_debug_state_get(rt, inst, &ds) && ds.paused_line == 12U);
    expect_to_be_true(script_yscript_debug_eval_watch(rt, inst, 0, "i", wval, sizeof(wval), wtype, sizeof(wtype)));
    expect_to_be_true(strcmp(wval, "1") == 0);

    expect_should_be((long long)YSCRIPT_OK, (long long)script_yscript_debug_resume(rt, inst, YSCRIPT_DEBUG_CONTINUE));

    // Globals updated: helper(2.0) = 5.0, + 2 loop iterations = 7.0.
    u32 gc = script_yscript_debug_globals_get(rt, inst, vars, 16U);
    expect_should_be(1, (long long)gc);
    expect_to_be_true(strcmp(vars[0].name, "speed") == 0 && strcmp(vars[0].value, "7") == 0);

    yscript_runtime_destroy(rt);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_yscript_vm_debugger_breakpoints_step_locals_watch"));
    return true;
}

void yscript_register_tests(void) {
    test_manager_register_test(test_yscript_parse_format_idempotent, "yscript: lossless parse and canonical format round-trip");
    test_manager_register_test(test_yscript_error_recovery, "yscript: forgiving error recovery preserves surrounding code");
    test_manager_register_test(test_yscript_live_typing_no_hang, "yscript: partial live-typing inputs never hang and preserve following func");
    test_manager_register_test(test_yscript_ir_lower_fold_dce_dump, "yscript: YSCRIPT_IR lowering, const-fold, DCE, and deterministic dump");
    test_manager_register_test(test_yscript_vm_execution_and_yhost, "yscript: VM execution, direct/namespaced API, auto-dirty, events, capabilities");
    test_manager_register_test(test_yscript_properties_overrides_snapshots, "yscript: reflected var properties, overrides, reset, and snapshots");
    test_manager_register_test(test_yscript_hot_reload_migration_and_rollback, "yscript: hot-reload migration (v1->v2) and failure rollback");
    test_manager_register_test(test_yscript_fuel_and_traps, "yscript: fuel/loop guards, recursion limit, div-by-zero, array OOB");
    test_manager_register_test(test_yscript_analysis_highlight_intel_and_api_catalog, "yscript: lexer highlighting, forgiving intel, YPROPERTY_DESC/JSON API catalog");
    test_manager_register_test(test_yscript_vm_debugger_breakpoints_step_locals_watch, "yscript: VM debugger breakpoints, step into/out, callstack, locals, watch");
}

#else

static u8 test_yscript_disabled_stub(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    expect_to_be_false(script_yscript_is_available());
    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_BACKEND_ID id = 99U;
    expect_should_be((long long)YSCRIPT_ERR_NOT_SUPPORTED, (long long)script_yscript_backend_register(rt, 0, &id));
    expect_should_be((long long)YSCRIPT_BACKEND_ID_INVALID, (long long)id);
    expect_should_be(0LL, (long long)script_yscript_instance_last_fuel_used(rt, YSCRIPT_INSTANCE_HANDLE_INVALID));
    expect_to_be_true(script_yscript_module_ir(rt, YSCRIPT_MODULE_HANDLE_INVALID) == 0);
    u64 fmt_len = 123U;
    expect_to_be_true(script_yscript_format_source("var x: int = 1;", 15, 0, &fmt_len) == 0);
    expect_should_be(0LL, (long long)fmt_len);
    yscript_runtime_destroy(rt);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_yscript_disabled_stub"));
    return true;
}

void yscript_register_tests(void) {
    test_manager_register_test(test_yscript_disabled_stub, "yscript: disabled stub returns YSCRIPT_ERR_NOT_SUPPORTED");
}

#endif
