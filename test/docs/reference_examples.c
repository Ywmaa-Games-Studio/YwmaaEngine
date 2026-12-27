// The examples in the comments of the engine's headers, which are also in docs/scripting/reference. docs_tool looks for each of
// them here, line by line, so that all of them are compiled and run. What they leave out is around them.
#include "docs_tests.h"
#include "../src/expect.h"

#include <core/game_lib.h>
#include <core/game_run.h>
#include <core/plugin_schedule.h>
#include <core/yreflect.h>
#include <input/input.h>
#include <math/ymath.h>
#include <memory/yheap.h>
#include <renderer/camera.h>
#include <scene/scene_animation.h>
#include <scene/scene_audio.h>
#include <scene/scene_file.h>
#include <scene/scene_physics.h>
#include <scene/scene_tree.h>
#include <scene/yworld_jobs.h>
#include <string.h>

//START core/game_lib.h
static Quaternion turned(Quaternion rotation, f32 angle) {
    return Quaternion_multiply(rotation, Quaternion_from_axis_angle(Vector3_up(), angle, true));
}

typedef struct SPINNER {
    f32 speed;
} SPINNER;
YPROPERTY_STRUCT(SPINNER, ((SPINNER){.speed = 1.0f}), YPROPERTY_F32(SPINNER, speed, YPROP_ALL));

static COMPONENT_ID spinner;

static b8 types_register(struct YWORLD* world) {
    spinner = yworld_component_register(world, &COMPONENT_DESC_OF(SPINNER, .properties = YSTRUCT_OF(SPINNER)));
    return spinner != COMPONENT_ID_INVALID;
}

// Every frame, simple and one after the other.
static void update(GAME* game) {
    YQUERY query = yquery_begin(game->tree->world, &(YQUERY_DESC){.with = {spinner, game->tree->transform}});
    while (yquery_next(&query)) {
        const SPINNER* spinners = yquery_column(&query, spinner);
        TRANSFORM_COMP* places = yquery_column(&query, game->tree->transform);
        for (u32 i = 0; i < query.count; ++i) places[i].rotation = turned(places[i].rotation, spinners[i].speed * game->delta_time);
        yquery_tag_add(&query, game->tree->dirty);
    }
    if (input_is_key_just_pressed(KEY_ESCAPE)) game->quits = true;
}

// Named like the library.
GAME_LIB_EXPORT b8 my_game_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .types_register = types_register, .update = update};
    return true;
}

static void fixed_update(GAME* game) {
    u32 count;
    const PHYSICS_AREA_EVENT* events = scene_physics_area_events(game->physics, &count);
    for (u32 i = 0; i < count; ++i) {
        if (events[i].kind == PHYSICS_EVENT_ENTER) scene_physics_impulse_add(game->physics, events[i].body, (Vector3){0.0f, 5000.0f, 0.0f});
    }
}

static u32 turns;
static void spinners_turn(const PLUGIN_SCHEDULE_CONTEXT* context, void* user_data) {
    (void)context;
    (void)user_data;
    ++turns;
}

static b8 start(GAME* game) {
    return plugin_schedule_handle_is_valid(plugin_schedule_add(game->schedule, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "spinners_turn", .stage = STAGE_PRE_PHYSICS, .fn = spinners_turn,
        .reads = {spinner}, .writes = {game->tree->transform, game->tree->dirty}}));
}

static u8 game_runs(void) {
    GAME_LIB library;
    expect_to_be_true(my_game_create(&library));
    library.start = start;
    library.fixed_update = fixed_update;
    expect_to_be_true(docs_file_write("res://scenes/main.y_scene",
        "!version = 1\n\n[entity id=\"1\"]\nTransform = {}\nSPINNER = { speed = 2.0 }\n"));
    const f32 seconds = 0.25f;
    docs_key_press_later(KEY_ESCAPE, 3);
    // core/game_run.h, with a frame of input in between.
#define game_run_update(run, time) (docs_input_frame(), game_run_update(run, time), docs_input_frame_end())
    f32 angle = 0.0f;
    {
GAME_RUN run;
if (game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = "res://scenes/main.y_scene", .library = &library})) {
    while (!run.game.quits) game_run_update(&run, seconds);
    game_run_stop(&run);
}
    }
#undef game_run_update
    // Once more, to look inside.
    GAME_RUN run;
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = "res://scenes/main.y_scene", .library = &library}));
    game_run_update(&run, seconds);
    const TRANSFORM_COMP* place = yworld_get(run.game.tree->world, run.game.scene, run.game.tree->transform);
    angle = 2.0f * yacos(place->rotation.w);
    game_run_stop(&run);
    expect_float_to_be(0.5f, angle);
    expect_to_be_true(turns == 5);
    return true;
}
//END core/game_lib.h

//START core/yreflect.h
typedef enum TEAM { TEAM_RED, TEAM_BLUE } TEAM;

typedef struct TURRET {
    f32 range;
    TEAM team;             // An enum, or an integer with its values.
    char title[32];
    YLIST(Vector3, 8) targets;  // targets.items[i], targets.count
    u32 last_shot;         // Not in the table: neither in files nor in the Inspector.
} TURRET;
#define TURRET_DEFAULT ((TURRET){.range = 10.0f, .title = "Turret"})

static const YENUM_VALUE team_values[] = {YENUM("red", TEAM_RED), YENUM("blue", TEAM_BLUE)};
YPROPERTY_STRUCT(TURRET, TURRET_DEFAULT,
    YPROPERTY_F32(TURRET, range, YPROP_ALL, .min = 0.0, .max = 100.0),
    YPROPERTY_ENUM(TURRET, team, team_values, YPROP_ALL),
    YPROPERTY_STRING(TURRET, title, YPROP_ALL),
    YPROPERTY_LIST(TURRET, targets, YPROPERTY_VEC3(TURRET, targets.items[0], 0), YPROP_ALL));

typedef struct POSITION {
    f32 x;
} POSITION;
typedef struct VELOCITY {
    f32 x;
} VELOCITY;

static COMPONENT_ID moved_position, moved_velocity;
static void move_chunk(YQUERY_CHUNK* chunk, void* user_data) {
    POSITION* positions = yquery_chunk_column_write(chunk, moved_position);
    const VELOCITY* velocities = yquery_chunk_column_read(chunk, moved_velocity);
    for (u32 i = 0; i < chunk->count; ++i) positions[i].x += velocities[i].x * *(const f32*)user_data;
}

static u8 worlds_run(void) {
    YHEAP heap;
    expect_to_be_true(docs_heap_create(&heap));
    const f32 delta_time = 0.5f;
    f32 dt = 0.5f;
    const POSITION p = {1.0f};
YWORLD* world = yworld_create(&(YWORLD_CONFIG){.allocator = allocator_yheap(&heap, 0)});
COMPONENT_ID position = yworld_component_register(world, &COMPONENT_DESC_OF(POSITION));
COMPONENT_ID velocity = yworld_component_register(world, &COMPONENT_DESC_OF(VELOCITY));
ENTITY_HANDLE entity = yworld_spawn(world, (COMPONENT_VALUE[]){{position, &p}, {velocity, 0}}, 2);

YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {position, velocity}});
while (yquery_next(&query)) {
    POSITION* positions = yquery_column(&query, position);
    const VELOCITY* velocities = yquery_column(&query, velocity);
    for (u32 i = 0; i < query.count; ++i) positions[i].x += velocities[i].x * delta_time;
}
    // It had no speed.
    expect_float_to_be(1.0f, ((const POSITION*)yworld_get(world, entity, position))->x);

    moved_position = position;
    moved_velocity = velocity;
    yworld_add(world, entity, velocity, &(VELOCITY){4.0f});
yworld_query_parallel(world, &(YQUERY_PARALLEL_DESC){
    .query = {.with = {position, velocity}},
    .reads = {velocity},
    .writes = {position},
}, move_chunk, &dt);
    expect_float_to_be(3.0f, ((const POSITION*)yworld_get(world, entity, position))->x);

yworld_component_register(world, &COMPONENT_DESC_OF(TURRET, .properties = YSTRUCT_OF(TURRET)));
    const COMPONENT_ID turret = yworld_component_find(world, yname_hash("TURRET"));
    expect_to_be_true(yworld_add(world, entity, turret, 0));
    const TURRET* added = yworld_get(world, entity, turret);
    expect_to_be_true(added->range == 10.0f && added->team == TEAM_RED && strcmp(added->title, "Turret") == 0 && added->targets.count == 0);
    yworld_destroy(world);
    docs_heap_destroy(&heap);
    return true;
}
//END core/yreflect.h

//START scene/scene_tree.h
static u8 trees_run(void) {
    struct RENDER_SCENE* render_scene = 0;
    const ASSET_ID house_id = SCENE_BOX_MESH;
    {
SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = render_scene});
TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
place.position.z = -5.0f;
ENTITY_HANDLE house = yworld_spawn(tree->world, (COMPONENT_VALUE[]){
    {tree->transform, &place}, {tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = house_id}}}, 2);
ENTITY_HANDLE lamp = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->point_light, 0}}, 2);
scene_tree_parent_set(tree, lamp, house);

// Every frame, after the game's systems:
scene_tree_update(tree);
        expect_float_to_be(-5.0f, ((const WORLD_TRANSFORM_COMP*)yworld_get(tree->world, lamp, tree->world_transform))->matrix.data[14]);

        const ENTITY_HANDLE root = house;
        u32 count = 0;
for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity))
        ++count;
        expect_to_be_true(count == 2 && scene_file_save(tree, house, "res://scenes/house.y_scene", 0));
        scene_tree_destroy(tree);
    }
    SCENE_TREE* tree = scene_tree_create(0);
ENTITY_HANDLE house = scene_file_load(tree, "res://scenes/house.y_scene", ENTITY_HANDLE_INVALID);
    expect_to_be_true(entity_handle_is_valid(house));
scene_file_save(tree, house, "res://scenes/house.y_scene", 0);
    scene_tree_destroy(tree);
    return true;
}
//END scene/scene_tree.h

//START scene/scene_physics.h
static u8 physics_run(void) {
    SCENE_TREE* tree = scene_tree_create(0);
    const f32 delta_time = 0.05f;
SCENE_PHYSICS* physics = scene_physics_create(&(SCENE_PHYSICS_CONFIG){.tree = tree});

// Every frame, before scene_tree_update. It makes as many steps as the time needs, and what is drawn moves smoothly.
scene_physics_update(physics, delta_time);
scene_tree_update(tree);

// Or without frames, such as on a server, in a test or for learning: exactly one step.
scene_physics_step(physics);
    expect_should_be(4U, scene_physics_step_count(physics));
    scene_physics_destroy(physics);
    scene_tree_destroy(tree);
    return true;
}
//END scene/scene_physics.h

//START scene/scene_audio.h
static u8 audio_run(void) {
    SCENE_TREE* tree = scene_tree_create(0);
    Camera eye = camera_create();
    Camera* camera = &eye;
    const f32 delta_time = 0.05f;
    const ENTITY_HANDLE door = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->audio_source, 0}}, 2);
SCENE_AUDIO* audio = scene_audio_create(&(SCENE_AUDIO_CONFIG){.tree = tree, .camera = camera});

// Every frame, after scene_tree_update.
scene_audio_update(audio, delta_time);

// From the game's code, for an entity with an AudioSource:
scene_audio_play(audio, door);
    // It has no sound. docs/scripting/sound.md has some.
    expect_to_be_false(scene_audio_is_playing(audio, door));
    scene_audio_destroy(audio);
    scene_tree_destroy(tree);
    return true;
}
//END scene/scene_audio.h

//START scene/scene_animation.h
static u8 animation_run(void) {
    SCENE_TREE* tree = scene_tree_create(0);
    struct RENDER_SCENE* render_scene = 0;
    SCENE_AUDIO* audio = 0;
    const f32 delta_time = 0.05f;
    const ENTITY_HANDLE hero = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->mesh_instance, 0}, {tree->animator, 0}}, 3);
SCENE_ANIMATION* animation = scene_animation_create(&(SCENE_ANIMATION_CONFIG){.tree = tree, .render_scene = render_scene, .audio = audio});

// Every frame, after scene_tree_update and before scene_audio_update.
scene_animation_update(animation, delta_time);

// From the game's code, for an entity with an Animator and a MeshInstance:
scene_animation_play(animation, hero, "Walk", true, 0.2f);
    // It has no model. docs/scripting/animation.md has one.
    expect_to_be_false(scene_animation_is_playing(animation, hero, "Walk"));
    scene_animation_destroy(animation);
    scene_tree_destroy(tree);
    return true;
}
//END scene/scene_animation.h

//START systems/animation_clip.h
static u8 clips_run(void) {
    SKELETON_JOINT hand = {.name = "Hand", .parent = -1, .scale = {{{1, 1, 1}}}};
    const SKELETON* skeleton = &(SKELETON){.joint_count = 1, .joints = &hand};
ANIMATION_CLIP wave;
animation_clip_init(&wave, "Wave");
const Quaternion up = Quaternion_from_axis_angle(Vector3_create(0, 0, 1), 1.0f, true);
animation_clip_key_set(&wave, animation_joint_find(skeleton, "Hand"), ANIMATION_PATH_ROTATION, 0.5f, up.elements);
animation_clip_event_add(&wave, &(ANIMATION_EVENT){.time = 0.5f, .volume = 1.0f, .name = "hello"});
    JOINT_POSE pose;
    animation_clip_sample(skeleton, &wave, 0.5f, &pose);
    expect_float_to_be(up.z, pose.rotation.z);
    expect_to_be_true(wave.duration == 0.5f && wave.event_count == 1);
animation_clip_free(&wave);
    return true;
}
//END systems/animation_clip.h

u8 docs_reference_examples_run(void) {
    return physics_run() && audio_run() && animation_run() && clips_run() && game_runs() && worlds_run() && trees_run();
}
