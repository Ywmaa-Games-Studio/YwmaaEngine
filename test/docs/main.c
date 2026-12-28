// The programs of the guide, each as the library that somebody gets who copies it: loaded like the editor and the game load it, and
// played without a window. Arguments: <page>=<library>, more than once.
#include "docs_tests.h"
#include "../src/expect.h"

#include <audio/audio_system.h>
#include <core/console.h>
#include <core/event.h>
#include <core/game_lib.h>
#include <core/game_run.h>
#include <core/project.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <renderer/debug_lines.h>
#include <scene/scene_animation.h>
#include <scene/scene_audio.h>
#include <scene/scene_tree.h>
#include <stdio.h>
#include <string.h>
#include <systems/asset_system.h>
#include <systems/job_system.h>
#include <systems/model_system.h>
#include <systems/resource_system.h>
#ifdef YUI_YWMAA
#include <ui/ui_core.h>
#endif

#ifndef YPHYSICS_NONE
#include <core/plugin_loader.h>
#include <physics_jolt_plugin_main.h>
#endif

#define FOLDER ".zig-cache/docs_test"
#define SECONDS 0.1f

static INPUT_STATE* input;
static E_KEYS later_key;
static u32 later_frames;

//START Helpers
b8 docs_file_write(const char* path, const char* text) {
    return filesystem_write_file(path, text, strlen(text));
}

b8 docs_heap_create(YHEAP* out_heap) {
    return yheap_create(&(YHEAP_CONFIG){.name = "docs"}, out_heap);
}
void docs_heap_destroy(YHEAP* heap) {
    yheap_destroy(heap);
}

void docs_key_press_later(E_KEYS key, u32 frames) {
    later_key = key;
    later_frames = frames + 1;
}

void docs_input_frame(void) {
    if (later_frames && !--later_frames) input_process_key(later_key, true);
}

void docs_input_frame_end(void) {
    input_update(0);
    if (later_key && !later_frames) {
        input_process_key(later_key, false);
        later_key = (E_KEYS)0;
    }
}

typedef struct PLAYED {
    PROJECT project;
    GAME_LIB_LOADED library;
    GAME_RUN run;
} PLAYED;

#define HEAD "!version = 1\n\n[entity id=\"1\" name=\"main\"]\n\n"

static b8 play(PLAYED* played, const char* library, const char* scene) {
    *played = (PLAYED){0};
    snprintf(played->project.folder, sizeof(played->project.folder), "%s", FOLDER);
    char problem[384];
    if (!game_lib_load(&played->project, "my_game", library, &played->library, problem, sizeof(problem))) {
        PRINT_ERROR("%s: %s", library, problem);
        return false;
    }
    return docs_file_write("res://scenes/main.y_scene", scene) &&
           game_run_start(&played->run, &(GAME_RUN_CONFIG){.scene_path = "res://scenes/main.y_scene", .library = &played->library.functions, .leaves_audio_output_closed = true});
}

static void frames(PLAYED* played, u32 count) {
    for (u32 i = 0; i < count && !played->run.game.quits; ++i) {
        docs_input_frame();
        debug_lines_clear();
        game_run_update(&played->run, SECONDS);
        docs_input_frame_end();
    }
}

static void end(PLAYED* played) {
    game_run_stop(&played->run);
    game_lib_unload(&played->library);
}

static ENTITY_HANDLE entity_get(const PLAYED* played, const char* name) {
    const SCENE_TREE* tree = played->run.game.tree;
    const ENTITY_HANDLE root = played->run.game.scene;
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) {
        const NAME_COMP* found = yworld_get(tree->world, entity, tree->name);
        if (found && found->name == yname_hash(name)) return entity;
    }
    return ENTITY_HANDLE_INVALID;
}

static TRANSFORM_COMP place_get(const PLAYED* played, const char* name) {
    const SCENE_TREE* tree = played->run.game.tree;
    const TRANSFORM_COMP* place = yworld_get(tree->world, entity_get(played, name), tree->transform);
    return place ? *place : (TRANSFORM_COMP){0};
}

// Around Y.
static f32 angle_get(const PLAYED* played, const char* name) {
    const Quaternion q = place_get(played, name).rotation;
    return rad_to_deg(2.0f * yatan2(q.y, q.w));
}

static u32 entity_count(const PLAYED* played, COMPONENT_ID with) {
    u32 count = 0;
    YQUERY query = yquery_begin(played->run.game.tree->world, &(YQUERY_DESC){.with = {with}});
    while (yquery_next(&query)) count += query.count;
    return count;
}

static f32 number_get(const PLAYED* played, const char* entity, const char* component, const char* property) {
    const YWORLD* world = played->run.game.tree->world;
    const COMPONENT_ID type = yworld_component_find(world, yname_hash(component));
    const u8* value = type ? yworld_get(world, entity_get(played, entity), type) : 0;
    if (!value) return -1.0f;
    const YSTRUCT_DESC* table = yworld_component_desc(world, type)->properties;
    for (u32 i = 0; i < table->property_count; ++i) if (strcmp(table->properties[i].name, property) == 0) return *(const f32*)(value + table->properties[i].offset);
    return -1.0f;
}
//END Helpers

//START The pages
static u8 first_steps(const char* library) {
    PLAYED played;
    expect_to_be_true(play(&played, library, HEAD));
    frames(&played, 2);
    expect_to_be_true(played.run.game.frame == 2 && !played.library.functions.types_register);
    end(&played);
    return true;
}

#define SPINNERS HEAD                                                                  \
    "[entity id=\"2\" name=\"Slow\" parent=\"1\"]\nTransform = {}\nSPINNER = {}\n\n"   \
    "[entity id=\"3\" name=\"Fast\" parent=\"1\"]\nTransform = {}\nSPINNER = { speed = 180.0 }\n"

static u8 spins(const char* library, b8 has_texts) {
    PLAYED played;
    expect_to_be_true(play(&played, library, SPINNERS));
    frames(&played, 5);
    expect_float_to_be(45.0f, angle_get(&played, "Slow"));
    expect_float_to_be(90.0f, angle_get(&played, "Fast"));
    const YWORLD* world = played.run.game.tree->world;
    const COMPONENT_DESC* desc = yworld_component_desc(world, yworld_component_find(world, yname_hash("SPINNER")));
    expect_to_be_true((desc->description != 0) == has_texts && (desc->properties->properties[0].tooltip != 0) == has_texts);
    end(&played);
    return true;
}
static u8 first_component(const char* library) { return spins(library, true); }
// With -DYHELP_TEXTS_OFF.
static u8 first_component_small(const char* library) { return spins(library, false); }

static u8 start_update_stop(const char* library) {
    PLAYED played;
    expect_to_be_true(play(&played, library, HEAD));
    frames(&played, 100);
    expect_to_be_true(played.run.game.quits && played.run.game.frame >= 30 && played.run.game.frame <= 31);
    end(&played);
    return true;
}

static u8 input_page(const char* library) {
    PLAYED played;
    expect_to_be_true(play(&played, library, HEAD "[entity id=\"2\" name=\"Player\" parent=\"1\"]\nTransform = {}\nPLAYER = {}\n"));
    input_process_key(KEY_D, true);
    frames(&played, 5);
    expect_float_to_be(2.0f, place_get(&played, "Player").position.x);
    input_process_key(KEY_D, false);
    input_process_key(KEY_W, true);
    input_process_key(KEY_SPACE, true);
    frames(&played, 5);
    expect_float_to_be(2.0f, place_get(&played, "Player").position.x);
    expect_float_to_be(-4.0f, place_get(&played, "Player").position.z);
    input_process_key(KEY_W, false);
    input_process_key(KEY_SPACE, false);
    docs_key_press_later(KEY_ESCAPE, 2);
    frames(&played, 10);
    expect_to_be_true(played.run.game.quits && played.run.game.frame == 13);
    end(&played);
    return true;
}

static u8 scenes(const char* library) {
    PLAYED played;
    expect_to_be_true(docs_file_write("res://scenes/enemy.y_scene", "!version = 1\n\n[entity id=\"1\" name=\"Enemy\"]\nTransform = {}\n"));
    expect_to_be_true(play(&played, library, HEAD "[entity id=\"2\" name=\"Lamp\" parent=\"1\"]\nTransform = {}\nPointLight = {}\n"));
    const SCENE_TREE* tree = played.run.game.tree;
    docs_key_press_later(KEY_SPACE, 0);
    frames(&played, 3);
    expect_to_be_true(entity_count(&played, tree->mesh_instance) == 1);
    frames(&played, 30);
    expect_to_be_true(entity_count(&played, tree->mesh_instance) == 0);
    docs_key_press_later(KEY_L, 0);
    frames(&played, 1);
    const POINT_LIGHT_COMP* light = yworld_get(tree->world, entity_get(&played, "Lamp"), tree->point_light);
    expect_float_to_be(0.1f, light->color.y);
    docs_key_press_later(KEY_E, 0);
    frames(&played, 1);
    expect_to_be_true(entity_handle_is_valid(entity_get(&played, "Enemy")));
    end(&played);
    // Without a lamp, there is only a warning.
    expect_to_be_true(play(&played, library, HEAD));
    docs_key_press_later(KEY_L, 0);
    frames(&played, 2);
    end(&played);
    return true;
}

static u8 physics(const char* library) {
#ifdef YPHYSICS_NONE
    (void)library;  // Nothing falls.
#else
    PLAYED played;
    expect_to_be_true(play(&played, library, HEAD
        "[entity id=\"2\" name=\"Floor\" parent=\"1\"]\nTransform = { scale = [10.0, 1.0, 10.0] }\nCollider = {}\n\n"
        "[entity id=\"3\" name=\"Box\" parent=\"1\"]\nTransform = { position = [3.0, 4.0, 0.0] }\nCollider = {}\nRigidBody = {}\n\n"
        "[entity id=\"4\" name=\"Goal\" parent=\"1\"]\nTransform = { position = [0.0, 1.0, 0.0] }\nCollider = {}\nTriggerArea = {}\n"));
    const SCENE_TREE* tree = played.run.game.tree;
    docs_key_press_later(KEY_SPACE, 0);
    frames(&played, 1);
    expect_to_be_true(entity_count(&played, tree->rigid_body) == 2);
    // The ball falls into the area, is thrown up, and is above where it started before it comes back.
    f32 highest = 0.0f;
    for (u32 i = 0; i < 25; ++i) {
        frames(&played, 1);
        YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->rigid_body, tree->transform}});
        while (yquery_next(&query)) {
            const TRANSFORM_COMP* places = yquery_column(&query, tree->transform);
            for (u32 k = 0; k < query.count; ++k) if (yabs(places[k].position.x) < 1.0f && i > 12 && places[k].position.y > highest) highest = places[k].position.y;
        }
    }
    expect_to_be_true(highest > 2.5f);
    expect_to_be_true(yabs(place_get(&played, "Box").position.y - 1.0f) < 0.03f);
    end(&played);
#endif
    return true;
}

static u8 characters(const char* library) {
#ifdef YPHYSICS_NONE
    (void)library;  // Nobody walks.
#else
    PLAYED played;
    expect_to_be_true(play(&played, library, HEAD
        "[entity id=\"2\" name=\"Floor\" parent=\"1\"]\nTransform = { scale = [40.0, 1.0, 40.0] }\nCollider = {}\n\n"
        "[entity id=\"3\" name=\"Step\" parent=\"1\"]\nTransform = { position = [0.0, 0.5, -6.0], scale = [4.0, 0.6, 4.0] }\nCollider = {}\n\n"
        "[entity id=\"4\" name=\"Player\" parent=\"1\"]\nTransform = { position = [0.0, 1.0, 0.0] }\nCharacterController = {}\n"));
    const SCENE_TREE* tree = played.run.game.tree;
    const ENTITY_HANDLE player = entity_get(&played, "Player");
    frames(&played, 5);
    expect_to_be_true(yabs(place_get(&played, "Player").position.y - 0.5f) < 0.01f);
    // Forward, and up the step.
    input_process_key(KEY_W, true);
    frames(&played, 13);
    input_process_key(KEY_W, false);
    expect_to_be_true(yabs(place_get(&played, "Player").position.z + 5.2f) < 0.1f && yabs(place_get(&played, "Player").position.y - 0.8f) < 0.01f);
    frames(&played, 1);
    const f32 z = place_get(&played, "Player").position.z;
    // Two jumps, and no third one.
    f32 highest = 0.0f;
    for (u32 i = 0; i < 25; ++i) {
        if (i == 0 || i == 5 || i == 8) docs_key_press_later(KEY_SPACE, 0);
        frames(&played, 1);
        highest = YMAX(highest, place_get(&played, "Player").position.y);
    }
    expect_to_be_true(highest > 2.8f && highest < 3.5f && yabs(place_get(&played, "Player").position.y - 0.8f) < 0.01f && yabs(place_get(&played, "Player").position.z - z) < 0.01f);
    // Higher from the trampoline.
    ((NAME_COMP*)yworld_get(tree->world, entity_get(&played, "Step"), tree->name))->name = yname_create("Trampoline");
    docs_key_press_later(KEY_SPACE, 0);
    for (u32 i = 0; i < 45; ++i) {
        frames(&played, 1);
        highest = YMAX(highest, place_get(&played, "Player").position.y);
    }
    expect_to_be_true(highest > 5.0f && yabs(place_get(&played, "Player").position.y - 0.8f) < 0.01f);
    // Crouching and turning.
    input_process_key(KEY_C, true);
    input_process_key(KEY_Q, true);
    frames(&played, 5);
    expect_to_be_true(yabs(scene_physics_character_height(played.run.game.physics, player) - 1.0f) < 0.001f && yabs(angle_get(&played, "Player") - rad_to_deg(1.5f)) < 0.5f);
    input_process_key(KEY_C, false);
    input_process_key(KEY_Q, false);
    frames(&played, 2);
    expect_to_be_true(yabs(scene_physics_character_height(played.run.game.physics, player) - 1.8f) < 0.001f);
    expect_to_be_true(((const CHARACTER_CONTROLLER_COMP*)yworld_get(tree->world, player, tree->character_controller))->is_on_ground);
    end(&played);
#endif
    return true;
}

static void* system_start(b8 (*init)(u64*, void*, void*), void* config) {
    u64 size = 0;
    init(&size, 0, config);
    void* state = yallocate_aligned(size ? size : 1, 64, MEMORY_TAG_ENGINE);
    yzero_memory(state, size);
    return init(&size, state, config) ? state : 0;
}

#ifdef YAUDIO_MINIAUDIO
// The volume on both sides at the end of the next frame. The files have the same value everywhere.
static Vector2 frame_hear(PLAYED* played) {
    static f32 samples[4800 * 2];
    frames(played, 1);
    yaudio_render_frames(audio_system_context(), samples, 4800);
    audio_system_update(false);
    return (Vector2){samples[9598], samples[9599]};
}

static b8 is_heard(Vector2 heard, f32 left, f32 right) {
    if (yabs(heard.x - left) < 0.002f && yabs(heard.y - right) < 0.002f) return true;
    PRINT_ERROR("Heard %f %f instead of %f %f.", (f64)heard.x, (f64)heard.y, (f64)left, (f64)right);
    return false;
}

static b8 sound_check(const char* library) {
    PLAYED played;
    expect_to_be_true(play(&played, library,
        "!version = 1\n\n[ext_resource]\n"
        "1 = { id = \"66666666-0000-4000-8000-000000000001\", path = \"res://sounds/1.wav\" }\n"
        "2 = { id = \"66666666-0000-4000-8000-000000000002\", path = \"res://sounds/2.wav\" }\n"
        "3 = { id = \"66666666-0000-4000-8000-000000000003\", path = \"res://sounds/3.wav\" }\n\n"
        "[entity id=\"1\" name=\"main\"]\n\n"
        "[entity id=\"2\" name=\"Music\" parent=\"1\"]\nTransform = {}\nAudioSource = { is_3d = false, is_looping = true, plays_at_start = true, sound = @ext(1) }\n\n"
        "[entity id=\"3\" name=\"Waterfall\" parent=\"1\"]\nTransform = { position = [5.0, 0.0, 0.0] }\nAudioSource = { falloff = \"linear\", is_looping = true, max_distance = 9.0, plays_at_start = true, sound = @ext(2), volume = 0.5 }\n\n"
        "[entity id=\"4\" name=\"Bell\" parent=\"1\"]\nTransform = {}\nAudioSource = { sound = @ext(3) }\n\n"
        "[entity id=\"5\" name=\"Coin\" parent=\"1\"]\nTransform = {}\nAudioSource = { sound = @ext(3) }\n"));
    frame_hear(&played);
    job_system_drain();
    asset_system_update();
    frame_hear(&played);
    // 0.1 each. The waterfall has half of that, and the distance leaves half again.
    const f32 half = 0.0707107f, left = 0.025f * 0.0784591f, right = 0.025f * 0.9969173f;
    expect_to_be_true(is_heard(frame_hear(&played), half + left, half + right));
    docs_key_press_later(KEY_M, 0);
    frame_hear(&played);
    expect_to_be_true(is_heard(frame_hear(&played), left, right));
    docs_key_press_later(KEY_SPACE, 0);
    expect_to_be_true(is_heard(frame_hear(&played), half + left, half + right));
    for (u32 i = 0; i < 3; ++i) frame_hear(&played);
    expect_to_be_true(is_heard(frame_hear(&played), left, right));
    docs_key_press_later(KEY_C, 0);
    expect_to_be_true(is_heard(frame_hear(&played), half + left, half + right) && !entity_handle_is_valid(entity_get(&played, "Coin")));
    docs_key_press_later(KEY_C, 0);
    for (u32 i = 0; i < 3; ++i) frame_hear(&played);
    expect_to_be_true(is_heard(frame_hear(&played), left, right));
    input_process_key(KEY_DOWN, true);
    for (u32 i = 0; i < 7; ++i) frame_hear(&played);
    input_process_key(KEY_DOWN, false);
    expect_to_be_true(is_heard(frame_hear(&played), 0.0f, 0.0f));
    docs_key_press_later(KEY_M, 0);
    frame_hear(&played);
    expect_to_be_true(is_heard(frame_hear(&played), half, half));
    end(&played);
    return true;
}
#endif

static u8 sound(const char* library) {
#ifndef YAUDIO_MINIAUDIO
    (void)library;  // Nothing reads the files.
    return true;
#else
    // Files with 0.1 everywhere, for 0.2 s.
    for (u32 i = 0; i < 3; ++i) {
        struct {
            u32 header[11];
            i16 samples[9600];
        } wav = {{0x46464952, 36 + 19200, 0x45564157, 0x20746D66, 16, 0x00010001, 48000, 96000, 0x00100002, 0x61746164, 19200}, {0}};
        for (u32 k = 0; k < 9600; ++k) wav.samples[k] = 3277;
        char path[128], text[96];
        snprintf(path, sizeof(path), FOLDER "/assets/sounds/%u.wav", i + 1);
        filesystem_create_parent_folders(path);
        expect_to_be_true(filesystem_write_file(path, &wav, sizeof(wav)));
        snprintf(path, sizeof(path), FOLDER "/assets/sounds/%u.wav.import", i + 1);
        snprintf(text, sizeof(text), "!version = 1\nid = \"66666666-0000-4000-8000-00000000000%u\"\n", i + 1);
        expect_to_be_true(docs_file_write(path, text));
    }
    vfs_mount("cache", FOLDER "/cache", false);
    void* console = system_start(console_init, 0);
    void* events = system_start(event_system_init, 0);
    void* resources = system_start(resource_system_init, &(RESOURCE_SYSTEM_CONFIG){.max_loader_count = 16, .asset_base_path = FOLDER "/assets"});
    void* assets = system_start(asset_system_init, 0);
    void* audio = system_start(audio_system_init, 0);
    const b8 ok = console && events && resources && assets && audio && sound_check(library);
    job_system_drain();
    asset_system_shutdown(assets);
    audio_system_shutdown(audio);
    resource_system_shutdown(resources);
    event_system_shutdown(events);
    console_shutdown(console);
    void* const states[] = {console, events, resources, assets, audio};
    for (u32 i = 0; i < 5; ++i) yfree(states[i]);
    vfs_unmount("cache");
    return vfs_mount("res", FOLDER "/assets", false) && ok;
#endif
}

static b8 plays(PLAYED* played, const char* clip) {
    return scene_animation_is_playing(played->run.game.animation, entity_get(played, "Fox"), clip);
}

static u8 animation_check(const char* library) {
    PLAYED played;
    expect_to_be_true(play(&played, library,
        "!version = 1\n\n[ext_resource]\n1 = { id = \"77777777-0000-4000-8000-000000000001\", path = \"res://models/Fox.glb\" }\n\n"
        "[entity id=\"1\" name=\"main\"]\n\n"
        "[entity id=\"2\" name=\"Fox\" parent=\"1\"]\nTransform = { scale = [0.02, 0.02, 0.02] }\nMeshInstance = { mesh = @ext(1) }\nAnimator = { clip = \"Walk\", plays_at_start = false }\n"));
    frames(&played, 1);
    job_system_drain();
    asset_system_update();
    frames(&played, 1);
    expect_to_be_true(plays(&played, "Survey"));
    // 1 s of walking, which takes 0.7 s: two steps in the first round, and the one at 0.1 s again.
    input_process_key(KEY_W, true);
    u32 steps = 0;
    for (u32 i = 0; i < 9; ++i) {
        frames(&played, 1);
        steps += scene_animation_event_count(played.run.game.animation, entity_get(&played, "Fox"), "step");
    }
    expect_to_be_true(plays(&played, "Walk") && steps == 3);
    input_process_key(KEY_LSHIFT, true);
    frames(&played, 1);
    expect_to_be_true(plays(&played, "Run"));
    docs_key_press_later(KEY_P, 0);
    frames(&played, 2);
    SCENE_ANIMATION_STATE state, later;
    expect_to_be_true(scene_animation_state_get(played.run.game.animation, entity_get(&played, "Fox"), &state) && state.is_paused);
    frames(&played, 3);
    expect_to_be_true(scene_animation_state_get(played.run.game.animation, entity_get(&played, "Fox"), &later) && later.time == state.time);
    input_process_key(KEY_W, false);
    input_process_key(KEY_LSHIFT, false);
    docs_key_press_later(KEY_P, 0);
    frames(&played, 2);
    expect_to_be_true(plays(&played, "Survey"));
    end(&played);
    return true;
}

static u8 animation_page(const char* library) {
    u64 size = 0;
    void* model = filesystem_read_file("assets/models/Fox.glb", &size);
    expect_to_be_true(model != 0);
    filesystem_create_parent_folders(FOLDER "/assets/models/Fox.glb");
    const b8 is_written = filesystem_write_file(FOLDER "/assets/models/Fox.glb", model, size);
    yfree(model);
    expect_to_be_true(is_written && docs_file_write(FOLDER "/assets/models/Fox.glb.import", "!version = 1\nid = \"77777777-0000-4000-8000-000000000001\"\n\n[sub_asset_overrides]\nanim:Walk.events = [{ name = \"step\", time = 0.1 }, { name = \"step\", time = 0.45 }]\n"));
    vfs_mount("cache", FOLDER "/cache", false);
    void* console = system_start(console_init, 0);
    void* events = system_start(event_system_init, 0);
    void* resources = system_start(resource_system_init, &(RESOURCE_SYSTEM_CONFIG){.max_loader_count = 16, .asset_base_path = FOLDER "/assets"});
    void* assets = system_start(asset_system_init, 0);
    model_system_init();
    const b8 ok = console && events && resources && assets && animation_check(library);
    asset_system_update();
    job_system_drain();
    asset_system_shutdown(assets);
    resource_system_shutdown(resources);
    event_system_shutdown(events);
    console_shutdown(console);
    void* const states[] = {console, events, resources, assets};
    for (u32 i = 0; i < 4; ++i) yfree(states[i]);
    vfs_unmount("cache");
    return vfs_mount("res", FOLDER "/assets", false) && ok;
}

static u8 systems(const char* library) {
    PLAYED played;
    expect_to_be_true(play(&played, library, SPINNERS "HEALTH = { now = 90.0 }\nDRIFT = {}\n"));
    frames(&played, 5);
    expect_float_to_be(90.0f, angle_get(&played, "Fast"));
    expect_float_to_be(0.25f, place_get(&played, "Fast").position.x);
    expect_float_to_be(92.5f, number_get(&played, "Fast", "HEALTH", "now"));
    frames(&played, 30);
    expect_float_to_be(100.0f, number_get(&played, "Fast", "HEALTH", "now"));
    end(&played);
    return true;
}

static u8 finding_mistakes(const char* library) {
    PLAYED played;
    expect_to_be_true(play(&played, library, HEAD
        "[entity id=\"2\" name=\"Alarm\" parent=\"1\"]\nTransform = {}\nALARM = { target = @entity(3) }\n\n"
        "[entity id=\"3\" name=\"Thief\" parent=\"1\"]\nTransform = { position = [4.0, 0.0, 0.0] }\n"));
    frames(&played, 1);
    const u32 lines = debug_lines_count();
    expect_to_be_true(lines > 8 && debug_lines_vertices()[0].color == 0xFF00FF00u);
    const SCENE_TREE* tree = played.run.game.tree;
    yworld_property_set(tree->world, entity_get(&played, "Thief"), tree->transform, yname_hash("position"), &(Vector3){2.0f, 0.0f, 0.0f});
    frames(&played, 1);
    expect_to_be_true(debug_lines_count() == lines && debug_lines_vertices()[0].color == 0xFF0000FFu);
    yworld_despawn(tree->world, entity_get(&played, "Thief"));
    frames(&played, 1);
    expect_to_be_true(debug_lines_count() == 0);
    end(&played);
    return true;
}

#ifdef YUI_YWMAA
static Vector2 text_measure(void* user_data, const UI_TEXT_DESC* text, f32 max_width) {
    (void)user_data;
    (void)max_width;
    return (Vector2){{{(f32)text->length * text->font_size * 0.5f, text->font_size}}};
}

static void menu_frames(PLAYED* played, u32 count) {
    for (u32 i = 0; i < count; ++i) {
        ui_begin_frame(800, 600);
        frames(played, 1);
        ui_end_frame();
    }
}

// With the keyboard: Tab goes to a button, Enter presses it.
static void menu_press(PLAYED* played, u32 button) {
    for (u32 i = 0; i < button; ++i) ui_event_key(UI_KEY_TAB, 0);
    menu_frames(played, 1);
    ui_event_key(UI_KEY_ENTER, 0);
    menu_frames(played, 2);
}

static u8 menus_check(const char* library) {
    PLAYED played;
    expect_to_be_true(play(&played, library, HEAD "[entity id=\"2\" name=\"Lamp\" parent=\"1\"]\nTransform = {}\n"));
    menu_frames(&played, 5);
    expect_to_be_true(played.run.game.is_paused);
    yworld_despawn(played.run.game.tree->world, entity_get(&played, "Lamp"));
    menu_press(&played, 1);
    expect_to_be_true(!played.run.game.is_paused && entity_handle_is_valid(entity_get(&played, "Lamp")));
    docs_key_press_later(KEY_ESCAPE, 0);
    menu_frames(&played, 3);
    expect_to_be_true(played.run.game.is_paused);
    menu_press(&played, 1);
    expect_to_be_true(!played.run.game.is_paused);
    menu_frames(&played, 110);
    expect_to_be_true(played.run.game.is_paused && !played.run.game.quits);
    menu_press(&played, 2);
    expect_to_be_true(played.run.game.quits);
    end(&played);
    return true;
}

static u8 menus(const char* library) {
    static UI_CONTEXT context;
    if (!ui_context_create(&(UI_CONFIG){.measure_text = text_measure}, &context)) return false;
    ui_context_set_current(&context);
    const u8 result = menus_check(library);
    ui_context_destroy(&context);
    return result;
}
#endif

static u8 zig(const char* library) { return spins(library, true); }
//END The pages

static const struct {
    const char* page;
    u8 (*run)(const char* library);
} pages[] = {
    {"first-steps", first_steps}, {"first-steps-zig", first_steps}, {"first-component", first_component}, {"first-component-small", first_component_small}, {"start-update-stop", start_update_stop},
    {"input", input_page}, {"scenes", scenes}, {"physics", physics}, {"characters", characters}, {"sound", sound}, {"animation", animation_page}, 
#ifdef YUI_YWMAA
    {"menus", menus},
#endif
    {"systems", systems}, {"finding-mistakes", finding_mistakes}, {"zig", zig},
};
#define PAGE_COUNT (sizeof(pages) / sizeof(pages[0]))

int main(int count, char** arguments) {
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0}) || !yname_system_init()) return 1;
    JOB_SYSTEM_CONFIG jobs = {.frame_worker_count = 3, .io_worker_count = 1};
    u64 jobs_size = 0;
    if (!job_system_init(&jobs_size, 0, &jobs)) return 1;
    void* jobs_state = yallocate_aligned(jobs_size, 64, MEMORY_TAG_ENGINE);
    if (!job_system_init(&jobs_size, jobs_state, &jobs)) return 1;
    filesystem_create_parent_folders(FOLDER "/assets/scenes/x");
    if (!vfs_mount("res", FOLDER "/assets", false)) return 1;
    input = input_state_create();
#ifndef YPHYSICS_NONE
    plugin_builtin_register("physics_jolt", physics_jolt_create);
#endif
    input_state_set_current(input);
    input_process_focus_gained();

    u32 failed = !docs_reference_examples_run();
    if (failed) PRINT_ERROR("[FAILED]: the examples of the headers");
    b8 was_run[PAGE_COUNT] = {0};
    for (int i = 1; i < count; ++i) {
        const char* library = strchr(arguments[i], '=');
        u32 page = 0;
        while (library && page < PAGE_COUNT && (strlen(pages[page].page) != (size_t)(library - arguments[i]) || strncmp(pages[page].page, arguments[i], (size_t)(library - arguments[i])) != 0)) ++page;
        if (!library || page == PAGE_COUNT) {
            // A new page of the guide needs a test here.
            PRINT_ERROR("[FAILED]: there is no test for '%s'", arguments[i]);
            ++failed;
            continue;
        }
        was_run[page] = true;
        if (pages[page].run(library + 1)) continue;
        PRINT_ERROR("[FAILED]: docs/scripting/%s.md", pages[page].page);
        ++failed;
    }
    for (u32 i = 0; i < PAGE_COUNT; ++i) {
        if (was_run[i]) continue;
        PRINT_ERROR("[FAILED]: '%s' wasn't built", pages[i].page);
        ++failed;
    }
    if (!failed) PRINT_INFO("All examples of docs/scripting work.");
    input_state_set_current(0);
    input_state_destroy(input);
    vfs_unmount("res");
    job_system_shutdown(jobs_state);
    yfree(jobs_state);
    return failed ? 1 : 0;
}
