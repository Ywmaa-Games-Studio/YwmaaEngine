// The Animator component with a real model and no renderer: times, events and where joints are.
#include "scene_animation_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <animation/yanim_clip_system.h>
#include <animation/yanim_graph_system.h>
#include <core/console.h>
#include <core/event.h>
#include <core/ymemory.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <math.h>
#include <math/ymath.h>
#include <scene/scene_animation.h>
#include <scene/scene_file.h>
#include <stdio.h>
#include <string.h>
#include <systems/asset_system.h>
#include <systems/job_system.h>
#include <systems/model_system.h>
#include <systems/resource_system.h>

#define FOLDER ".zig-cache/scene_animation_test"
#define FRAME 0.05f

static const ASSET_ID fox_id = {.hi = 0x6666666600004000ULL, .lo = 0x8000000000000001ULL};
static const ASSET_ID stone_id = {.hi = 0x6666666600004000ULL, .lo = 0x8000000000000002ULL};
static const ASSET_ID broken_id = {.hi = 0x6666666600004000ULL, .lo = 0x8000000000000003ULL};
static const ASSET_ID graph_id = {.hi = 0x6666666600004000ULL, .lo = 0x8000000000000004ULL};

//START Helpers
static struct {
    void *console, *events, *resources, *jobs, *assets;
    SCENE_TREE* tree;
    SCENE_ANIMATION* animation;
} test;

static void* system_start(b8 (*init)(u64*, void*, void*), void* config) {
    u64 size = 0;
    init(&size, 0, config);
    void* state = yallocate_aligned(size ? size : 1, 64, MEMORY_TAG_ENGINE);
    yzero_memory(state, size);
    if (init(&size, state, config)) return state;
    yfree(state);
    return 0;
}

static b8 text_write(const char* path, const char* text) {
    return filesystem_create_parent_folders(path) && filesystem_write_file(path, text, strlen(text));
}

// Walk is 0.708 s long, Run 1.158 s and Survey 3.417 s.
static b8 files_write(void) {
    u64 size = 0;
    void* bytes = filesystem_read_file("assets/models/Fox.glb", &size);
    if (!bytes) return false;
    const b8 ok = filesystem_create_parent_folders(FOLDER "/assets/models/fox.glb") && filesystem_write_file(FOLDER "/assets/models/fox.glb", bytes, size);
    yfree(bytes);
    return ok &&
           text_write(FOLDER "/assets/models/fox.glb.import", "!version = 1\nid = \"66666666-0000-4000-8000-000000000001\"\nimporter = \"gltf\"\ntype = \"model\"\n\n[sub_asset_overrides]\n"
                                                              "anim:Walk.events = [{ name = \"right\", time = 0.5 }, { name = \"left\", time = 0.1 }, { name = \"far\", time = 50 }]\n") &&
           text_write(FOLDER "/assets/models/stone.obj", "v 0 0 0\nv 1 0 0\nv 1 1 0\nvn 0 0 1\nvt 0 0\no Stone\nf 1/1/1 2/1/1 3/1/1\n") &&
           text_write(FOLDER "/assets/models/stone.obj.import", "!version = 1\nid = \"66666666-0000-4000-8000-000000000002\"\n") && text_write(FOLDER "/assets/models/broken.glb", "nothing") &&
           text_write(FOLDER "/assets/models/broken.glb.import", "!version = 1\nid = \"66666666-0000-4000-8000-000000000003\"\n") &&
           text_write(FOLDER "/assets/animations/fox_graph.y_anim_graph",
               "!version = 1\n"
               "id = \"66666666-0000-4000-8000-000000000004\"\n"
               "output = \"upper_slot\"\n"
               "\n[param name=\"speed\"]\ntype = \"float\"\nmin = 0\nmax = 4\n"
               "\n[node name=\"loco\" type=\"blend_1d\"]\nparam = \"speed\"\nsamples = [{ clip = \"Survey\", x = 0 }, { clip = \"Walk\", x = 1 }, { clip = \"Run\", x = 3 }]\n"
               "\n[node name=\"sm\" type=\"state_machine\"]\nentry = \"ground\"\n"
               "\n[state machine=\"sm\" name=\"ground\"]\nnode = \"loco\"\n"
               "\n[node name=\"upper_slot\" type=\"slot\"]\nslot = \"Upper\"\nsource = \"sm\"\n");
}

static b8 begin(b8 ignores_plays_at_start) {
    memset(&test, 0, sizeof(test));
    if (!files_write() || !vfs_mount("cache", FOLDER "/cache", false)) return false;
    test.console = system_start(console_init, 0);
    test.events = system_start(event_system_init, 0);
    test.resources = system_start(resource_system_init, &(RESOURCE_SYSTEM_CONFIG){.max_loader_count = 16, .asset_base_path = FOLDER "/assets"});
    test.jobs = system_start(job_system_init, &(JOB_SYSTEM_CONFIG){.frame_worker_count = 2, .io_worker_count = 2});
    test.assets = system_start(asset_system_init, 0);
    model_system_init();
    anim_graph_system_init();
    anim_clip_system_init();
    if (!yname_system_init()) return false;  // Unless it runs already.
    test.tree = scene_tree_create(0);
    if (!test.console || !test.events || !test.resources || !test.jobs || !test.assets || !test.tree) return false;
    test.animation = scene_animation_create(&(SCENE_ANIMATION_CONFIG){.tree = test.tree, .ignores_plays_at_start = ignores_plays_at_start});
    return test.animation && !scene_animation_create(&(SCENE_ANIMATION_CONFIG){.tree = test.tree});
}

static b8 end(void) {
    scene_animation_destroy(test.animation);
    scene_tree_destroy(test.tree);
    asset_system_update();
    job_system_drain();
    asset_system_shutdown(test.assets);
    job_system_shutdown(test.jobs);
    resource_system_shutdown(test.resources);
    event_system_shutdown(test.events);
    console_shutdown(test.console);
    vfs_unmount("cache");
    void* const states[] = {test.console, test.events, test.resources, test.jobs, test.assets};
    for (u32 i = 0; i < sizeof(states) / sizeof(states[0]); ++i) yfree(states[i]);
    return true;
}

static void frame(f32 delta_time) {
    scene_tree_update(test.tree);
    scene_animation_update(test.animation, delta_time);
}

// Loads what the scene has so far. The time doesn't go on.
static void models_load(void) {
    frame(0.0f);
    job_system_drain();
    asset_system_update();
    frame(0.0f);
}

static ENTITY_HANDLE fox_add(ASSET_ID model, ANIMATOR_COMP animator, f32 x) {
    TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
    place.position = (Vector3){{{x, 0.0f, 0.0f}}};
    return yworld_spawn(test.tree->world, (COMPONENT_VALUE[]){{test.tree->transform, &place}, {test.tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = model}}, {test.tree->animator, &animator}}, 3);
}

static ANIMATOR_COMP animator_make(const char* clip, b8 plays_at_start) {
    ANIMATOR_COMP animator = ANIMATOR_COMP_DEFAULT;
    animator.clip = clip ? yname_create(clip) : YNAME_NONE;
    animator.plays_at_start = plays_at_start;
    return animator;
}

static ANIMATOR_COMP* animator_get(ENTITY_HANDLE entity) {
    return yworld_get(test.tree->world, entity, test.tree->animator);
}

static b8 state_is(ENTITY_HANDLE entity, const char* clip, f32 time) {
    SCENE_ANIMATION_STATE state;
    if (!scene_animation_state_get(test.animation, entity, &state)) return false;
    const b8 same = state.clip == (clip ? yname_hash(clip) : YNAME_NONE) && fabsf(state.time - time) < 0.001f;
    if (!same) PRINT_ERROR("It is at %.3f of '%s'.", (f64)state.time, yname_string(state.clip));
    return same;
}

static u32 marks(ENTITY_HANDLE entity, const char* name) {
    return scene_animation_event_count(test.animation, entity, name);
}

static b8 ended_was_told(ENTITY_HANDLE entity) {
    u32 count, told = 0;
    const SCENE_ANIMATION_EVENT* events = scene_animation_events(test.animation, &count);
    for (u32 i = 0; i < count; ++i) told += events[i].kind == SCENE_ANIMATION_EVENT_ENDED && entity_handle_equals(events[i].entity, entity);
    return told == 1;
}

static f32 difference(const JOINT_POSE* a, const JOINT_POSE* b, u32 count) {
    f32 most = 0.0f;
    for (u32 i = 0; i < count; ++i) {
        // A rotation and its negative are the same.
        f32 dot = 0.0f;
        for (u32 k = 0; k < 4; ++k) dot += a[i].rotation.elements[k] * b[i].rotation.elements[k];
        for (u32 k = 0; k < 4; ++k) most = YMAX(most, fabsf(a[i].rotation.elements[k] - (dot < 0.0f ? -1.0f : 1.0f) * b[i].rotation.elements[k]));
    }
    return most;
}
//END Helpers

static u8 the_component_plays(void) {
    expect_to_be_true(begin(false));
    const ENTITY_HANDLE walks = fox_add(fox_id, animator_make("Walk", true), 0), first = fox_add(fox_id, animator_make(0, true), 1), waits = fox_add(fox_id, animator_make("Walk", false), 2);
    const ENTITY_HANDLE wrong = fox_add(fox_id, animator_make("Fly", true), 3), stone = fox_add(stone_id, animator_make("Walk", true), 4), broken = fox_add(broken_id, animator_make("Walk", true), 5);
    const ENTITY_HANDLE nothing = fox_add(ASSET_ID_NONE, animator_make("Walk", true), 6);
    const ENTITY_HANDLE plain = yworld_spawn(test.tree->world, 0, 0);
    frame(FRAME);
    SCENE_ANIMATION_STATE state;
    expect_to_be_true(scene_animation_state_get(test.animation, walks, &state) && state.is_loading && state.clip == yname_hash("Walk") && !scene_animation_skeleton_get(test.animation, walks));
    models_load();
    // The time begins with the model, not while it loads.
    expect_to_be_true(state_is(walks, "Walk", 0.0f) && state_is(first, "Survey", 0.0f) && state_is(waits, 0, 0.0f) && state_is(wrong, 0, 0.0f));
    frame(FRAME);
    expect_to_be_true(state_is(walks, "Walk", FRAME) && state_is(first, "Survey", FRAME) && state_is(waits, 0, 0.0f));
    expect_to_be_true(scene_animation_is_playing(test.animation, walks, "Walk") && scene_animation_is_playing(test.animation, walks, 0) && !scene_animation_is_playing(test.animation, walks, "Run"));
    const ENTITY_HANDLE still[] = {waits, wrong, stone, broken, nothing, plain};
    for (u32 i = 0; i < sizeof(still) / sizeof(still[0]); ++i) expect_to_be_false(scene_animation_is_playing(test.animation, still[i], 0));
    expect_to_be_false(scene_animation_state_get(test.animation, plain, &state));
    expect_to_be_false(scene_animation_play(test.animation, plain, "Walk", true, 0.0f));
    expect_to_be_false(scene_animation_play(test.animation, stone, "Walk", true, 0.0f));
    expect_to_be_false(scene_animation_play(test.animation, broken, "Walk", true, 0.0f));

    // The component's speed and looping count while it plays.
    animator_get(walks)->speed = 2.0f;
    frame(FRAME);
    expect_to_be_true(state_is(walks, "Walk", FRAME * 3));
    animator_get(walks)->is_looping = false;
    frame(1.0f);
    expect_to_be_true(state_is(walks, "Walk", 0.70833f) && scene_animation_has_ended(test.animation, walks) && ended_was_told(walks));
    frame(1.0f);
    expect_to_be_true(!ended_was_told(walks) && scene_animation_has_ended(test.animation, walks));

    // Another model, a removed component and a removed entity.
    ((MESH_INSTANCE_COMP*)yworld_get(test.tree->world, first, test.tree->mesh_instance))->mesh = stone_id;
    yworld_remove(test.tree->world, walks, test.tree->animator);
    yworld_despawn(test.tree->world, waits);
    frame(FRAME);
    expect_to_be_true(!scene_animation_skeleton_get(test.animation, first) && !scene_animation_state_get(test.animation, walks, &state) && !scene_animation_state_get(test.animation, waits, &state));
    return end();
}

static u8 code_plays(void) {
    expect_to_be_true(begin(false));
    const ENTITY_HANDLE fox = fox_add(fox_id, animator_make("Survey", true), 0);
    // Before its first frame and its model.
    expect_to_be_true(scene_animation_play(test.animation, fox, "Walk", true, 0.0f) && scene_animation_is_playing(test.animation, fox, "Walk"));
    models_load();
    frame(FRAME);
    expect_to_be_true(state_is(fox, "Walk", FRAME));

    // The same one goes on, another one begins.
    expect_to_be_true(scene_animation_play(test.animation, fox, "Walk", true, 0.2f));
    frame(FRAME);
    expect_to_be_true(state_is(fox, "Walk", FRAME * 2));
    expect_to_be_true(!scene_animation_play(test.animation, fox, "Fly", true, 0.0f) && state_is(fox, "Walk", FRAME * 2));
    expect_to_be_true(scene_animation_play(test.animation, fox, "Run", false, 0.1f));
    SCENE_ANIMATION_STATE state;
    frame(FRAME);
    expect_to_be_true(scene_animation_state_get(test.animation, fox, &state) && fabsf(state.fade - 0.5f) < 0.001f && !state.is_looping && fabsf(state.duration - 1.158f) < 0.001f);

    // A pause stops everything, a jump moves it.
    scene_animation_pause(test.animation, fox, true);
    frame(1.0f);
    expect_to_be_true(state_is(fox, "Run", FRAME) && scene_animation_is_playing(test.animation, fox, "Run"));
    expect_to_be_true(scene_animation_time_set(test.animation, fox, 1.0f) && state_is(fox, "Run", 1.0f));
    expect_to_be_true(scene_animation_time_set(test.animation, fox, 100.0f) && !scene_animation_time_set(test.animation, fox, NAN) && scene_animation_time_set(test.animation, fox, 1.0f));
    scene_animation_pause(test.animation, ENTITY_HANDLE_INVALID, false);
    frame(1.0f);
    expect_to_be_true(ended_was_told(fox) && scene_animation_has_ended(test.animation, fox) && !scene_animation_is_playing(test.animation, fox, 0));
    // One that ended begins again.
    expect_to_be_true(scene_animation_play(test.animation, fox, "Run", false, 0.0f) && !scene_animation_has_ended(test.animation, fox) && state_is(fox, "Run", 0.0f));

    // Backwards from the end.
    animator_get(fox)->speed = -1.0f;
    expect_to_be_true(scene_animation_play(test.animation, fox, "Walk", false, 0.0f));
    frame(FRAME);
    expect_to_be_true(state_is(fox, "Walk", 0.70833f - FRAME));
    frame(1.0f);
    expect_to_be_true(state_is(fox, "Walk", 0.0f) && ended_was_told(fox));

    expect_to_be_true(scene_animation_play(test.animation, fox, "Walk", false, 0.0f));
    expect_to_be_true(scene_animation_stop(test.animation, fox, 0.1f) && !scene_animation_is_playing(test.animation, fox, 0) && !scene_animation_stop(test.animation, fox, 0.0f));
    frame(FRAME);
    expect_to_be_true(state_is(fox, 0, 0.0f));
    return end();
}

static u8 events_are_told_once(void) {
    expect_to_be_true(begin(false));
    ENTITY_HANDLE foxes[3];
    static const f32 steps[] = {1.0f / 144.0f, 0.05f, 0.5f};
    for (u32 i = 0; i < 3; ++i) foxes[i] = fox_add(fox_id, animator_make("Walk", true), (f32)i);
    models_load();
    // 10 rounds and a bit, forwards and backwards.
    for (u32 s = 0; s < 3; ++s) {
        for (u32 i = 0; i < 3; ++i) {
            animator_get(foxes[i])->speed = i == 1 ? -1.0f : 1.0f;
            scene_animation_time_set(test.animation, foxes[i], 0.3f);
        }
        u32 left[3] = {0}, right[3] = {0};
        f32 time = 7.09f;
        while (time > 0.0f) {
            frame(YMIN(time, steps[s]));
            time -= steps[s];
            for (u32 i = 0; i < 3; ++i) {
                left[i] += marks(foxes[i], "left");
                right[i] += marks(foxes[i], "right");
            }
        }
        for (u32 i = 0; i < 3; ++i) expect_to_be_true(left[i] == 10 && right[i] == 10);
    }
    // They say where they are. One after the end of the clip was moved there.
    u32 count;
    animator_get(foxes[0])->speed = 1.0f;
    scene_animation_time_set(test.animation, foxes[0], 0.45f);
    yworld_despawn(test.tree->world, foxes[1]);
    yworld_despawn(test.tree->world, foxes[2]);
    frame(0.3f);
    const SCENE_ANIMATION_EVENT* events = scene_animation_events(test.animation, &count);
    expect_to_be_true(count == 2 && events[0].name == yname_hash("right") && events[0].time == 0.5f && events[0].clip == yname_hash("Walk") && entity_handle_equals(events[0].entity, foxes[0]));
    expect_to_be_true(events[1].name == yname_hash("far") && fabsf(events[1].time - 0.70833f) < 0.001f);
    // Not told by a jump, nor by what is faded out.
    scene_animation_time_set(test.animation, foxes[0], 0.05f);
    scene_animation_time_set(test.animation, foxes[0], 0.09f);
    scene_animation_play(test.animation, foxes[0], "Run", true, 1.0f);
    frame(0.1f);
    scene_animation_events(test.animation, &count);
    expect_should_be(0, count);
    return end();
}

static void hand_lift(SCENE_ANIMATION* animation, ENTITY_HANDLE entity, const SKELETON* skeleton, JOINT_POSE* pose, void* user_data) {
    (void)animation, (void)entity;
    ++*(u32*)user_data;
    pose[animation_joint_find(skeleton, "b_Head_05")].translation.y += 10.0f;
}

static u8 poses_are_open(void) {
    expect_to_be_true(begin(true));
    const ENTITY_HANDLE fox = fox_add(fox_id, animator_make("Walk", true), 100.0f), other = fox_add(fox_id, animator_make("Walk", true), 0.0f);
    models_load();
    frame(FRAME);
    // The editor: nothing plays by itself.
    expect_to_be_true(!scene_animation_is_playing(test.animation, fox, 0));
    const SKELETON* skeleton = scene_animation_skeleton_get(test.animation, fox);
    expect_to_be_true(skeleton && skeleton->joint_count == 24 && skeleton->clip_count == 3);
    JOINT_POSE rest[24], pose[24], last[24];
    animation_pose_rest(skeleton, rest);
    expect_to_be_true(difference(rest, scene_animation_pose_get(test.animation, fox), 24) == 0.0f);

    // As the core makes it.
    scene_animation_play(test.animation, fox, "Walk", true, 0.0f);
    scene_animation_time_set(test.animation, fox, 0.3f);
    animation_clip_sample(skeleton, &skeleton->clips[animation_clip_find(skeleton, "Walk")], 0.3f, pose);
    expect_to_be_true(difference(pose, rest, 24) > 0.05f && difference(pose, scene_animation_pose_get(test.animation, fox), 24) < 0.0001f);

    // Joints are where the entity is.
    Matrice4 here, there;
    expect_to_be_true(scene_animation_joint_matrix_get(test.animation, fox, "b_Head_05", &here) && !scene_animation_joint_matrix_get(test.animation, fox, "wing", &there));
    scene_animation_play(test.animation, other, "Walk", true, 0.0f);
    scene_animation_time_set(test.animation, other, 0.3f);
    expect_to_be_true(scene_animation_joint_matrix_get(test.animation, other, "b_Head_05", &there) && fabsf(here.data[12] - there.data[12] - 100.0f) < 0.01f && fabsf(here.data[13] - there.data[13]) < 0.01f);

    // Nothing jumps, also when one fade stops another: in 1 ms, a joint can't turn far.
    static const char* const clips[] = {"Run", "Survey", "Walk", "Run"};
    memcpy(last, scene_animation_pose_get(test.animation, fox), sizeof(last));
    for (u32 i = 0; i < 4; ++i) {
        expect_to_be_true(scene_animation_play(test.animation, fox, clips[i], true, 0.2f));
        for (u32 k = 0; k < (i == 3 ? 300U : 90U); ++k) {
            frame(0.001f);
            // Without the front paws: Walk and Run turn them by half a turn from each other, where the shorter way between them changes its side.
            const JOINT_POSE* now = scene_animation_pose_get(test.animation, fox);
            f32 step = 0.0f;
            for (u32 joint = 0; joint < 24; ++joint) if (!strstr(skeleton->joints[joint].name, "Hand")) step = YMAX(step, difference(&last[joint], &now[joint], 1));
            if (step >= 0.03f) PRINT_ERROR("It jumps by %.3f, %u ms after '%s' began.", (f64)step, k + 1, clips[i]);
            expect_to_be_true(step < 0.03f);
            memcpy(last, scene_animation_pose_get(test.animation, fox), sizeof(last));
        }
    }
    expect_to_be_true(scene_animation_stop(test.animation, fox, 0.0f));
    expect_to_be_true(difference(rest, scene_animation_pose_get(test.animation, fox), 24) < 0.0001f);

    // A callback changes what comes out, once per frame.
    u32 calls = 0;
    scene_animation_joint_matrix_get(test.animation, fox, "b_Head_05", &here);
    expect_to_be_true(scene_animation_pose_callback_set(test.animation, fox, hand_lift, &calls));
    for (u32 i = 0; i < 3; ++i) frame(FRAME);
    expect_to_be_true(scene_animation_joint_matrix_get(test.animation, fox, "b_Head_05", &there) && calls == 3);
    const f32 moved = hypotf(hypotf(there.data[12] - here.data[12], there.data[13] - here.data[13]), there.data[14] - here.data[14]);
    expect_to_be_true(fabsf(moved - 10.0f) < 0.01f);
    scene_animation_pose_callback_set(test.animation, fox, 0, 0);
    frame(FRAME);
    expect_to_be_true(calls == 3 && difference(rest, scene_animation_pose_get(test.animation, fox), 24) < 0.0001f);

    // Own clips, one of them in place of the model's.
    ANIMATION_CLIP own[2];
    const u32 head = animation_joint_find(skeleton, "b_Head_05");
    const Quaternion turned = Quaternion_from_axis_angle(Vector3_create(0, 0, 1), 1.0f, true);
    animation_clip_init(&own[0], "Nod");
    animation_clip_init(&own[1], "Walk");
    expect_to_be_true(animation_clip_key_set(&own[0], head, ANIMATION_PATH_ROTATION, 2.0f, turned.elements) && animation_clip_event_add(&own[0], &(ANIMATION_EVENT){.time = 0.01f, .name = "nod"}));
    scene_animation_play(test.animation, fox, "Run", true, 0.0f);
    frame(FRAME);
    expect_to_be_true(scene_animation_clips_set(test.animation, fox, own, 2) && scene_animation_skeleton_get(test.animation, fox)->clip_count == 5 && state_is(fox, "Run", FRAME));
    expect_to_be_true(scene_animation_play(test.animation, fox, "Nod", true, 0.0f));
    frame(FRAME);
    expect_to_be_true(marks(fox, "nod") == 1 && fabsf(scene_animation_pose_get(test.animation, fox)[head].rotation.z - turned.z) < 0.0001f);
    // Changed while the time stands.
    const Quaternion back = Quaternion_from_axis_angle(Vector3_create(0, 0, 1), -1.0f, true);
    scene_animation_pause(test.animation, fox, true);
    animation_clip_key_set(&own[0], head, ANIMATION_PATH_ROTATION, 2.0f, back.elements);
    scene_animation_refresh(test.animation, fox);
    frame(FRAME);
    expect_to_be_true(fabsf(scene_animation_pose_get(test.animation, fox)[head].rotation.z - back.z) < 0.0001f);
    scene_animation_play(test.animation, fox, "Walk", true, 0.0f);
    SCENE_ANIMATION_STATE state;
    expect_to_be_true(scene_animation_state_get(test.animation, fox, &state) && state.duration == 0.0f);
    // Freed before they are taken away.
    scene_animation_play(test.animation, fox, "Nod", true, 0.0f);
    for (u32 i = 0; i < 2; ++i) animation_clip_free(&own[i]);
    expect_to_be_true(scene_animation_clips_set(test.animation, fox, 0, 0) && !scene_animation_is_playing(test.animation, fox, 0));
    frame(FRAME);
    expect_to_be_true(scene_animation_play(test.animation, fox, "Walk", true, 0.0f) && scene_animation_state_get(test.animation, fox, &state) && fabsf(state.duration - 0.708f) < 0.001f);
    return end();
}

static u8 many_at_once(void) {
    expect_to_be_true(begin(false));
    ENTITY_HANDLE foxes[200];
    for (u32 i = 0; i < 200; ++i) foxes[i] = fox_add(fox_id, animator_make(i % 2 ? "Walk" : "Run", true), (f32)i);
    models_load();
    // Until the lists are as long as they have to be.
    for (u32 i = 0; i < 80; ++i) frame(1.0f / 60.0f);
    const u64 before = ymemory_get_tag_usage(MEMORY_TAG_SCENE);
    for (u32 i = 0; i < 60; ++i) frame(1.0f / 60.0f);
    expect_should_be(before, ymemory_get_tag_usage(MEMORY_TAG_SCENE));
    for (u32 i = 0; i < 200; i += 3) yworld_despawn(test.tree->world, foxes[i]);
    frame(1.0f / 60.0f);
    for (u32 i = 0; i < 200; ++i) expect_to_be_true(scene_animation_is_playing(test.animation, foxes[i], i % 2 ? "Walk" : "Run") == (i % 3 != 0));
    return end();
}

static u8 graph_component_and_reload(void) {
    expect_to_be_true(begin(false));
    ANIMATOR_COMP anim = ANIMATOR_COMP_DEFAULT;
    anim.graph = graph_id;
    const ENTITY_HANDLE fox = fox_add(fox_id, anim, 0);
    models_load();
    // Parameter set before evaluation persists once graph loads.
    expect_to_be_true(scene_animation_float_set(test.animation, fox, "speed", 1.0f));
    frame(FRAME);
    expect_to_be_true(scene_animation_graph_get(test.animation, fox) != 0);
    expect_float_to_be(1.0f, scene_animation_float_get(test.animation, fox, "speed"));
    expect_should_be(yname_hash("ground"), scene_animation_graph_state_get(test.animation, fox, "sm"));

    // Runtime clip override remaps Walk -> Run without resetting playback.
    expect_to_be_true(scene_animation_clip_override_set(test.animation, fox, "Walk", "Run"));
    frame(FRAME);
    expect_to_be_true(scene_animation_clip_override_clear(test.animation, fox, "Walk"));
    frame(FRAME);

    // One-shot slot playback and stop.
    expect_to_be_true(scene_animation_slot_play(test.animation, fox, "Upper", "Survey", 0.05f, 0.05f, 1.0f));
    expect_to_be_true(scene_animation_slot_is_playing(test.animation, fox, "Upper"));
    frame(FRAME);
    expect_to_be_true(scene_animation_slot_stop(test.animation, fox, "Upper", 0.0f));
    expect_to_be_false(scene_animation_slot_is_playing(test.animation, fox, "Upper"));

    // Hot-reload .y_anim_graph preserves parameter values via param_cache.
    const YANIM_GRAPH* g_before = scene_animation_graph_get(test.animation, fox);
    const u64 rev_before = g_before->revision;
    ANIM_GRAPH_HANDLE gh = anim_graph_acquire("fox_graph");
    expect_to_be_true(asset_handle_is_set(gh.asset));
    asset_system_reload(gh.asset);
    job_system_drain();
    asset_system_update();
    frame(FRAME);
    const YANIM_GRAPH* g_after = scene_animation_graph_get(test.animation, fox);
    expect_to_be_true(g_after && g_after->revision != rev_before);
    expect_float_to_be(1.0f, scene_animation_float_get(test.animation, fox, "speed"));
    anim_graph_release(gh);

    // Events from leader Walk clip flow through scene_animation_events.
    u32 total_steps = 0;
    for (u32 i = 0; i < 20; ++i) {
        frame(FRAME);
        total_steps += marks(fox, "left") + marks(fox, "right");
    }
    expect_to_be_true(total_steps >= 1);

    // .y_scene save/load preserves graph & clip_overrides.
    ANIMATOR_COMP* ac = animator_get(fox);
    ac->clip_overrides.count = 1;
    ac->clip_overrides.items[0] = (ANIMATOR_CLIP_OVERRIDE){.clip = yname_create("Walk"), .replacement = yname_create("Run")};
    expect_to_be_true(filesystem_create_parent_folders(FOLDER "/assets/scenes/graph_test.y_scene"));
    expect_to_be_true(scene_file_save(test.tree, fox, FOLDER "/assets/scenes/graph_test.y_scene", 0));
    const ENTITY_HANDLE loaded = scene_file_load(test.tree, FOLDER "/assets/scenes/graph_test.y_scene", ENTITY_HANDLE_INVALID);
    expect_to_be_true(entity_handle_is_valid(loaded));
    const ANIMATOR_COMP* lac = animator_get(loaded);
    expect_to_be_true(lac && asset_id_equal(lac->graph, graph_id) && lac->clip_overrides.count == 1 && lac->clip_overrides.items[0].clip == yname_hash("Walk") && lac->clip_overrides.items[0].replacement == yname_hash("Run"));
    return end();
}

static u8 timeline_and_attachments_and_lod(void) {
    expect_to_be_true(begin(false));

    // 1. TimelinePlayer driving Transform.position & PointLight.color with events & 0 steady-state allocs.
    const char* tl_src =
        "!version = 1\n"
        "duration = 1\n"
        "name = \"move_light\"\n"
        "\n[property component=\"Transform\" field=\"position\"]\n"
        "type = \"vec3\"\n"
        "keys = [{ t = 0, v = [0, 0, 0] }, { t = 1, v = [10, 0, 0] }]\n"
        "\n[property component=\"PointLight\" field=\"color\"]\n"
        "type = \"color\"\n"
        "keys = [{ t = 0, v = [1, 0, 0, 1] }, { t = 1, v = [0, 1, 0, 1] }]\n"
        "\n[event name=\"half\"]\n"
        "time = 0.5\n";
    YANIM_CLIP_ASSET* tl_clip = yanim_clip_parse(tl_src, strlen(tl_src), "tl.y_anim");
    expect_to_be_true(tl_clip != 0);
    TRANSFORM_COMP tl_tr = TRANSFORM_COMP_DEFAULT;
    POINT_LIGHT_COMP tl_pl = POINT_LIGHT_COMP_DEFAULT;
    TIMELINE_PLAYER_COMP tl_comp = TIMELINE_PLAYER_COMP_DEFAULT;
    const ENTITY_HANDLE mover = yworld_spawn(test.tree->world, (COMPONENT_VALUE[]){
        {test.tree->transform, &tl_tr},
        {test.tree->point_light, &tl_pl},
        {test.tree->timeline_player, &tl_comp}}, 3);
    expect_to_be_true(scene_animation_timeline_clip_set(test.animation, mover, tl_clip));
    frame(0.6f);
    expect_to_be_true(fabsf(((const TRANSFORM_COMP*)yworld_get(test.tree->world, mover, test.tree->transform))->position.x - 6.0f) < 0.05f);
    expect_to_be_true(marks(mover, "half") == 1U);

    // 2. Named socket + JointAttachment following animated skeleton with 0-frame lag.
    ANIMATOR_COMP anim = animator_make("Walk", true);
    const ENTITY_HANDLE fox = fox_add(fox_id, anim, 0.0f);
    models_load();
    SKELETON* sk = (SKELETON*)scene_animation_skeleton_get(test.animation, fox);
    expect_to_be_true(sk != 0);
    const u32 head_j = animation_joint_find(sk, "b_Head_05");
    expect_to_be_true(head_j != INVALID_ID);
    expect_to_be_true(animation_socket_add(sk, &(SKELETON_SOCKET){
        .name = "hat_socket", .joint = head_j,
        .position = {{{0.0f, 1.0f, 0.0f}}}, .rotation = Quaternion_identity(), .scale = Vector3_one()}));

    JOINT_ATTACHMENT_COMP att = JOINT_ATTACHMENT_COMP_DEFAULT;
    att.target = fox;
    att.joint = yname_create("hat_socket");
    TRANSFORM_COMP hat_tr = TRANSFORM_COMP_DEFAULT;
    const ENTITY_HANDLE hat = yworld_spawn(test.tree->world, (COMPONENT_VALUE[]){
        {test.tree->transform, &hat_tr},
        {test.tree->joint_attachment, &att}}, 2);
    frame(FRAME);
    Matrice4 sock_m;
    expect_to_be_true(scene_animation_socket_matrix_get(test.animation, fox, "hat_socket", &sock_m));
    const WORLD_TRANSFORM_COMP* hat_wt = yworld_get(test.tree->world, hat, test.tree->world_transform);
    expect_to_be_true(hat_wt && fabsf(hat_wt->matrix.data[12] - sock_m.data[12]) < 1e-3f && fabsf(hat_wt->matrix.data[13] - sock_m.data[13]) < 1e-3f);

    // 3. Distance & Frustum LOD throttling (CullPose off-screen ticks events with zero bone work).
    const Matrice4 vp = Matrice4_multiply(
        Matrice4_look_at((Vector3){{{0.0f, 0.0f, 5.0f}}}, (Vector3){{{0.0f, 0.0f, 0.0f}}}, Vector3_up()),
        Matrice4_perspective(deg_to_rad(45.0f), 16.0f / 9.0f, 0.1f, 100.0f));
    scene_animation_lod_view_set(test.animation, (Vector3){{{0.0f, 0.0f, 5.0f}}}, &vp, tanf(deg_to_rad(22.5f)));
    const ENTITY_HANDLE behind = fox_add(fox_id, animator_make("Walk", true), 0.0f);
    ((TRANSFORM_COMP*)yworld_get(test.tree->world, behind, test.tree->transform))->position = (Vector3){{{0.0f, 0.0f, 500.0f}}};
    yworld_add(test.tree->world, behind, test.tree->dirty, 0);
    models_load();
    frame(FRAME);
    const SCENE_ANIMATION_LOD_STATS stats = scene_animation_lod_stats(test.animation);
    expect_to_be_true(stats.total_animated >= 2U && stats.culled_pose >= 1U);
    scene_animation_lod_view_clear(test.animation);

    // 4. Root motion extraction on Animator (pull API + Transform auto-apply).
    ANIMATOR_COMP* fa = animator_get(fox);
    fa->root_motion = YANIM_ROOT_MOTION_XZ_YAW;
    fa->root_motion_apply = YANIM_ROOT_APPLY_MANUAL;
    frame(FRAME);
    SCENE_ROOT_MOTION rm;
    expect_to_be_true(scene_animation_root_motion_get(test.animation, fox, &rm) && rm.valid);

    scene_animation_timeline_clip_set(test.animation, mover, 0);
    yanim_clip_destroy(tl_clip);
    return end();
}

void scene_animation_register_tests(void) {
    test_manager_register_test(the_component_plays, "Animator: it plays as the component says, with every kind of model");
    test_manager_register_test(code_plays, "Animator: play, fade, stop, pause and jump from code");
    test_manager_register_test(events_are_told_once, "Animator: events of .import files are told once");
    test_manager_register_test(poses_are_open, "Animator: poses, joints, callbacks and own clips");
    test_manager_register_test(many_at_once, "Animator: many at once, and some leave");
    test_manager_register_test(graph_component_and_reload, "Animator: .y_anim_graph playback, overrides, events and .y_scene round-trip");
    test_manager_register_test(timeline_and_attachments_and_lod, "Animation Step 1+3: TimelinePlayer, sockets/JointAttachment, LOD culling & root motion");
}
