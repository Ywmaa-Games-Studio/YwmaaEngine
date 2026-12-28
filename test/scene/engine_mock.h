#pragma once
// A RENDER_SCENE that only remembers what it was told, and a few assets. For the scene tree's tests without the engine.

#include <core/uuid.h>
#include <renderer/render_scene.h>

#define MOCK_MAX_INSTANCES 200000
#define MOCK_MAX_LIGHTS 64

#define MOCK_MODEL ((ASSET_ID){1, 1})          // res://models/fox.glb
#define MOCK_MODEL_PART ((ASSET_ID){2, 1})     // A mesh in it.
#define MOCK_MATERIAL_2 ((ASSET_ID){3, 2})     // res://materials/gray.y_material
#define MOCK_MATERIAL ((ASSET_ID){3, 1})       // res://materials/fur.y_material
#define MOCK_SKY ((ASSET_ID){4, 1})            // res://skies/clouds.y_sky
#define MOCK_SKY_2 ((ASSET_ID){5, 1})          // res://skies/night.y_sky
#define MOCK_SCENE ((ASSET_ID){6, 1})          // In mock_scene_path, which a test has to write.
extern char mock_scene_path[64];  // Another one in each program, as several run these tests at once.

typedef struct MOCK_INSTANCE {
    u32 generation;
    b8 is_there;
    b8 is_hidden;
    char resource[32];
    char material[32];
    char slots[64];  // "<slot>=<material>;" of each.
    char name[32];
    Matrice4 matrix;
} MOCK_INSTANCE;

typedef struct MOCK_LIGHT {
    u32 generation;
    b8 is_there;
    RENDER_POINT_LIGHT_DESC desc;
} MOCK_LIGHT;

typedef struct RENDER_SCENE {
    b8 has_gpu;
    b8 is_loaded;
    b8 refuses;    // Nothing can be added.
    u64 calls;     // All that change something.
    u32 errors;    // Handles that weren't valid.
    u32 instance_count;
    u32 light_count;
    MOCK_INSTANCE* instances;
    u32 next_instance;
    MOCK_LIGHT lights[MOCK_MAX_LIGHTS];
    b8 has_sun;
    u32 sun_generation;
    Vector4 sun_color;
    Vector4 sun_direction;
    char sky[32];  // "": none.
    u32 sky_generation;
    f32 sky_brightness;
    char effects[128];  // "fur;gray;"
    u32 effects_generation;
} MOCK_RENDER_SCENE;

MOCK_RENDER_SCENE* mock_render_scene_create(b8 has_gpu);
void mock_render_scene_destroy(MOCK_RENDER_SCENE* scene);
// 0 if the handle isn't valid.
const MOCK_INSTANCE* mock_instance(const MOCK_RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle);
