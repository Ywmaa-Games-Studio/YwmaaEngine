#pragma once
// Brings what a scene tree has into its RENDER_SCENE. Only for scene_tree.c.

#include "scene_tree.h"

typedef struct SCENE_SYNC {
    struct RENDER_SCENE* render_scene;  // 0: nothing is drawn.
    struct Camera* camera;
    // What entities have in the RENDER_SCENE, as components so that it goes when they go. Not for files.
    COMPONENT_ID render_mesh_instance;
    COMPONENT_ID render_text;
    COMPONENT_ID render_point_light;
    COMPONENT_ID render_materials;  // A tag: its MeshMaterials were seen. Sparse, so that it is in no file.
    ENTITY_HANDLE sun;
    RENDER_LIGHT_HANDLE sun_light;
    ENTITY_HANDLE active_camera;
    ENTITY_HANDLE sky;
    ASSET_ID shown_sky;  // Also if it can't be shown, so that it isn't tried every frame.
    RENDER_SKYBOX_HANDLE skybox;
    u32 picture_effects;
    u64 shown_effects;  // A hash of the active PictureEffects in their order. 0: none.
} SCENE_SYNC;

// render_scene and camera are set. False without memory.
b8 scene_sync_create(SCENE_SYNC* sync, SCENE_TREE* tree);
// After the world is gone.
void scene_sync_destroy(SCENE_SYNC* sync);
// Between moving the entities and clearing the dirty tag.
void scene_sync_update(SCENE_SYNC* sync, SCENE_TREE* tree);
void scene_sync_material_preview(const SCENE_SYNC* sync, const SCENE_TREE* tree, ENTITY_HANDLE entity, yname slot, ASSET_ID material);
RENDER_INSTANCE_HANDLE scene_sync_instance_get(const SCENE_SYNC* sync, const SCENE_TREE* tree, ENTITY_HANDLE entity);
// Immediately updates an entity's render transform (mesh, text, point light) without touching dirty tags.
void scene_sync_entity_matrix_set(const SCENE_SYNC* sync, const SCENE_TREE* tree, ENTITY_HANDLE entity, const Matrice4* matrix);
// What an asset is loaded by. `user` and `use` are for messages: "A <user> can't use ... as its <use>". out_name has 256 bytes.
b8 scene_sync_asset_name_get(ASSET_ID id, u32 asset_type, const char* user, const char* use, const char* folder, char* out_name);
ENTITY_HANDLE scene_sync_entity_from_instance(const SCENE_SYNC* sync, const SCENE_TREE* tree, RENDER_INSTANCE_HANDLE instance);
