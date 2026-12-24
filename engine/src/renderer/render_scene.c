#include "render_scene.h"

#include "core/frame_data.h"
#include "core/identifier.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "data_structures/darray.h"
#include "math/transform.h"
#include "math/ymath.h"
#include "memory/linear_allocator.h"
#include "renderer/camera.h"
#include "renderer/render_objects.h"
#include "renderer/renderer_frontend.h"
#include "renderer/renderer_types.inl"
#include "resources/mesh.h"
#include "resources/resource_types.h"
#include "resources/skybox.h"
#include "ui/ui_host.h"
#include "systems/geometry_system.h"
#include "systems/job_system.h"
#include "systems/light_system.h"
#include "systems/material_system.h"
#include "systems/render_view_system.h"
#include "systems/resource_system.h"

#define RENDER_SCENE_MAX_INSTANCES 4096
#define RENDER_SCENE_MAX_POINT_LIGHTS 16
#define RENDER_SCENE_MAX_UI_QUADS 64
#define RENDER_SCENE_NAME_MAX_LENGTH 256
#define RENDER_SCENE_MAX_ACTIVE_GPU_SCENES 16

static struct RENDER_SCENE* active_gpu_scenes[RENDER_SCENE_MAX_ACTIVE_GPU_SCENES];

static void register_active_gpu_scene(struct RENDER_SCENE* scene) {
    for (u32 i = 0; i < RENDER_SCENE_MAX_ACTIVE_GPU_SCENES; ++i) {
        if (!active_gpu_scenes[i]) {
            active_gpu_scenes[i] = scene;
            return;
        }
    }
    PRINT_WARNING("render_scene: active GPU scene registry full (%u).", RENDER_SCENE_MAX_ACTIVE_GPU_SCENES);
}

static void unregister_active_gpu_scene(struct RENDER_SCENE* scene) {
    for (u32 i = 0; i < RENDER_SCENE_MAX_ACTIVE_GPU_SCENES; ++i) {
        if (active_gpu_scenes[i] == scene) {
            active_gpu_scenes[i] = 0;
            return;
        }
    }
}

typedef struct RENDER_SCENE_INSTANCE_SLOT {
    u32 generation;
    b8 active;
    b8 visible;
    b8 gpu_loaded;
    u32 unique_id;
    char name[RENDER_SCENE_NAME_MAX_LENGTH];
    char resource_name[RENDER_SCENE_NAME_MAX_LENGTH];
    char parent_name[RENDER_SCENE_NAME_MAX_LENGTH];
    char material_override[MATERIAL_NAME_MAX_LENGTH];
    char applied_material_override[MATERIAL_NAME_MAX_LENGTH];
    Transform transform;
    Mesh gpu_mesh;
    // This instance's range in the scene's object list.
    u32 first_object;
    u32 object_count;
    b8 moved;
} RENDER_SCENE_INSTANCE_SLOT;

typedef struct RENDER_SCENE_SKYBOX_SLOT {
    u32 generation;
    b8 active;
    b8 gpu_loaded;
    char name[RENDER_SCENE_NAME_MAX_LENGTH];
    char cubemap_name[TEXTURE_NAME_MAX_LENGTH];
    Skybox* gpu_skybox;
} RENDER_SCENE_SKYBOX_SLOT;

typedef struct RENDER_SCENE_DIR_LIGHT_SLOT {
    u32 generation;
    b8 active;
    b8 gpu_registered;
    char name[RENDER_SCENE_NAME_MAX_LENGTH];
    DIRECTIONAL_LIGHT_DATA data;
    DIRECTIONAL_LIGHT gpu_light;
} RENDER_SCENE_DIR_LIGHT_SLOT;

typedef struct RENDER_SCENE_POINT_LIGHT_SLOT {
    u32 generation;
    b8 active;
    b8 gpu_registered;
    char name[RENDER_SCENE_NAME_MAX_LENGTH];
    RENDER_POINT_LIGHT_DESC desc;
    POINT_LIGHT gpu_light;
} RENDER_SCENE_POINT_LIGHT_SLOT;

typedef struct RENDER_SCENE_UI_QUAD_SLOT {
    u32 generation;
    b8 active;
    b8 gpu_loaded;
    u32 unique_id;
    char name[GEOMETRY_NAME_MAX_LENGTH];
    char material_name[MATERIAL_NAME_MAX_LENGTH];
    f32 width;
    f32 height;
    Transform transform;
    Mesh gpu_mesh;
} RENDER_SCENE_UI_QUAD_SLOT;

typedef struct RENDER_SCENE {
    b8 attach_gpu;
    b8 world_loaded;
    b8 deferred_world_unload;
    RENDER_SCENE_SKYBOX_SLOT skybox;
    RENDER_SCENE_DIR_LIGHT_SLOT dir_light;
    RENDER_SCENE_INSTANCE_SLOT* instances;
    RENDER_SCENE_POINT_LIGHT_SLOT* point_lights;
    RENDER_SCENE_UI_QUAD_SLOT* ui_quads;

    //START World objects, kept between frames and only touched when something changes
    RENDER_OBJECT_LIST objects;
    SCENE_ANALYSIS analysis;
    b8 objects_dirty;       // objects were added, removed or hidden
    b8 materials_dirty;     // a material was replaced
    u64 resources_revision; // renderer_resources_revision_get() when the list was filled
    u32* moved_instances;   // slot indices
    u32 moved_count;
    u32* parented_instances;  // slot indices. Their parent can move without telling us, so these are checked every frame
    u32 parented_count;
    //END World objects
} RENDER_SCENE;

static u32 bump_generation(u32 gen) {
    gen++;
    if (gen == 0) {
        gen = 1;
    }
    return gen;
}

static RENDER_SCENE_INSTANCE_SLOT* instance_slot_get(RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle) {
    if (!scene || !render_instance_handle_is_valid(handle) || handle.index >= RENDER_SCENE_MAX_INSTANCES) {
        return 0;
    }
    RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[handle.index];
    if (!slot->active || slot->generation != handle.generation) {
        return 0;
    }
    return slot;
}

static const RENDER_SCENE_INSTANCE_SLOT* instance_slot_get_const(const RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle) {
    if (!scene || !render_instance_handle_is_valid(handle) || handle.index >= RENDER_SCENE_MAX_INSTANCES) {
        return 0;
    }
    const RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[handle.index];
    if (!slot->active || slot->generation != handle.generation) {
        return 0;
    }
    return slot;
}

static RENDER_SCENE_POINT_LIGHT_SLOT* point_light_slot_get(RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle) {
    if (!scene || !render_light_handle_is_valid(handle) || handle.index >= RENDER_SCENE_MAX_POINT_LIGHTS) {
        return 0;
    }
    RENDER_SCENE_POINT_LIGHT_SLOT* slot = &scene->point_lights[handle.index];
    if (!slot->active || slot->generation != handle.generation) {
        return 0;
    }
    return slot;
}

static const RENDER_SCENE_POINT_LIGHT_SLOT* point_light_slot_get_const(const RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle) {
    if (!scene || !render_light_handle_is_valid(handle) || handle.index >= RENDER_SCENE_MAX_POINT_LIGHTS) {
        return 0;
    }
    const RENDER_SCENE_POINT_LIGHT_SLOT* slot = &scene->point_lights[handle.index];
    if (!slot->active || slot->generation != handle.generation) {
        return 0;
    }
    return slot;
}

static RENDER_SCENE_UI_QUAD_SLOT* ui_quad_slot_get(RENDER_SCENE* scene, RENDER_UI_QUAD_HANDLE handle) {
    if (!scene || !render_ui_quad_handle_is_valid(handle) || handle.index >= RENDER_SCENE_MAX_UI_QUADS) {
        return 0;
    }
    RENDER_SCENE_UI_QUAD_SLOT* slot = &scene->ui_quads[handle.index];
    if (!slot->active || slot->generation != handle.generation) {
        return 0;
    }
    return slot;
}

static void instance_apply_material_override_gpu(RENDER_SCENE_INSTANCE_SLOT* slot) {
    if (!slot->gpu_loaded || !slot->gpu_mesh.geometries || slot->gpu_mesh.geometry_count == 0) {
        return;
    }
    GEOMETRY* g = slot->gpu_mesh.geometries[0];
    if (!g) {
        return;
    }
    if (slot->material_override[0] == 0) {
        if (slot->applied_material_override[0] != 0) {
            material_system_release(slot->applied_material_override);
            slot->applied_material_override[0] = 0;
        }
        return;
    }
    if (strings_equal(slot->material_override, slot->applied_material_override)) {
        return;
    }
    MATERIAL* new_mat = material_system_acquire(slot->material_override);
    if (!new_mat) {
        PRINT_WARNING("render_scene: material '%s' not found; using default material.", slot->material_override);
        new_mat = material_system_get_default();
    }
    g->material = new_mat;
    if (slot->applied_material_override[0] != 0) {
        material_system_release(slot->applied_material_override);
    }
    string_ncopy(slot->applied_material_override, slot->material_override, MATERIAL_NAME_MAX_LENGTH);
}

static void instance_gpu_release(RENDER_SCENE_INSTANCE_SLOT* slot) {
    if (!slot->gpu_loaded) {
        return;
    }
    // Mesh and texture jobs write into what is freed here.
    job_system_drain();
    if (slot->applied_material_override[0] != 0) {
        material_system_release(slot->applied_material_override);
        slot->applied_material_override[0] = 0;
    }
    // Save owned string pointers before mesh_unload zeroes the Mesh struct.
    char* m_name = slot->gpu_mesh.name;
    char* cfg_name = slot->gpu_mesh.config.name;
    char* cfg_res = slot->gpu_mesh.config.resource_name;
    char* cfg_parent = slot->gpu_mesh.config.parent_name;
    mesh_unload(&slot->gpu_mesh);
    if (m_name) {
        yfree(m_name);
    }
    if (cfg_name) {
        yfree(cfg_name);
    }
    if (cfg_res) {
        yfree(cfg_res);
    }
    if (cfg_parent) {
        yfree(cfg_parent);
    }
    slot->gpu_mesh.generation = INVALID_ID_U8;
    slot->gpu_loaded = false;
}

static b8 instance_gpu_hydrate(RENDER_SCENE_INSTANCE_SLOT* slot) {
    if (slot->gpu_loaded) {
        return true;
    }
    MESH_CONFIG cfg = {0};
    cfg.name = string_duplicate(slot->name);
    GEOMETRY_CONFIG box;
    if (strings_equal(slot->resource_name, RENDER_SCENE_BOX_RESOURCE_NAME)) {
        box = geometry_system_generate_cube_config(1.0f, 1.0f, 1.0f, 1.0f, 1.0f, slot->name, "cobblestone");
        cfg.geometry_count = 1;
        cfg.g_configs = &box;
    } else {
        cfg.resource_name = string_duplicate(slot->resource_name);
    }
    if (slot->parent_name[0] != 0) {
        cfg.parent_name = string_duplicate(slot->parent_name);
    }
    if (!mesh_create(cfg, &slot->gpu_mesh)) {
        PRINT_ERROR("render_scene: failed to create GPU mesh for instance '%s'.", slot->name);
        yfree(cfg.name);
        if (cfg.resource_name) {
            yfree(cfg.resource_name);
        }
        if (cfg.parent_name) {
            yfree(cfg.parent_name);
        }
        return false;
    }
    slot->gpu_mesh.transform = slot->transform;
    if (!mesh_init(&slot->gpu_mesh)) {
        PRINT_ERROR("render_scene: failed to init GPU mesh for instance '%s'.", slot->name);
        instance_gpu_release(slot);
        return false;
    }
    if (!mesh_load(&slot->gpu_mesh)) {
        PRINT_ERROR("render_scene: failed to load GPU mesh for instance '%s'.", slot->name);
        instance_gpu_release(slot);
        return false;
    }
    // Everything in it is on the GPU now.
    slot->gpu_mesh.config.g_configs = 0;
    // Preserve stable CPU picking ID across GPU rebuilds.
    slot->gpu_mesh.unique_id = slot->unique_id;
    slot->gpu_loaded = true;
    return true;
}

static void skybox_gpu_release(RENDER_SCENE_SKYBOX_SLOT* slot) {
    if (!slot->gpu_loaded) {
        return;
    }
    if (slot->gpu_skybox) {
        skybox_destroy(slot->gpu_skybox);
        yfree(slot->gpu_skybox);
        slot->gpu_skybox = 0;
    }
    slot->gpu_loaded = false;
}

static b8 skybox_gpu_hydrate(RENDER_SCENE_SKYBOX_SLOT* slot) {
    if (slot->gpu_loaded || !slot->active) {
        return true;
    }
    SKYBOX_CONFIG sb_config = {0};
    sb_config.cubemap_name = slot->cubemap_name;
    slot->gpu_skybox = yallocate_aligned(sizeof(Skybox), 8, MEMORY_TAG_SCENE);
    yzero_memory(slot->gpu_skybox, sizeof(Skybox));
    if (!skybox_create(sb_config, slot->gpu_skybox)) {
        PRINT_WARNING("render_scene: failed to create skybox '%s'.", slot->name);
        yfree(slot->gpu_skybox);
        slot->gpu_skybox = 0;
        return false;
    }
    if (!skybox_init(slot->gpu_skybox)) {
        PRINT_ERROR("render_scene: failed to init skybox '%s'.", slot->name);
        skybox_destroy(slot->gpu_skybox);
        yfree(slot->gpu_skybox);
        slot->gpu_skybox = 0;
        return false;
    }
    if (!skybox_load(slot->gpu_skybox)) {
        PRINT_ERROR("render_scene: failed to load skybox '%s'.", slot->name);
        skybox_destroy(slot->gpu_skybox);
        yfree(slot->gpu_skybox);
        slot->gpu_skybox = 0;
        return false;
    }
    slot->gpu_loaded = true;
    return true;
}

static void dir_light_gpu_release(RENDER_SCENE_DIR_LIGHT_SLOT* slot) {
    if (!slot->gpu_registered) {
        return;
    }
    light_system_directional_remove(&slot->gpu_light);
    slot->gpu_registered = false;
}

static b8 dir_light_gpu_hydrate(RENDER_SCENE_DIR_LIGHT_SLOT* slot) {
    if (slot->gpu_registered || !slot->active) {
        return true;
    }
    slot->gpu_light.name = slot->name;
    slot->gpu_light.data = slot->data;
    if (!light_system_directional_add(&slot->gpu_light)) {
        PRINT_WARNING("render_scene: failed to register directional light '%s'.", slot->name);
        return false;
    }
    slot->gpu_registered = true;
    return true;
}

static void point_light_sync_gpu_data(RENDER_SCENE_POINT_LIGHT_SLOT* slot) {
    slot->gpu_light.name = slot->name;
    slot->gpu_light.data.color = slot->desc.color;
    slot->gpu_light.data.position = slot->desc.position;
    slot->gpu_light.data.constant_f = slot->desc.constant_f;
    slot->gpu_light.data.linear = slot->desc.linear;
    slot->gpu_light.data.quadratic = slot->desc.quadratic;
    slot->gpu_light.data.padding = 0.0f;
}

static void point_light_gpu_release(RENDER_SCENE_POINT_LIGHT_SLOT* slot) {
    if (!slot->gpu_registered) {
        return;
    }
    light_system_point_remove(&slot->gpu_light);
    slot->gpu_registered = false;
}

static b8 point_light_gpu_hydrate(RENDER_SCENE_POINT_LIGHT_SLOT* slot) {
    if (slot->gpu_registered || !slot->active) {
        return true;
    }
    point_light_sync_gpu_data(slot);
    if (!light_system_point_add(&slot->gpu_light)) {
        PRINT_WARNING("render_scene: failed to register point light '%s'.", slot->name);
        return false;
    }
    slot->gpu_registered = true;
    return true;
}

static void ui_quad_gpu_release(RENDER_SCENE_UI_QUAD_SLOT* slot) {
    if (!slot->gpu_loaded) {
        return;
    }
    if (slot->gpu_mesh.geometries) {
        for (u32 i = 0; i < slot->gpu_mesh.geometry_count; ++i) {
            if (slot->gpu_mesh.geometries[i]) {
                geometry_system_release(slot->gpu_mesh.geometries[i]);
            }
        }
        yfree(slot->gpu_mesh.geometries);
    }
    yzero_memory(&slot->gpu_mesh, sizeof(Mesh));
    slot->gpu_mesh.generation = INVALID_ID_U8;
    slot->gpu_loaded = false;
}

static b8 ui_quad_gpu_hydrate(RENDER_SCENE_UI_QUAD_SLOT* slot) {
    if (slot->gpu_loaded || !slot->active) {
        return true;
    }
    GEOMETRY_CONFIG ui_config;
    yzero_memory(&ui_config, sizeof(GEOMETRY_CONFIG));
    ui_config.vertex_size = sizeof(Vertex2D);
    ui_config.vertex_count = 4;
    ui_config.index_size = sizeof(u32);
    ui_config.index_count = 6;
    string_ncopy(ui_config.material_name, slot->material_name, MATERIAL_NAME_MAX_LENGTH);
    string_ncopy(ui_config.name, slot->name, GEOMETRY_NAME_MAX_LENGTH);

    const f32 w = slot->width;
    const f32 h = slot->height;
    Vertex2D uiverts[4];
    uiverts[0].position.x = 0.0f;
    uiverts[0].position.y = 0.0f;
    uiverts[0].texcoord.x = 0.0f;
    uiverts[0].texcoord.y = 0.0f;

    uiverts[1].position.x = w;
    uiverts[1].position.y = h;
    uiverts[1].texcoord.x = 1.0f;
    uiverts[1].texcoord.y = 1.0f;

    uiverts[2].position.x = 0.0f;
    uiverts[2].position.y = h;
    uiverts[2].texcoord.x = 0.0f;
    uiverts[2].texcoord.y = 1.0f;

    uiverts[3].position.x = w;
    uiverts[3].position.y = 0.0f;
    uiverts[3].texcoord.x = 1.0f;
    uiverts[3].texcoord.y = 0.0f;
    ui_config.vertices = uiverts;

    u32 uiindices[6] = {2, 1, 0, 3, 0, 1};
    ui_config.indices = uiindices;

    yzero_memory(&slot->gpu_mesh, sizeof(Mesh));
    slot->gpu_mesh.unique_id = slot->unique_id;
    slot->gpu_mesh.geometry_count = 1;
    slot->gpu_mesh.geometries = yallocate_aligned(sizeof(GEOMETRY*), 8, MEMORY_TAG_ARRAY);
    slot->gpu_mesh.geometries[0] = geometry_system_acquire_from_config(ui_config, true);
    slot->gpu_mesh.transform = slot->transform;
    slot->gpu_mesh.generation = 0;
    slot->gpu_loaded = true;
    return true;
}

static void scene_link_instance_parents(RENDER_SCENE* scene) {
    scene->objects_dirty = true;
    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[i];
        if (!slot->active || slot->parent_name[0] == 0) {
            continue;
        }
        RENDER_INSTANCE_HANDLE parent_h = render_scene_instance_find(scene, slot->parent_name);
        if (render_instance_handle_is_valid(parent_h)) {
            transform_parent_set(&slot->transform, &scene->instances[parent_h.index].transform);
        } else {
            PRINT_WARNING("render_scene: instance '%s' references missing parent '%s'.", slot->name, slot->parent_name);
        }
    }
}

//START Lifecycle
struct RENDER_SCENE* render_scene_create(b8 attach_gpu) {
    RENDER_SCENE* scene = yallocate_aligned(sizeof(RENDER_SCENE), 8, MEMORY_TAG_SCENE);
    yzero_memory(scene, sizeof(RENDER_SCENE));
    scene->attach_gpu = attach_gpu;
    scene->world_loaded = false;
    scene->deferred_world_unload = false;
    scene->skybox.generation = 1;
    scene->dir_light.generation = 1;

    scene->instances = yallocate_aligned(sizeof(RENDER_SCENE_INSTANCE_SLOT) * RENDER_SCENE_MAX_INSTANCES, 8, MEMORY_TAG_SCENE);
    yzero_memory(scene->instances, sizeof(RENDER_SCENE_INSTANCE_SLOT) * RENDER_SCENE_MAX_INSTANCES);
    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        scene->instances[i].generation = 1;
        scene->instances[i].gpu_mesh.generation = INVALID_ID_U8;
    }

    scene->moved_instances = yallocate_aligned(sizeof(u32) * RENDER_SCENE_MAX_INSTANCES, 8, MEMORY_TAG_SCENE);
    scene->parented_instances = yallocate_aligned(sizeof(u32) * RENDER_SCENE_MAX_INSTANCES, 8, MEMORY_TAG_SCENE);
    scene->objects_dirty = true;

    scene->point_lights = yallocate_aligned(sizeof(RENDER_SCENE_POINT_LIGHT_SLOT) * RENDER_SCENE_MAX_POINT_LIGHTS, 8, MEMORY_TAG_SCENE);
    yzero_memory(scene->point_lights, sizeof(RENDER_SCENE_POINT_LIGHT_SLOT) * RENDER_SCENE_MAX_POINT_LIGHTS);
    for (u32 i = 0; i < RENDER_SCENE_MAX_POINT_LIGHTS; ++i) {
        scene->point_lights[i].generation = 1;
    }

    scene->ui_quads = yallocate_aligned(sizeof(RENDER_SCENE_UI_QUAD_SLOT) * RENDER_SCENE_MAX_UI_QUADS, 8, MEMORY_TAG_SCENE);
    yzero_memory(scene->ui_quads, sizeof(RENDER_SCENE_UI_QUAD_SLOT) * RENDER_SCENE_MAX_UI_QUADS);
    for (u32 i = 0; i < RENDER_SCENE_MAX_UI_QUADS; ++i) {
        scene->ui_quads[i].generation = 1;
        scene->ui_quads[i].gpu_mesh.generation = INVALID_ID_U8;
    }

    if (attach_gpu) {
        register_active_gpu_scene(scene);
    }

    return scene;
}

void render_scene_destroy(struct RENDER_SCENE* scene) {
    if (!scene) {
        return;
    }
    if (scene->attach_gpu) {
        unregister_active_gpu_scene(scene);
    }
    render_scene_gpu_release(scene);
    render_object_list_destroy(&scene->objects);
    yfree(scene->moved_instances);
    yfree(scene->parented_instances);
    if (scene->instances) {
        yfree(scene->instances);
        scene->instances = 0;
    }
    if (scene->point_lights) {
        yfree(scene->point_lights);
        scene->point_lights = 0;
    }
    if (scene->ui_quads) {
        yfree(scene->ui_quads);
        scene->ui_quads = 0;
    }
    yfree(scene);
}

void render_scene_update(struct RENDER_SCENE* scene) {
    if (!scene) {
        return;
    }
    // Unloading has to wait for loading to finish. Doing it here, over several frames, keeps the app responsive.
    if (scene->deferred_world_unload && job_system_is_idle()) {
        scene->deferred_world_unload = false;
        render_scene_unload_world(scene);
    }
}

b8 render_scene_load_from_resource(struct RENDER_SCENE* scene, const char* resource_name) {
    if (!scene || !resource_name) {
        return false;
    }
    if (scene->world_loaded) {
        render_scene_unload_world(scene);
    }

    RESOURCE scene_res;
    yzero_memory(&scene_res, sizeof(RESOURCE));
    if (!resource_system_load(resource_name, RESOURCE_TYPE_SIMPLE_SCENE, 0, &scene_res)) {
        PRINT_ERROR("render_scene_load_from_resource: failed to load scene '%s'.", resource_name);
        return false;
    }

    SIMPLE_SCENE_CONFIG* cfg = (SIMPLE_SCENE_CONFIG*)scene_res.data;
    if (!cfg) {
        resource_system_unload(&scene_res);
        return false;
    }

    if (cfg->skybox_config.name && cfg->skybox_config.cubemap_name) {
        render_scene_skybox_set(scene, cfg->skybox_config.name, cfg->skybox_config.cubemap_name);
    }

    if (cfg->directional_light_config.name) {
        render_scene_directional_light_set(
            scene,
            cfg->directional_light_config.name,
            cfg->directional_light_config.color,
            cfg->directional_light_config.direction);
    }

    if (cfg->point_lights) {
        u32 pl_count = darray_length(cfg->point_lights);
        for (u32 i = 0; i < pl_count; ++i) {
            RENDER_POINT_LIGHT_DESC desc = {0};
            desc.color = cfg->point_lights[i].color;
            desc.position = cfg->point_lights[i].position;
            desc.constant_f = cfg->point_lights[i].constant_f;
            desc.linear = cfg->point_lights[i].linear;
            desc.quadratic = cfg->point_lights[i].quadratic;
            render_scene_point_light_add(scene, cfg->point_lights[i].name, desc);
        }
    }

    if (cfg->meshes) {
        u32 mesh_count = darray_length(cfg->meshes);
        for (u32 i = 0; i < mesh_count; ++i) {
            if (!cfg->meshes[i].name || !cfg->meshes[i].resource_name) {
                PRINT_WARNING("render_scene: invalid mesh config; name and resource_name required.");
                continue;
            }
            render_scene_instance_add(
                scene,
                cfg->meshes[i].name,
                cfg->meshes[i].resource_name,
                cfg->meshes[i].parent_name,
                cfg->meshes[i].transform);
        }
        scene_link_instance_parents(scene);
    }

    resource_system_unload(&scene_res);
    scene->world_loaded = true;
    scene->deferred_world_unload = false;
    return true;
}

void render_scene_unload_world(struct RENDER_SCENE* scene) {
    if (!scene) {
        return;
    }
    render_scene_skybox_clear(scene);

    if (scene->dir_light.active) {
        dir_light_gpu_release(&scene->dir_light);
        scene->dir_light.active = false;
        scene->dir_light.name[0] = 0;
        scene->dir_light.generation = bump_generation(scene->dir_light.generation);
    }

    for (u32 i = 0; i < RENDER_SCENE_MAX_POINT_LIGHTS; ++i) {
        RENDER_SCENE_POINT_LIGHT_SLOT* slot = &scene->point_lights[i];
        if (slot->active) {
            point_light_gpu_release(slot);
            slot->active = false;
            slot->name[0] = 0;
            slot->generation = bump_generation(slot->generation);
        }
    }

    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[i];
        if (slot->active) {
            instance_gpu_release(slot);
            slot->active = false;
            slot->visible = false;
            slot->name[0] = 0;
            slot->resource_name[0] = 0;
            slot->parent_name[0] = 0;
            slot->material_override[0] = 0;
            slot->applied_material_override[0] = 0;
            slot->generation = bump_generation(slot->generation);
        }
    }

    scene->world_loaded = false;
    scene->deferred_world_unload = false;
    scene->objects_dirty = true;
}

void render_scene_unload_world_deferred(struct RENDER_SCENE* scene) {
    if (!scene) {
        return;
    }
    scene->deferred_world_unload = true;
}

b8 render_scene_is_world_loaded(const struct RENDER_SCENE* scene) {
    return scene ? scene->world_loaded : false;
}
//END Lifecycle

//START World instances
RENDER_INSTANCE_HANDLE render_scene_instance_add(
    struct RENDER_SCENE* scene,
    const char* name,
    const char* resource_name,
    const char* parent_name,
    Transform transform) {
    if (!scene || !name || !resource_name) {
        return RENDER_INSTANCE_HANDLE_INVALID;
    }

    u32 idx = RENDER_SCENE_MAX_INSTANCES;
    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        if (!scene->instances[i].active) {
            idx = i;
            break;
        }
    }
    if (idx == RENDER_SCENE_MAX_INSTANCES) {
        PRINT_ERROR("render_scene_instance_add: max instance capacity (%u) reached.", RENDER_SCENE_MAX_INSTANCES);
        return RENDER_INSTANCE_HANDLE_INVALID;
    }

    RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[idx];
    scene->objects_dirty = true;
    slot->active = true;
    slot->visible = true;
    slot->gpu_loaded = false;
    slot->unique_id = identifier_aquire_new_id(slot);
    string_ncopy(slot->name, name, RENDER_SCENE_NAME_MAX_LENGTH);
    string_ncopy(slot->resource_name, resource_name, RENDER_SCENE_NAME_MAX_LENGTH);
    if (parent_name && parent_name[0] != 0) {
        string_ncopy(slot->parent_name, parent_name, RENDER_SCENE_NAME_MAX_LENGTH);
    } else {
        slot->parent_name[0] = 0;
    }
    slot->material_override[0] = 0;
    slot->applied_material_override[0] = 0;
    slot->transform = transform;
    yzero_memory(&slot->gpu_mesh, sizeof(Mesh));
    slot->gpu_mesh.generation = INVALID_ID_U8;

    if (scene->attach_gpu) {
        if (!instance_gpu_hydrate(slot)) {
            slot->active = false;
            slot->visible = false;
            slot->generation = bump_generation(slot->generation);
            return RENDER_INSTANCE_HANDLE_INVALID;
        }
    }

    RENDER_INSTANCE_HANDLE handle = {idx, slot->generation};
    return handle;
}

b8 render_scene_instance_remove(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle) {
    RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    scene->objects_dirty = true;
    instance_gpu_release(slot);
    slot->active = false;
    slot->visible = false;
    slot->name[0] = 0;
    slot->resource_name[0] = 0;
    slot->parent_name[0] = 0;
    slot->material_override[0] = 0;
    slot->applied_material_override[0] = 0;
    slot->generation = bump_generation(slot->generation);
    return true;
}

b8 render_scene_instance_transform_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, Transform transform) {
    RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    if (slot->transform.parent != transform.parent) {
        scene->objects_dirty = true;
    }
    slot->transform = transform;
    if (slot->gpu_loaded) {
        slot->gpu_mesh.transform = transform;
    }
    if (!slot->moved) {
        slot->moved = true;
        scene->moved_instances[scene->moved_count++] = handle.index;
    }
    return true;
}

b8 render_scene_instance_transform_get(const struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, Transform* out_transform) {
    const RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get_const(scene, handle);
    if (!slot || !out_transform) {
        return false;
    }
    *out_transform = slot->transform;
    return true;
}

b8 render_scene_instance_visible_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, b8 visible) {
    RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    if (slot->visible != visible) {
        slot->visible = visible;
        scene->objects_dirty = true;
    }
    return true;
}

b8 render_scene_instance_material_override_set(struct RENDER_SCENE* scene, RENDER_INSTANCE_HANDLE handle, const char* material_name) {
    RENDER_SCENE_INSTANCE_SLOT* slot = instance_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    if (material_name && material_name[0] != 0) {
        string_ncopy(slot->material_override, material_name, MATERIAL_NAME_MAX_LENGTH);
    } else {
        slot->material_override[0] = 0;
    }
    scene->materials_dirty = true;
    if (scene->attach_gpu && slot->gpu_loaded) {
        instance_apply_material_override_gpu(slot);
    }
    return true;
}

RENDER_INSTANCE_HANDLE render_scene_instance_find(const struct RENDER_SCENE* scene, const char* name) {
    if (!scene || !name) {
        return RENDER_INSTANCE_HANDLE_INVALID;
    }
    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        if (scene->instances[i].active && strings_nequal(scene->instances[i].name, name, RENDER_SCENE_NAME_MAX_LENGTH)) {
            RENDER_INSTANCE_HANDLE h = {i, scene->instances[i].generation};
            return h;
        }
    }
    return RENDER_INSTANCE_HANDLE_INVALID;
}

RENDER_INSTANCE_HANDLE render_scene_instance_first(const struct RENDER_SCENE* scene) {
    if (!scene) {
        return RENDER_INSTANCE_HANDLE_INVALID;
    }
    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        if (scene->instances[i].active) {
            RENDER_INSTANCE_HANDLE h = {i, scene->instances[i].generation};
            return h;
        }
    }
    return RENDER_INSTANCE_HANDLE_INVALID;
}
//END World instances

//START Skybox
RENDER_SKYBOX_HANDLE render_scene_skybox_set(struct RENDER_SCENE* scene, const char* name, const char* cubemap_name) {
    if (!scene || !cubemap_name) {
        return RENDER_SKYBOX_HANDLE_INVALID;
    }
    skybox_gpu_release(&scene->skybox);
    scene->skybox.active = true;
    scene->skybox.generation = bump_generation(scene->skybox.generation);
    string_ncopy(scene->skybox.name, name ? name : "skybox", RENDER_SCENE_NAME_MAX_LENGTH);
    string_ncopy(scene->skybox.cubemap_name, cubemap_name, TEXTURE_NAME_MAX_LENGTH);

    if (scene->attach_gpu) {
        if (!skybox_gpu_hydrate(&scene->skybox)) {
            scene->skybox.active = false;
            return RENDER_SKYBOX_HANDLE_INVALID;
        }
    }

    RENDER_SKYBOX_HANDLE h = {0, scene->skybox.generation};
    return h;
}

void render_scene_skybox_clear(struct RENDER_SCENE* scene) {
    if (!scene) {
        return;
    }
    skybox_gpu_release(&scene->skybox);
    scene->skybox.active = false;
    scene->skybox.name[0] = 0;
    scene->skybox.cubemap_name[0] = 0;
    scene->skybox.generation = bump_generation(scene->skybox.generation);
}
//END Skybox

//START Lights
RENDER_LIGHT_HANDLE render_scene_directional_light_set(struct RENDER_SCENE* scene, const char* name, Vector4 color, Vector4 direction) {
    if (!scene) {
        return RENDER_LIGHT_HANDLE_INVALID;
    }
    dir_light_gpu_release(&scene->dir_light);
    scene->dir_light.active = true;
    scene->dir_light.generation = bump_generation(scene->dir_light.generation);
    string_ncopy(scene->dir_light.name, name ? name : "dir_light", RENDER_SCENE_NAME_MAX_LENGTH);
    scene->dir_light.data.color = color;
    scene->dir_light.data.direction = direction;

    if (scene->attach_gpu) {
        dir_light_gpu_hydrate(&scene->dir_light);
    }

    RENDER_LIGHT_HANDLE h = {0, scene->dir_light.generation};
    return h;
}

b8 render_scene_directional_light_direction_set(struct RENDER_SCENE* scene, Vector4 direction) {
    if (!scene || !scene->dir_light.active) {
        return false;
    }
    scene->dir_light.data.direction = direction;
    scene->dir_light.gpu_light.data.direction = direction;
    return true;
}

b8 render_scene_directional_light_color_set(struct RENDER_SCENE* scene, Vector4 color) {
    if (!scene || !scene->dir_light.active) {
        return false;
    }
    scene->dir_light.data.color = color;
    scene->dir_light.gpu_light.data.color = color;
    return true;
}

RENDER_LIGHT_HANDLE render_scene_point_light_add(struct RENDER_SCENE* scene, const char* name, RENDER_POINT_LIGHT_DESC desc) {
    if (!scene || !name) {
        return RENDER_LIGHT_HANDLE_INVALID;
    }
    u32 idx = RENDER_SCENE_MAX_POINT_LIGHTS;
    for (u32 i = 0; i < RENDER_SCENE_MAX_POINT_LIGHTS; ++i) {
        if (!scene->point_lights[i].active) {
            idx = i;
            break;
        }
    }
    if (idx == RENDER_SCENE_MAX_POINT_LIGHTS) {
        PRINT_ERROR("render_scene_point_light_add: max point light capacity (%u) reached.", RENDER_SCENE_MAX_POINT_LIGHTS);
        return RENDER_LIGHT_HANDLE_INVALID;
    }

    RENDER_SCENE_POINT_LIGHT_SLOT* slot = &scene->point_lights[idx];
    slot->active = true;
    slot->gpu_registered = false;
    string_ncopy(slot->name, name, RENDER_SCENE_NAME_MAX_LENGTH);
    slot->desc = desc;
    point_light_sync_gpu_data(slot);

    if (scene->attach_gpu) {
        point_light_gpu_hydrate(slot);
    }

    RENDER_LIGHT_HANDLE h = {idx, slot->generation};
    return h;
}

b8 render_scene_point_light_update(struct RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle, RENDER_POINT_LIGHT_DESC desc) {
    RENDER_SCENE_POINT_LIGHT_SLOT* slot = point_light_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    slot->desc = desc;
    point_light_sync_gpu_data(slot);
    return true;
}

b8 render_scene_point_light_get(const struct RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle, RENDER_POINT_LIGHT_DESC* out_desc) {
    const RENDER_SCENE_POINT_LIGHT_SLOT* slot = point_light_slot_get_const(scene, handle);
    if (!slot || !out_desc) {
        return false;
    }
    *out_desc = slot->desc;
    return true;
}

b8 render_scene_point_light_remove(struct RENDER_SCENE* scene, RENDER_LIGHT_HANDLE handle) {
    RENDER_SCENE_POINT_LIGHT_SLOT* slot = point_light_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    point_light_gpu_release(slot);
    slot->active = false;
    slot->name[0] = 0;
    slot->generation = bump_generation(slot->generation);
    return true;
}

RENDER_LIGHT_HANDLE render_scene_point_light_find(const struct RENDER_SCENE* scene, const char* name) {
    if (!scene || !name) {
        return RENDER_LIGHT_HANDLE_INVALID;
    }
    for (u32 i = 0; i < RENDER_SCENE_MAX_POINT_LIGHTS; ++i) {
        if (scene->point_lights[i].active && strings_nequal(scene->point_lights[i].name, name, RENDER_SCENE_NAME_MAX_LENGTH)) {
            RENDER_LIGHT_HANDLE h = {i, scene->point_lights[i].generation};
            return h;
        }
    }
    return RENDER_LIGHT_HANDLE_INVALID;
}
//END Lights

//START UI quads
RENDER_UI_QUAD_HANDLE render_scene_ui_quad_add(
    struct RENDER_SCENE* scene,
    const char* name,
    const char* material_name,
    f32 width,
    f32 height,
    Transform transform) {
    if (!scene || !name || !material_name) {
        return RENDER_UI_QUAD_HANDLE_INVALID;
    }
    u32 idx = RENDER_SCENE_MAX_UI_QUADS;
    for (u32 i = 0; i < RENDER_SCENE_MAX_UI_QUADS; ++i) {
        if (!scene->ui_quads[i].active) {
            idx = i;
            break;
        }
    }
    if (idx == RENDER_SCENE_MAX_UI_QUADS) {
        PRINT_ERROR("render_scene_ui_quad_add: max UI quad capacity (%u) reached.", RENDER_SCENE_MAX_UI_QUADS);
        return RENDER_UI_QUAD_HANDLE_INVALID;
    }

    RENDER_SCENE_UI_QUAD_SLOT* slot = &scene->ui_quads[idx];
    slot->active = true;
    slot->gpu_loaded = false;
    slot->unique_id = identifier_aquire_new_id(slot);
    string_ncopy(slot->name, name, GEOMETRY_NAME_MAX_LENGTH);
    string_ncopy(slot->material_name, material_name, MATERIAL_NAME_MAX_LENGTH);
    slot->width = width;
    slot->height = height;
    slot->transform = transform;
    yzero_memory(&slot->gpu_mesh, sizeof(Mesh));
    slot->gpu_mesh.generation = INVALID_ID_U8;

    if (scene->attach_gpu) {
        if (!ui_quad_gpu_hydrate(slot)) {
            slot->active = false;
            slot->generation = bump_generation(slot->generation);
            return RENDER_UI_QUAD_HANDLE_INVALID;
        }
    }

    RENDER_UI_QUAD_HANDLE h = {idx, slot->generation};
    return h;
}

b8 render_scene_ui_quad_transform_set(struct RENDER_SCENE* scene, RENDER_UI_QUAD_HANDLE handle, Transform transform) {
    RENDER_SCENE_UI_QUAD_SLOT* slot = ui_quad_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    slot->transform = transform;
    if (slot->gpu_loaded) {
        slot->gpu_mesh.transform = transform;
    }
    return true;
}

b8 render_scene_ui_quad_remove(struct RENDER_SCENE* scene, RENDER_UI_QUAD_HANDLE handle) {
    RENDER_SCENE_UI_QUAD_SLOT* slot = ui_quad_slot_get(scene, handle);
    if (!slot) {
        return false;
    }
    ui_quad_gpu_release(slot);
    slot->active = false;
    slot->name[0] = 0;
    slot->material_name[0] = 0;
    slot->generation = bump_generation(slot->generation);
    return true;
}
//END UI quads

//START GPU teardown / re-hydration
void render_scene_gpu_release(struct RENDER_SCENE* scene) {
    if (!scene) {
        return;
    }
    scene->objects_dirty = true;
    skybox_gpu_release(&scene->skybox);
    dir_light_gpu_release(&scene->dir_light);

    for (u32 i = 0; i < RENDER_SCENE_MAX_POINT_LIGHTS; ++i) {
        point_light_gpu_release(&scene->point_lights[i]);
    }
    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        instance_gpu_release(&scene->instances[i]);
    }
    for (u32 i = 0; i < RENDER_SCENE_MAX_UI_QUADS; ++i) {
        ui_quad_gpu_release(&scene->ui_quads[i]);
    }
}

b8 render_scene_gpu_rebuild(struct RENDER_SCENE* scene) {
    if (!scene) {
        return false;
    }
    if (!scene->attach_gpu) {
        return true;
    }

    b8 ok = true;
    if (scene->skybox.active) {
        if (!skybox_gpu_hydrate(&scene->skybox)) {
            ok = false;
        }
    }
    if (scene->dir_light.active) {
        if (!dir_light_gpu_hydrate(&scene->dir_light)) {
            ok = false;
        }
    }
    for (u32 i = 0; i < RENDER_SCENE_MAX_POINT_LIGHTS; ++i) {
        if (scene->point_lights[i].active) {
            if (!point_light_gpu_hydrate(&scene->point_lights[i])) {
                ok = false;
            }
        }
    }
    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        if (scene->instances[i].active) {
            if (!instance_gpu_hydrate(&scene->instances[i])) {
                ok = false;
            }
        }
    }
    scene_link_instance_parents(scene);
    for (u32 i = 0; i < RENDER_SCENE_MAX_UI_QUADS; ++i) {
        if (scene->ui_quads[i].active) {
            if (!ui_quad_gpu_hydrate(&scene->ui_quads[i])) {
                ok = false;
            }
        }
    }
    return ok;
}

void render_scene_gpu_release_all(void) {
    for (u32 i = 0; i < RENDER_SCENE_MAX_ACTIVE_GPU_SCENES; ++i) {
        if (active_gpu_scenes[i]) {
            render_scene_gpu_release(active_gpu_scenes[i]);
        }
    }
}

b8 render_scene_gpu_rebuild_all(void) {
    b8 ok = true;
    for (u32 i = 0; i < RENDER_SCENE_MAX_ACTIVE_GPU_SCENES; ++i) {
        if (active_gpu_scenes[i]) {
            if (!render_scene_gpu_rebuild(active_gpu_scenes[i])) {
                ok = false;
            }
        }
    }
    return ok;
}
//END GPU teardown / re-hydration

//START World object list
static void scene_objects_rebuild(RENDER_SCENE* scene, b8 mark_all) {
    yzero_memory(&scene->analysis, sizeof(SCENE_ANALYSIS));
    scene->parented_count = 0;
    render_object_list_begin(&scene->objects, mark_all);
    for (u32 i = 0; i < RENDER_SCENE_MAX_INSTANCES; ++i) {
        RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[i];
        slot->moved = false;
        slot->first_object = scene->objects.count;
        slot->object_count = 0;
        if (!slot->active || !slot->visible || !slot->gpu_loaded || slot->gpu_mesh.generation == INVALID_ID_U8) {
            continue;
        }
        if (slot->material_override[0] != 0 && !strings_equal(slot->material_override, slot->applied_material_override)) {
            instance_apply_material_override_gpu(slot);
        }
        if (slot->transform.parent) {
            scene->parented_instances[scene->parented_count++] = i;
        }

        GEOMETRY_RENDER_DATA draw = {0};
        draw.model = transform_world_get(&slot->transform);
        draw.unique_id = slot->unique_id;
        scene->analysis.mesh_count++;
        for (u32 j = 0; j < slot->gpu_mesh.geometry_count; ++j) {
            draw.geometry = slot->gpu_mesh.geometries[j];
            if (!draw.geometry) {
                continue;
            }
            scene_analysis_add_geometry(&scene->analysis, &draw.geometry->analysis);
            const MATERIAL* material = draw.geometry->material;
            // TODO: Add something to material to check for transparency.
            b8 transparent = material && material->diffuse_map.texture &&
                             (material->diffuse_map.texture->flags & TEXTURE_FLAG_HAS_TRANSPARENCY) != 0;
            render_object_list_push(&scene->objects, &draw, transparent);
        }
        slot->object_count = scene->objects.count - slot->first_object;
    }
    render_object_list_end(&scene->objects);
}

static void scene_instance_move_objects(RENDER_SCENE* scene, u32 index) {
    RENDER_SCENE_INSTANCE_SLOT* slot = &scene->instances[index];
    slot->moved = false;
    if (slot->object_count == 0) {
        return;
    }
    Matrice4 model = transform_world_get(&slot->transform);
    for (u32 i = 0; i < slot->object_count; ++i) {
        render_object_list_model_set(&scene->objects, slot->first_object + i, &model);
    }
}

// Brings the object list up to date. Costs next to nothing when the scene hasn't changed.
static void scene_objects_refresh(RENDER_SCENE* scene) {
    // Meshes and textures finish loading at any time, and all of them create something in the renderer.
    // Read first: applying a material override can create more, which the next frame then picks up.
    u64 resources_revision = renderer_resources_revision_get();
    b8 resources_changed = scene->materials_dirty || scene->resources_revision != resources_revision;
    if (scene->objects_dirty || resources_changed) {
        scene_objects_rebuild(scene, resources_changed);
        scene->resources_revision = resources_revision;
        scene->objects_dirty = false;
        scene->materials_dirty = false;
    } else {
        for (u32 i = 0; i < scene->moved_count; ++i) {
            scene_instance_move_objects(scene, scene->moved_instances[i]);
        }
        for (u32 i = 0; i < scene->parented_count; ++i) {
            scene_instance_move_objects(scene, scene->parented_instances[i]);
        }
    }
    scene->moved_count = 0;
}
//END World object list

//START One-way frame packet submission
b8 render_scene_build_packet(
    struct RENDER_SCENE* scene,
    struct Camera* camera,
    f32 aspect,
    const struct UI_DRAW_LAYERS* ui_layers,
    struct FRAME_DATA* p_frame_data,
    struct RENDER_PACKET* out_packet) {
    (void)aspect;  // The world view culls with its own.
    if (!scene || !p_frame_data || !out_packet) {
        return false;
    }
    out_packet->view_count = 4;
    out_packet->views = linear_allocator_allocate(p_frame_data->frame_allocator, sizeof(RENDER_VIEW_PACKET) * out_packet->view_count);
    yzero_memory(out_packet->views, sizeof(RENDER_VIEW_PACKET) * out_packet->view_count);

    out_packet->views[0].view = render_view_system_get("skybox");
    out_packet->views[1].view = render_view_system_get("world");
    out_packet->views[2].view = render_view_system_get("ui");
    out_packet->views[3].view = render_view_system_get("pick");

    // Skybox view
    if (scene->world_loaded && scene->skybox.active && scene->skybox.gpu_loaded && scene->skybox.gpu_skybox) {
        SKYBOX_PACKET_DATA skybox_data = {0};
        skybox_data.sb = scene->skybox.gpu_skybox;
        if (!render_view_system_packet_build(out_packet->views[0].view, p_frame_data->frame_allocator, &skybox_data, &out_packet->views[0])) {
            PRINT_ERROR("render_scene_build_packet: failed to build packet for view 'skybox'.");
            return false;
        }
    }

    // World view (also active without a loaded world file for the 1M-cube stress scene and for UI panels).
    RENDERER_GRAPHICS_SETTINGS world_gfx = renderer_graphics_settings_get();
    const UI_HOST* ui_host = ui_host_get_current();
    b8 has_panels = ui_host && ui_host->panel_count > 0;
    if ((scene->world_loaded || world_gfx.cube_stress_count > 0 || has_panels) && camera) {
        scene_objects_refresh(scene);
        // Automatic culling uses this from the next frame on.
        renderer_scene_analysis_set(&scene->analysis);

        WORLD_PACKET_DATA world_data = {0};
        world_data.objects = &scene->objects;
        b8 world_ok = render_view_system_packet_build(out_packet->views[1].view, p_frame_data->frame_allocator, &world_data, &out_packet->views[1]);
        p_frame_data->drawn_mesh_count = out_packet->views[1].opaque_indices
            ? out_packet->views[1].opaque_count + out_packet->views[1].transparent_count
            : scene->objects.count;
        if (!world_ok) {
            PRINT_ERROR("render_scene_build_packet: failed to build packet for view 'world'.");
            return false;
        }
    } else {
        SCENE_ANALYSIS empty = {0};
        renderer_scene_analysis_set(&empty);
    }

    // UI view
    UI_PACKET_DATA ui_packet = {0};
    Mesh** ui_meshes = linear_allocator_allocate(p_frame_data->frame_allocator, sizeof(Mesh*) * RENDER_SCENE_MAX_UI_QUADS);
    u32 ui_mesh_count = 0;
    for (u32 i = 0; i < RENDER_SCENE_MAX_UI_QUADS; ++i) {
        RENDER_SCENE_UI_QUAD_SLOT* slot = &scene->ui_quads[i];
        if (slot->active && slot->gpu_loaded && slot->gpu_mesh.generation != INVALID_ID_U8) {
            slot->gpu_mesh.transform = slot->transform;
            ui_meshes[ui_mesh_count++] = &slot->gpu_mesh;
        }
    }
    ui_packet.mesh_data.mesh_count = ui_mesh_count;
    ui_packet.mesh_data.meshes = ui_meshes;
    ui_packet.ui_layers = ui_layers;
    if (!render_view_system_packet_build(out_packet->views[2].view, p_frame_data->frame_allocator, &ui_packet, &out_packet->views[2])) {
        PRINT_ERROR("render_scene_build_packet: failed to build packet for view 'ui'.");
        return false;
    }

    // Pick view (uses both world and UI data)
    PICK_PACKET_DATA pick_packet = {0};
    pick_packet.ui_mesh_data = ui_packet.mesh_data;
    pick_packet.objects = out_packet->views[1].objects;
    if (!render_view_system_packet_build(out_packet->views[3].view, p_frame_data->frame_allocator, &pick_packet, &out_packet->views[3])) {
        PRINT_ERROR("render_scene_build_packet: failed to build packet for view 'pick'.");
        return false;
    }

    return true;
}
//END One-way frame packet submission
