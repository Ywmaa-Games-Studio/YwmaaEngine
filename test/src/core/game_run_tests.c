// A scene that is played with the project's own code, without a window.
#include "game_run_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/game_run.h>
#include <core/plugin_schedule.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <core/yreflect.h>
#include <data_structures/darray.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <io/vfs_pak.h>
#include <math/ymath.h>
#include <physics/yphysics.h>
#include <scene/scene_file.h>
#include <scene/scene_physics.h>
#include <scene/scene_tree.h>
#include <scripting/script_components.h>
#include <scripting/script_host.h>
#include <scripting/script_wasm.h>
#include <scripting/script_yscript.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FOLDER ".zig-cache/game_run_test"
#define SCENE "res://run.y_scene"

static const char scene_text[] =
    "!version = 1\n"
    "id = \"22222222-0000-4000-8000-000000000001\"\n\n"
    "[entity id=\"1\" name=\"Main\"]\n"
    "Transform = {}\n\n"
    "[entity id=\"2\" name=\"Runner\" parent=\"1\"]\n"
    "Transform = { position = [1.0, 0.0, 0.0] }\n"
    "RUNNER = { speed = 2.0 }\n\n"
    "[entity id=\"3\" name=\"Eye\" parent=\"2\"]\n"
    "Camera = { is_active = true }\n"
    "Transform = {}\n";

typedef struct RUNNER {
    f32 speed;
} RUNNER;
YPROPERTY_STRUCT(RUNNER, ((RUNNER){.speed = 1.0f}), YPROPERTY_F32(RUNNER, speed, YPROP_ALL));

//START A game
static COMPONENT_ID runner;
static u32 starts, updates, systems, late_systems, stops;
static b8 start_says_no, start_makes_circle;
static f32 seen_late;  // where the runner is drawn, as the last stages see it

static b8 types_register(struct YWORLD* world) {
    runner = yworld_component_register(world, &COMPONENT_DESC_OF(RUNNER, .properties = YSTRUCT_OF(RUNNER)));
    return runner != COMPONENT_ID_INVALID;
}

static f32* runner_place(const GAME* game, b8 is_drawn) {
    f32* result = 0;
    YQUERY query = yquery_begin(game->tree->world, &(YQUERY_DESC){.with = {runner, game->tree->transform, game->tree->world_transform}});
    while (yquery_next(&query)) {
        TRANSFORM_COMP* places = yquery_column(&query, game->tree->transform);
        WORLD_TRANSFORM_COMP* drawn = yquery_column(&query, game->tree->world_transform);
        if (query.count) result = is_drawn ? &drawn[0].matrix.data[12] : &places[0].position.x;
        if (!is_drawn) yquery_tag_add(&query, game->tree->dirty);
    }
    return result;
}

static void runners_run(const PLUGIN_SCHEDULE_CONTEXT* context, void* user_data) {
    (void)user_data;
    const GAME* game = context->frame_user_data;
    ++systems;
    *runner_place(game, false) += 100.0f * context->delta_time;
}

static void late_look(const PLUGIN_SCHEDULE_CONTEXT* context, void* user_data) {
    (void)user_data;
    ++late_systems;
    seen_late = *runner_place(context->frame_user_data, true);
}

static b8 start(GAME* game) {
    ++starts;
    if (start_says_no) return false;
    game->state = &starts;
    plugin_schedule_add(game->schedule, &(PLUGIN_SCHEDULE_SYSTEM_DESC){.name = "late_look", .stage = STAGE_PRE_RENDER, .fn = late_look, .reads = {runner, game->tree->world_transform}, .flags = PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD});
    if (start_makes_circle) {
        plugin_schedule_add(game->schedule, &(PLUGIN_SCHEDULE_SYSTEM_DESC){.name = "one", .stage = STAGE_PRE_PHYSICS, .fn = runners_run, .before = {"two"}, .after = {"two"}, .flags = PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD});
    }
    return plugin_schedule_handle_is_valid(plugin_schedule_add(game->schedule, &(PLUGIN_SCHEDULE_SYSTEM_DESC){.name = "two", .stage = STAGE_PRE_PHYSICS, .fn = runners_run, .flags = PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD}));
}

static void update(GAME* game) {
    ++updates;
    *runner_place(game, false) += game->delta_time;
    if (game->state != &starts || game->frame == 9) game->quits = true;
}

static void stop(GAME* game) {
    if (entity_handle_is_valid(game->scene) && game->tree) ++stops;
}

static const GAME_LIB library = {.api_version = GAME_LIB_API_VERSION, .types_register = types_register, .start = start, .update = update, .stop = stop};
//END A game

static b8 begin(void) {
    starts = updates = systems = late_systems = stops = 0;
    start_says_no = start_makes_circle = false;
    return yname_system_init() && filesystem_create_parent_folders(FOLDER "/assets/x") && vfs_mount("res", FOLDER "/assets", false) &&
           filesystem_write_file(SCENE, scene_text, strlen(scene_text));
}

static u8 games_run(void) {
    expect_to_be_true(begin());
    GAME_RUN run;
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE, .library = &library}));
    expect_to_be_true(starts == 1 && updates == 0 && game_run_has_camera(&run));
    game_run_update(&run, 0.5f);
    // What update and the systems moved is where it is drawn in the same frame: 1 + 0.5 + 50.
    expect_float_to_be(51.5f, seen_late);
    expect_float_to_be(51.5f, *runner_place(&run.game, true));
    while (!run.game.quits) game_run_update(&run, 0.5f);
    expect_to_be_true(updates == 10 && systems == 10 && late_systems == 10 && run.game.frame == 10 && run.game.time == 5.0);
    game_run_stop(&run);
    game_run_stop(&run);
    game_run_update(&run, 0.5f);
    expect_to_be_true(stops == 1 && updates == 10 && !game_run_has_camera(&run));
    // Again, from the file.
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE, .library = &library}));
    expect_to_be_true(run.game.frame == 0 && !run.game.quits && *runner_place(&run.game, true) == 1.0f);
    game_run_stop(&run);
    vfs_unmount("res");
    return true;
}

static u8 games_without_code_run(void) {
    expect_to_be_true(begin());
    GAME_RUN run;
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE}));
    for (u32 i = 0; i < 3; ++i) game_run_update(&run, 0.1f);
    expect_to_be_true(run.game.frame == 3 && !run.game.quits && updates == 0);
    game_run_stop(&run);
    vfs_unmount("res");
    return true;
}

static u8 games_that_cannot_start(void) {
    expect_to_be_true(begin());
    GAME_RUN run;
    start_says_no = true;
    expect_to_be_false(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE, .library = &library}));
    expect_to_be_true(starts == 1 && stops == 0 && !run.game.tree);
    start_says_no = false;
    expect_to_be_false(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = "res://nothing.y_scene", .library = &library}));
    expect_to_be_true(starts == 1 && !run.game.tree);
    // Systems that wait for each other end the game, and don't write an error in every frame.
    start_makes_circle = true;
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE, .library = &library}));
    game_run_update(&run, 0.1f);
    expect_to_be_true(run.game.quits && systems == 0);
    game_run_stop(&run);
    expect_to_be_true(stops == 1);
    vfs_unmount("res");
    return true;
}

//START A game with physics
static const char fall_text[] =
    "!version = 1\n"
    "id = \"22222222-0000-4000-8000-000000000002\"\n\n"
    "[entity id=\"1\" name=\"Main\"]\n"
    "Transform = {}\n\n"
    "[entity id=\"2\" name=\"Floor\" parent=\"1\"]\n"
    "Collider = { size = [20.0, 1.0, 20.0] }\n"
    "Transform = { position = [0.0, -0.5, 0.0] }\n\n"
    "[entity id=\"3\" name=\"Box\" parent=\"1\"]\n"
    "Collider = {}\n"
    "RigidBody = {}\n"
    "Transform = { position = [0.0, 3.0, 0.0] }\n\n"
    "[entity id=\"4\" name=\"Door\" parent=\"1\"]\n"
    "Collider = { size = [1.0, 1.0, 1.0] }\n"
    "Transform = { position = [0.0, 1.0, 0.0] }\n"
    "TriggerArea = {}\n";

static u32 fixed_updates, fixed_before, fixed_after, frames_before, frames_after, enters_in_steps, enters_in_frames;
static b8 is_in_order;
static f32 height_before;

static ENTITY_HANDLE box_find(const GAME* game) {
    ENTITY_HANDLE box = ENTITY_HANDLE_INVALID;
    YQUERY query = yquery_begin(game->tree->world, &(YQUERY_DESC){.with = {game->tree->rigid_body}});
    while (yquery_next(&query)) box = query.entities[0];
    return box;
}

static f32 box_height(const GAME* game) {
    return ((const TRANSFORM_COMP*)yworld_get(game->tree->world, box_find(game), game->tree->transform))->position.y;
}

static u32 enters_count(const GAME* game) {
    u32 count, enters = 0;
    const PHYSICS_AREA_EVENT* events = scene_physics_area_events(game->physics, &count);
    for (u32 i = 0; i < count; ++i) enters += events[i].kind == PHYSICS_EVENT_ENTER && entity_handle_equals(events[i].body, box_find(game));
    return enters;
}

static void before_run(const PLUGIN_SCHEDULE_CONTEXT* context, void* user_data) {
    const GAME* game = context->frame_user_data;
    if (user_data) {
        ++frames_before;
        is_in_order &= frames_before == frames_after + 1 && context->delta_time == 0.05f;
        return;
    }
    ++fixed_before;
    height_before = box_height(game);
    is_in_order &= fixed_before == fixed_updates && fixed_after == fixed_before - 1 && context->delta_time > 0.0166f && context->delta_time < 0.0167f;
}

static void after_run(const PLUGIN_SCHEDULE_CONTEXT* context, void* user_data) {
    const GAME* game = context->frame_user_data;
    if (user_data) {
        ++frames_after;
        is_in_order &= frames_before == frames_after && context->delta_time == 0.05f;
        return;
    }
    ++fixed_after;
    is_in_order &= fixed_after == fixed_before && (fixed_after > 20 || box_height(game) < height_before || !yphysics_is_available());
}

static b8 fall_start(GAME* game) {
    fixed_updates = fixed_before = fixed_after = frames_before = frames_after = enters_in_steps = enters_in_frames = 0;
    is_in_order = true;
    b8 ok = true;
    for (u32 i = 0; i < 2; ++i) {
        struct PLUGIN_SCHEDULE* schedule = i ? game->schedule : game->fixed_schedule;
        void* is_frame = i ? &is_in_order : 0;
        ok &= plugin_schedule_handle_is_valid(plugin_schedule_add(schedule, &(PLUGIN_SCHEDULE_SYSTEM_DESC){.name = "before", .stage = STAGE_PRE_PHYSICS, .fn = before_run, .user_data = is_frame, .flags = PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD}));
        ok &= plugin_schedule_handle_is_valid(plugin_schedule_add(schedule, &(PLUGIN_SCHEDULE_SYSTEM_DESC){.name = "after", .stage = STAGE_POST_PHYSICS, .fn = after_run, .user_data = is_frame, .flags = PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD}));
    }
    return ok;
}

static void fall_fixed_update(GAME* game) {
    ++fixed_updates;
    enters_in_steps += enters_count(game);
    is_in_order &= game->step == fixed_updates - 1 && game->delta_time == scene_physics_step_time(game->physics);
}

static void fall_update(GAME* game) {
    enters_in_frames += enters_count(game);
    is_in_order &= game->delta_time == 0.05f;
}

static u8 games_with_physics_run(void) {
    static const GAME_LIB fall = {.api_version = GAME_LIB_API_VERSION, .start = fall_start, .update = fall_update, .fixed_update = fall_fixed_update};
    expect_to_be_true(begin() && filesystem_write_file(SCENE, fall_text, strlen(fall_text)));
    GAME_RUN run;
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE, .library = &fall}));
    for (u32 i = 0; i < 40; ++i) game_run_update(&run, 0.05f);
    expect_to_be_true(is_in_order && fixed_updates >= 119 && fixed_updates <= 120 && run.game.step == fixed_updates && fixed_after == fixed_updates && frames_after == 40);
    if (yphysics_is_available()) {
        expect_to_be_true(yabs(box_height(&run.game) - 0.5f) < 0.03f);
        expect_to_be_true(enters_in_steps == 1 && enters_in_frames == 1);
    }
    // Only a step: nobody's `update`.
    game_run_step(&run);
    expect_to_be_true(frames_after == 40 && fixed_updates == run.game.step && fixed_after == run.game.step);
    game_run_stop(&run);
    // On the moon, with other steps.
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE, .physics = {.has_gravity = true, .gravity = {{{0, 1, 0}}}, .steps_per_second = 100}}));
    for (u32 i = 0; i < 20; ++i) game_run_update(&run, 0.05f);
    expect_to_be_true(run.game.step == 100 && (!yphysics_is_available() || box_height(&run.game) > 3.4f));
    game_run_stop(&run);
    vfs_unmount("res");
    return true;
}

// The next level, the same one again, and one that isn't there.
static u8 scenes_change(void) {
    expect_to_be_true(begin() && filesystem_write_file("res://next.y_scene", fall_text, strlen(fall_text)));
    GAME_RUN run;
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE}));
    GAME* game = &run.game;
    const ENTITY_HANDLE first = game->scene;
    YWORLD_STATS stats;
    yworld_stats(game->tree->world, &stats);
    const u32 count = stats.entity_count;
    expect_to_be_false(game_scene_change(game, "res://nothing.y_scene"));
    expect_to_be_true(entity_handle_equals(game->scene, first) && !strcmp(game->scene_path, SCENE));
    expect_to_be_true(game_scene_change(game, 0));
    expect_to_be_true(!yworld_is_alive(game->tree->world, first) && game_run_has_camera(&run));
    yworld_stats(game->tree->world, &stats);
    expect_to_be_true(stats.entity_count == count);
    game_run_update(&run, 0.1f);
    expect_to_be_true(game_scene_change(game, "res://next.y_scene"));
    expect_to_be_true(!game_run_has_camera(&run) && !strcmp(game->scene_path, "res://next.y_scene"));
    for (u32 i = 0; i < 40; ++i) game_run_update(&run, 0.05f);
    expect_to_be_true(!yphysics_is_available() || yabs(box_height(game) - 0.5f) < 0.03f);
    // The box is above again, with nothing left of its fall.
    expect_to_be_true(game_scene_change(game, 0) && box_height(game) == 3.0f);
    // While it is paused, nothing falls, nobody steps and no old events are told.
    game->is_paused = true;
    const u64 step = game->step;
    for (u32 i = 0; i < 20; ++i) {
        game_run_update(&run, 0.05f);
        expect_to_be_true(enters_count(game) == 0);
    }
    expect_to_be_true(game->step == step && box_height(game) == 3.0f && game->frame == 61);
    game->is_paused = false;
    for (u32 i = 0; i < 40; ++i) game_run_update(&run, 0.05f);
    expect_to_be_true(game->step > step && (!yphysics_is_available() || yabs(box_height(game) - 0.5f) < 0.03f));
    game_run_stop(&run);
    vfs_unmount("res");
    return true;
}
//END A game with physics



//START Scripts that entities have
static const char script_scene_text[] =
    "!version = 1\n"
    "id = \"22222222-0000-4000-8000-000000000002\"\n\n"
    "[ext_resource]\n"
    "1 = { id = \"1b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9\", path = \"res://mover.yscript\" }\n\n"
    "[entity id=\"1\" name=\"Main\"]\n"
    "Transform = {}\n\n"
    "[entity id=\"2\" name=\"Mover\" parent=\"1\"]\n"
    "Transform = {}\n"
    "Script = { script_asset = @ext(1) }\n";

static const char mover_v1[] =
    "var speed: float = 10.0;\n"
    "var fixed_ticks: int = 0;\n"
    "func on_fixed_update(dt: float) {\n"
    "    fixed_ticks += 1;\n"
    "}\n"
    "func on_update(dt: float) {\n"
    "    yhost_translate(self, Vector3(speed * dt, 0.0, 0.0));\n"
    "}\n";

static const char mover_v2[] =
    "var speed: float = 10.0;\n"
    "var extra: int = 7;\n"
    "func on_update(dt: float) {\n"
    "    yhost_translate(self, Vector3(speed * dt * 2.0, 0.0, 0.0));\n"
    "}\n";

static b8 script_resolve(void* user, ASSET_ID id, char* out_path, u32 path_size) {
    (void)user;
    (void)id;
    snprintf(out_path, path_size, "res://mover.yscript");
    return true;
}

static SCRIPT_COMP* script_find(const GAME* game, ENTITY_HANDLE* out_entity) {
    SCRIPT_COMP* result = 0;
    YQUERY query = yquery_begin(game->tree->world, &(YQUERY_DESC){.with = {game->tree->script}});
    while (yquery_next(&query)) {
        SCRIPT_COMP* scripts = yquery_column(&query, game->tree->script);
        if (query.count && !result) {
            result = &scripts[0];
            *out_entity = query.entities[0];
        }
    }
    return result;
}

static f32 mover_x(const GAME* game, ENTITY_HANDLE entity) {
    const TRANSFORM_COMP* place = yworld_get(game->tree->world, entity, game->tree->transform);
    return place ? place->position.x : -1000.0f;
}

typedef struct GR_PAK_ITEM {
    const char* rel_path;
    const u8* data;
    u64 size;
    ASSET_ID id;
} GR_PAK_ITEM;

static int gr_cmp_pak_items(const void* a, const void* b) {
    return strcmp(((const GR_PAK_ITEM*)a)->rel_path, ((const GR_PAK_ITEM*)b)->rel_path);
}

static u8* gr_build_pak(GR_PAK_ITEM* items, u32 count, u64* out_size) {
    if (count) qsort(items, count, sizeof(GR_PAK_ITEM), gr_cmp_pak_items);
    char* strings = darray_create(char);
    const char nul = 0;
    darray_push(strings, nul);
    YPAK_ENTRY* entries = yallocate_aligned(sizeof(YPAK_ENTRY) * (count ? count : 1u), 8, MEMORY_TAG_RESOURCE);
    YPAK_ID_ENTRY* ids = darray_create(YPAK_ID_ENTRY);
    u8* payloads = darray_create(u8);
    for (u32 i = 0; i < count; ++i) {
        const u32 po = (u32)darray_length(strings);
        for (const char* c = items[i].rel_path;; ++c) {
            darray_push(strings, *c);
            if (!*c) break;
        }
        const u8 zero = 0;
        while (darray_length(payloads) % 16 != 0) darray_push(payloads, zero);
        const u64 off = darray_length(payloads);
        for (u64 b = 0; b < items[i].size; ++b) darray_push(payloads, items[i].data[b]);
        entries[i] = (YPAK_ENTRY){
            .id = items[i].id,
            .path_offset = po,
            .asset_type = ASSET_TYPE_NONE,
            .data_offset = off,
            .stored_size = items[i].size,
            .uncompressed_size = items[i].size,
            .compression = YPAK_COMPRESS_NONE,
            .crc32 = ypak_crc32(items[i].data, items[i].size),
        };
        if (asset_id_is_valid(items[i].id)) {
            const YPAK_ID_ENTRY ide = {.id = items[i].id, .entry_index = i, .source_entry_index = YPAK_NONE_INDEX};
            darray_push(ids, ide);
        }
    }
    const u32 id_count = (u32)darray_length(ids);
    const u64 strings_sz = darray_length(strings);
    const u64 entries_sz = sizeof(YPAK_ENTRY) * count;
    const u64 ids_sz = sizeof(YPAK_ID_ENTRY) * id_count;
    const u64 payload_sz = darray_length(payloads);
    const u64 entries_off = sizeof(YPAK_HEADER);
    const u64 ids_off = entries_off + entries_sz;
    const u64 strings_off = ids_off + ids_sz;
    const u64 data_base = (strings_off + strings_sz + 15ULL) & ~15ULL;
    const u64 total = data_base + payload_sz;
    for (u32 i = 0; i < count; ++i) entries[i].data_offset += data_base;
    YPAK_HEADER h = {
        .magic = YPAK_MAGIC,
        .version = YPAK_VERSION,
        .target = ASSET_TARGET_PC,
        .entry_count = count,
        .id_entry_count = id_count,
        .entries_offset = entries_off,
        .id_table_offset = ids_off,
        .strings_offset = strings_off,
        .strings_size = strings_sz,
        .total_file_size = total,
    };
    u8* buf = yallocate_aligned(total, 16, MEMORY_TAG_RESOURCE);
    memcpy(buf, &h, sizeof(h));
    if (entries_sz) memcpy(buf + entries_off, entries, entries_sz);
    if (ids_sz) memcpy(buf + ids_off, ids, ids_sz);
    memcpy(buf + strings_off, strings, strings_sz);
    if (payload_sz) memcpy(buf + data_base, payloads, payload_sz);
    yfree(entries);
    darray_destroy(ids);
    darray_destroy(strings);
    darray_destroy(payloads);
    *out_size = total;
    return buf;
}

// A project without any library: a .yscript that an entity names moves it, has its values changed by the scene, waits while
// the game is paused, round-trips overrides through .y_scene, and is loaded again when its file is saved.
static u8 scripts_run_without_library(void) {
    if (!script_yscript_is_available()) return true;
    expect_to_be_true(begin());
    expect_to_be_true(filesystem_write_file(SCENE, script_scene_text, strlen(script_scene_text)));
    expect_to_be_true(filesystem_write_file("res://mover.yscript", mover_v1, strlen(mover_v1)));
    GAME_RUN run;
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE, .script_resolve = script_resolve}));
    ENTITY_HANDLE entity;
    SCRIPT_COMP* script = script_find(&run.game, &entity);
    expect_to_be_true(script && script->enabled && asset_id_is_valid(script->script_asset));
    const ASSET_ID id = script->script_asset;
    const f32 two = 2.0f;
    expect_to_be_true(script_override_set(script, yname_create("speed"), YPROPERTY_TYPE_F32, &two, sizeof(two)));

    // Verify scene_file_save preserves overrides cleanly.
    expect_to_be_true(scene_file_save(run.game.tree, run.game.scene, "res://saved.y_scene", 0));

    game_run_update(&run, 0.5f);
    expect_float_to_be(1.0f, mover_x(&run.game, entity));
    expect_to_be_true(script_host_active_count(run.scripts) == 1);
    i32 fixed_ticks = 0;
    expect_to_be_true(yscript_instance_property_get(script_host_runtime(run.scripts), script->instance_handle, yname_hash("fixed_ticks"), &fixed_ticks, sizeof(fixed_ticks)) == YSCRIPT_OK && fixed_ticks > 0);

    // A pause stops them.
    run.game.is_paused = true;
    game_run_update(&run, 0.5f);
    expect_float_to_be(1.0f, mover_x(&run.game, entity));
    run.game.is_paused = false;

    // A broken file is told about, and the script before goes on.
    static const char broken[] = "var speed = ;\n";
    expect_to_be_true(filesystem_write_file("res://mover.yscript", broken, strlen(broken)));
    const u32 generation = script_host_generation(run.scripts);
    for (u32 i = 0; i < 3; ++i) game_run_update(&run, 0.3f);
    expect_to_be_true(script_host_generation(run.scripts) == generation);
    expect_to_be_true(script_host_error(run.scripts, id)[0] != 0);
    const f32 before = mover_x(&run.game, entity);
    game_run_update(&run, 0.5f);
    expect_float_to_be(before + 1.0f, mover_x(&run.game, entity));

    // A saved file is loaded again, and the values stay: it moves twice as far now, with the speed of 2.
    expect_to_be_true(filesystem_write_file("res://mover.yscript", mover_v2, strlen(mover_v2)));
    for (u32 i = 0; i < 3; ++i) game_run_update(&run, 0.3f);
    expect_to_be_true(script_host_generation(run.scripts) == generation + 1);
    expect_to_be_true(script_host_error(run.scripts, id)[0] == 0);
    const f32 after = mover_x(&run.game, entity);
    i32 extra = 0;
    expect_to_be_true(yscript_instance_property_get(script_host_runtime(run.scripts), script->instance_handle, yname_hash("extra"), &extra, sizeof(extra)) == YSCRIPT_OK && extra == 7);
    game_run_update(&run, 0.5f);
    expect_float_to_be(after + 2.0f, mover_x(&run.game, entity));

    // Another scene: the old instance is gone, and the new one starts.
    expect_to_be_true(game_scene_change(&run.game, 0));
    game_run_update(&run, 0.1f);
    expect_to_be_true(script_host_active_count(run.scripts) == 1);
    game_run_stop(&run);

    // Reload saved scene with overrides and verify they apply automatically.
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = "res://saved.y_scene", .script_resolve = script_resolve}));
    game_run_update(&run, 0.5f);
    script = script_find(&run.game, &entity);
    expect_to_be_true(script != 0);
    expect_float_to_be(2.0f, mover_x(&run.game, entity));
    game_run_stop(&run);

    // The editor's way: no scene, only the properties of the script.
    SCRIPT_HOST* schema = script_host_create(&(SCRIPT_HOST_CONFIG){.resolve = script_resolve});
    expect_to_be_true(schema != 0);
    const YSTRUCT_DESC* properties = script_host_schema(schema, id);
    expect_to_be_true(properties && ystruct_property_find(properties, yname_hash("speed")) && ystruct_property_find(properties, yname_hash("extra")));
    script_host_destroy(schema);
    vfs_unmount("res");
    return true;
}

// Packed .ypak bundle with zero game_lib and default resolver (vfs_pak_find_by_id).
static u8 scripts_run_from_ypak_without_library(void) {
    if (!script_yscript_is_available()) return true;
    expect_to_be_true(yname_system_init());
    ASSET_ID script_id = ASSET_ID_NONE;
    expect_to_be_true(asset_id_from_string("1b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9", &script_id));
    GR_PAK_ITEM items[] = {
        {.rel_path = "run.y_scene", .data = (const u8*)script_scene_text, .size = strlen(script_scene_text), .id = ASSET_ID_NONE},
        {.rel_path = "mover.yscript", .data = (const u8*)mover_v1, .size = strlen(mover_v1), .id = script_id},
    };
    u64 pak_size = 0;
    u8* pak_bytes = gr_build_pak(items, 2, &pak_size);
    expect_to_be_true(pak_bytes != 0);
    VFS_PAK* pak = vfs_pak_mount_memory("res", pak_bytes, pak_size, false, 100);
    expect_to_be_true(pak != 0);

    GAME_RUN run;
    const b8 started = game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = "res://run.y_scene"});
    ENTITY_HANDLE entity = ENTITY_HANDLE_INVALID;
    SCRIPT_COMP* script = 0;
    u32 active = 0;
    f32 x = -1000.0f;
    i32 fixed_ticks = 0;
    if (started) {
        game_run_update(&run, 0.5f);
        script = script_find(&run.game, &entity);
        active = script_host_active_count(run.scripts);
        if (script) {
            x = mover_x(&run.game, entity);
            (void)yscript_instance_property_get(script_host_runtime(run.scripts), script->instance_handle, yname_hash("fixed_ticks"), &fixed_ticks, sizeof(fixed_ticks));
        }
        game_run_stop(&run);
    }
    vfs_pak_unmount(pak);
    yfree(pak_bytes);

    expect_to_be_true(started);
    expect_to_be_true(script != 0 && active == 1);
    expect_float_to_be(5.0f, x);
    expect_to_be_true(fixed_ticks > 0);
    return true;
}

#if defined(YSCRIPT_WASM_ENABLED) && YSCRIPT_WASM_ENABLED && defined(YSCRIPT_WASM_TEST_FIXTURES)
extern const u8 g_wasm_sample_c_spinner[];
extern const u64 g_wasm_sample_c_spinner_size;

static const char wasm_scene_text[] =
    "!version = 1\n"
    "id = \"22222222-0000-4000-8000-000000000003\"\n\n"
    "[ext_resource]\n"
    "1 = { id = \"3b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9\", path = \"res://spinner.wasm\" }\n\n"
    "[entity id=\"1\" name=\"Main\"]\n"
    "Transform = {}\n\n"
    "[entity id=\"2\" name=\"Spinner\" parent=\"1\"]\n"
    "Transform = {}\n"
    "Script = { script_asset = @ext(1) }\n";

static u8 wasm_script_runs_without_library(void) {
    if (!script_wasm_is_available()) return true;
    expect_to_be_true(yname_system_init());
    ASSET_ID wasm_id = ASSET_ID_NONE;
    expect_to_be_true(asset_id_from_string("3b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9", &wasm_id));
    GR_PAK_ITEM items[] = {
        {.rel_path = "wasm.y_scene", .data = (const u8*)wasm_scene_text, .size = strlen(wasm_scene_text), .id = ASSET_ID_NONE},
        {.rel_path = "spinner.wasm", .data = g_wasm_sample_c_spinner, .size = g_wasm_sample_c_spinner_size, .id = wasm_id},
    };
    u64 pak_size = 0;
    u8* pak_bytes = gr_build_pak(items, 2, &pak_size);
    expect_to_be_true(pak_bytes != 0);
    VFS_PAK* pak = vfs_pak_mount_memory("res", pak_bytes, pak_size, false, 100);
    expect_to_be_true(pak != 0);

    GAME_RUN run;
    const b8 started = game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = "res://wasm.y_scene"});
    ENTITY_HANDLE entity = ENTITY_HANDLE_INVALID;
    SCRIPT_COMP* script = 0;
    u32 active = 0;
    f32 pos_y = -1000.0f;
    if (started) {
        game_run_update(&run, 0.5f);
        game_run_update(&run, 0.5f);
        script = script_find(&run.game, &entity);
        active = script_host_active_count(run.scripts);
        const TRANSFORM_COMP* tr = script ? yworld_get(run.game.tree->world, entity, run.game.tree->transform) : 0;
        if (tr) pos_y = tr->position.y;
        game_run_stop(&run);
    }
    vfs_pak_unmount(pak);
    yfree(pak_bytes);

    expect_to_be_true(started);
    expect_to_be_true(script != 0 && active == 1);
    expect_float_to_be(0.5f, pos_y);
    return true;
}
#endif
//END Scripts that entities have

void game_run_register_tests(void) {
    test_manager_register_test(scripts_run_without_library, "Game: .yscript assets of Script components run without a library, and load again when saved");
    test_manager_register_test(scripts_run_from_ypak_without_library, "Game: .yscript assets run from a .ypak without a library");
#if defined(YSCRIPT_WASM_ENABLED) && YSCRIPT_WASM_ENABLED && defined(YSCRIPT_WASM_TEST_FIXTURES)
    test_manager_register_test(wasm_script_runs_without_library, "Game: .wasm assets run from a .ypak without a library");
#endif
    test_manager_register_test(scenes_change, "Game: another scene in the place of the first, the same again, and a pause");
    test_manager_register_test(games_with_physics_run, "Game: bodies fall, with fixed_update and both schedules in their order");
    test_manager_register_test(games_run, "Game: a scene is played with start, update, systems and stop");
    test_manager_register_test(games_without_code_run, "Game: a scene is played without a library");
    test_manager_register_test(games_that_cannot_start, "Game: one that can't start leaves nothing behind");
}
