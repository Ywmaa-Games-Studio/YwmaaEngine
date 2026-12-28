#include "scene_sync.h"

#include "assets/asset_registry.h"
#include "core/logger.h"
#include "io/vfs.h"
#include "math/transform.h"
#include "renderer/camera.h"
#include "resources/loaders/loader_utils.h"
#include "systems/resource_system.h"
#include "yworld_internal.h"

#include <math.h>
#include <stddef.h>

#define DEGREES_TO_RADIANS 0.01745329251994329577f
#define RESOURCE_NAME_SIZE 256

// What shows a MeshInstance, and how it was when it was shown.
typedef struct RENDER_MESH_INSTANCE_COMP {
    RENDER_INSTANCE_HANDLE instance;  // Invalid if it couldn't be shown. Tried again when the MeshInstance has another mesh.
    MESH_INSTANCE_COMP shown;
    u64 shown_materials;  // A hash of its MeshMaterials. 0: none.
    b8 is_off;
} RENDER_MESH_INSTANCE_COMP;

typedef struct RENDER_TEXT_COMP {
    RENDER_INSTANCE_HANDLE instance;  // Invalid if there is nothing to show.
    u64 shown;                        // A hash of the Text.
    b8 is_off;
} RENDER_TEXT_COMP;

typedef struct RENDER_POINT_LIGHT_COMP {
    RENDER_LIGHT_HANDLE light;  // Invalid while it is off.
} RENDER_POINT_LIGHT_COMP;

// ---- Going away ----

static void render_mesh_instance_drop(void* components, u32 count, void* user_data) {
    const SCENE_SYNC* sync = user_data;
    const RENDER_MESH_INSTANCE_COMP* meshes = components;
    for (u32 i = 0; i < count; ++i) {
        if (render_instance_handle_is_valid(meshes[i].instance)) render_scene_instance_remove(sync->render_scene, meshes[i].instance);
    }
}

static void render_text_drop(void* components, u32 count, void* user_data) {
    const SCENE_SYNC* sync = user_data;
    const RENDER_TEXT_COMP* texts = components;
    for (u32 i = 0; i < count; ++i) {
        if (render_instance_handle_is_valid(texts[i].instance)) render_scene_instance_remove(sync->render_scene, texts[i].instance);
    }
}

static void render_point_light_drop(void* components, u32 count, void* user_data) {
    const SCENE_SYNC* sync = user_data;
    const RENDER_POINT_LIGHT_COMP* lights = components;
    for (u32 i = 0; i < count; ++i) {
        if (render_light_handle_is_valid(lights[i].light)) render_scene_point_light_remove(sync->render_scene, lights[i].light);
    }
}

static void remove_where(YWORLD* world, COMPONENT_ID component, COMPONENT_ID without) {
    YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {component}, .without = {without}});
    while (yquery_next(&query)) {
        for (u32 i = 0; i < query.count; ++i) yworld_remove(world, query.entities[i], component);
    }
}

// ---- Meshes ----

static const char* entity_name(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    const NAME_COMP* name = yworld_get(tree->world, entity, tree->name);
    const char* text = name ? yname_string(name->name) : "";
    return text[0] ? text : "entity";
}

// What the renderer finds an asset with: its ID, so that its file can move.
// `user` and `use`: for messages.
static b8 resource_name_get(ASSET_ID id, E_ASSET_TYPE type, const char* user, const char* use, const char* folder, char out_name[RESOURCE_NAME_SIZE]) {
    ASSET_INFO info;
    char id_text[UUID_TEXT_SIZE];
    asset_id_to_string(id, id_text);
    if (!resource_system_registry() || !asset_registry_get(resource_system_registry(), id, &info)) {
        PRINT_ERROR("A %s uses the asset %s, which isn't there.", user, id_text);
        return false;
    }
    if (asset_id_is_valid(info.file_id) && !asset_id_equal(info.file_id, info.id) && !asset_registry_get(resource_system_registry(), info.file_id, &info)) return false;
    if (info.type != type) {
        PRINT_ERROR("A %s can't use '%s' as its %s.", user, info.path, use);
        return false;
    }
    return resource_name_from_asset(folder, (YTEXT_ASSET){info.id, info.path}, out_name, RESOURCE_NAME_SIZE);
}

b8 scene_sync_asset_name_get(ASSET_ID id, u32 asset_type, const char* user, const char* use, const char* folder, char* out_name) {
    return resource_name_get(id, (E_ASSET_TYPE)asset_type, user, use, folder, out_name);
}

static void material_name_get(ASSET_ID material, char out_name[RESOURCE_NAME_SIZE]) {
    if (!asset_id_is_valid(material) || !resource_name_get(material, ASSET_TYPE_MATERIAL, "MeshInstance", "material", "materials", out_name)) out_name[0] = 0;
}

static void material_show(const SCENE_SYNC* sync, RENDER_INSTANCE_HANDLE instance, ASSET_ID material) {
    char name[RESOURCE_NAME_SIZE];
    material_name_get(material, name);
    render_scene_instance_material_override_set(sync->render_scene, instance, name);
}

// FNV-1a over what counts of it, so that a change to anything else of the entity costs no look at the materials.
static u64 materials_hash(const MESH_MATERIALS_COMP* materials) {
    if (!materials || !materials->slots.count) return 0;
    u64 hash = 0xCBF29CE484222325ULL;
    for (u32 i = 0; i < materials->slots.count; ++i) {
        const MESH_MATERIAL_SLOT* slot = &materials->slots.items[i];
        const u64 parts[] = {slot->slot, slot->material.hi, slot->material.lo};
        for (u32 k = 0; k < 3; ++k) hash = (hash ^ parts[k]) * 0x100000001B3ULL;
    }
    return hash ? hash : 1;
}

// `other`: one more that goes before those with the same slot, or 0.
static void materials_show(const SCENE_SYNC* sync, RENDER_INSTANCE_HANDLE instance, const MESH_MATERIALS_COMP* materials, const MESH_MATERIAL_SLOT* other) {
    RENDER_MATERIAL_SLOT slots[MESH_MATERIALS_MAX + 1];
    char names[MESH_MATERIALS_MAX + 1][RESOURCE_NAME_SIZE];
    u32 count = 0;
    for (u32 i = 0; i < (materials ? materials->slots.count : 0) + (other ? 1U : 0U); ++i) {
        const MESH_MATERIAL_SLOT* slot = materials && i < materials->slots.count ? &materials->slots.items[i] : other;
        material_name_get(slot->material, names[count]);
        if (!names[count][0]) continue;
        slots[count] = (RENDER_MATERIAL_SLOT){slot->slot, names[count]};
        ++count;
    }
    render_scene_instance_materials_set(sync->render_scene, instance, slots, count);
}

void scene_sync_material_preview(const SCENE_SYNC* sync, const SCENE_TREE* tree, ENTITY_HANDLE entity, yname slot, ASSET_ID material) {
    const RENDER_INSTANCE_HANDLE instance = scene_sync_instance_get(sync, tree, entity);
    const MESH_INSTANCE_COMP* mesh = yworld_get(tree->world, entity, tree->mesh_instance);
    if (!mesh || !render_instance_handle_is_valid(instance)) return;
    const MESH_MATERIALS_COMP* materials = yworld_get(tree->world, entity, tree->mesh_materials);
    const b8 is_on = asset_id_is_valid(material), is_whole = is_on && slot == YNAME_NONE;
    material_show(sync, instance, is_whole ? material : mesh->material_override);
    const MESH_MATERIAL_SLOT other = {slot, material};
    materials_show(sync, instance, is_whole ? 0 : materials, is_on && !is_whole ? &other : 0);
}

static RENDER_MESH_INSTANCE_COMP mesh_show(const SCENE_SYNC* sync, const SCENE_TREE* tree, ENTITY_HANDLE entity, const MESH_INSTANCE_COMP* mesh, const Matrice4* matrix) {
    RENDER_MESH_INSTANCE_COMP result = {.shown = *mesh};
    char name[RESOURCE_NAME_SIZE] = RENDER_SCENE_BOX_RESOURCE_NAME;
    if (!asset_id_is_valid(mesh->mesh)) return result;  // Nothing chosen yet.
    if (!asset_id_equal(mesh->mesh, SCENE_BOX_MESH) && !resource_name_get(mesh->mesh, ASSET_TYPE_MODEL, "MeshInstance", "mesh", "models", name)) return result;
    result.instance = render_scene_instance_add(sync->render_scene, entity_name(tree, entity), name, 0, transform_from_matrix(matrix));
    if (!render_instance_handle_is_valid(result.instance)) return result;
    if (asset_id_is_valid(mesh->material_override)) material_show(sync, result.instance, mesh->material_override);
    const MESH_MATERIALS_COMP* materials = yworld_get(tree->world, entity, tree->mesh_materials);
    result.shown_materials = materials_hash(materials);
    if (result.shown_materials) materials_show(sync, result.instance, materials, 0);
    result.is_off = scene_tree_is_off(tree, entity);
    if (mesh->is_hidden || result.is_off) render_scene_instance_visible_set(sync->render_scene, result.instance, false);
    return result;
}

static void mesh_change(const SCENE_SYNC* sync, const SCENE_TREE* tree, ENTITY_HANDLE entity, const MESH_INSTANCE_COMP* mesh, const Matrice4* matrix, RENDER_MESH_INSTANCE_COMP* render) {
    struct RENDER_SCENE* scene = sync->render_scene;
    if (!asset_id_equal(mesh->mesh, render->shown.mesh)) {
        if (render_instance_handle_is_valid(render->instance)) render_scene_instance_remove(scene, render->instance);
        *render = mesh_show(sync, tree, entity, mesh, matrix);
        return;
    }
    if (!render_instance_handle_is_valid(render->instance)) return;
    if (!asset_id_equal(mesh->material_override, render->shown.material_override)) material_show(sync, render->instance, mesh->material_override);
    const MESH_MATERIALS_COMP* materials = yworld_get(tree->world, entity, tree->mesh_materials);
    const u64 hash = materials_hash(materials);
    if (hash != render->shown_materials) materials_show(sync, render->instance, materials, 0);
    render->shown_materials = hash;
    const b8 is_off = scene_tree_is_off(tree, entity);
    if (mesh->is_hidden != render->shown.is_hidden || is_off != render->is_off) render_scene_instance_visible_set(scene, render->instance, !mesh->is_hidden && !is_off);
    render->is_off = is_off;
    render->shown = *mesh;
    render_scene_instance_matrix_set(scene, render->instance, matrix);
}

static void meshes_update(SCENE_SYNC* sync, SCENE_TREE* tree) {
    YWORLD* world = tree->world;
    remove_where(world, sync->render_mesh_instance, tree->mesh_instance);
    remove_where(world, sync->render_mesh_instance, tree->world_transform);

    // Adding a component to an entity that is there doesn't make it dirty.
    remove_where(world, sync->render_materials, tree->mesh_materials);
    YQUERY added = yquery_begin(world, &(YQUERY_DESC){.with = {tree->mesh_materials, sync->render_mesh_instance}, .without = {sync->render_materials}});
    while (yquery_next(&added)) {
        for (u32 i = 0; i < added.count; ++i) {
            yworld_add(world, added.entities[i], tree->dirty, 0);
            yworld_add(world, added.entities[i], sync->render_materials, 0);
        }
    }

    // The new ones come last: they are dirty too, but are already right.
    YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {tree->dirty, tree->mesh_instance, tree->world_transform, sync->render_mesh_instance}});
    while (yquery_next(&query)) {
        const MESH_INSTANCE_COMP* meshes = yquery_column(&query, tree->mesh_instance);
        const WORLD_TRANSFORM_COMP* places = yquery_column(&query, tree->world_transform);
        RENDER_MESH_INSTANCE_COMP* renders = yquery_column(&query, sync->render_mesh_instance);
        for (u32 i = 0; i < query.count; ++i) mesh_change(sync, tree, query.entities[i], &meshes[i], &places[i].matrix, &renders[i]);
    }
    query = yquery_begin(world, &(YQUERY_DESC){.with = {tree->mesh_instance, tree->world_transform}, .without = {sync->render_mesh_instance}});
    while (yquery_next(&query)) {
        const MESH_INSTANCE_COMP* meshes = yquery_column(&query, tree->mesh_instance);
        const WORLD_TRANSFORM_COMP* places = yquery_column(&query, tree->world_transform);
        for (u32 i = 0; i < query.count; ++i) {
            RENDER_MESH_INSTANCE_COMP render = mesh_show(sync, tree, query.entities[i], &meshes[i], &places[i].matrix);
            if (!yworld_add(world, query.entities[i], sync->render_mesh_instance, &render)) render_mesh_instance_drop(&render, 1, sync);
        }
    }
}

// ---- Texts ----

static u64 text_hash(const TEXT_COMP* text) {
    u64 hash = 0xCBF29CE484222325ULL;
    // What is behind the end of the text can be anything.
    for (u32 i = 0; i < TEXT_MODEL_TEXT_MAX && text->text[i]; ++i) hash = (hash ^ (u8)text->text[i]) * 0x100000001B3ULL;
    const u8* rest = (const u8*)text + offsetof(TEXT_COMP, font);
    for (u32 i = 0; i < sizeof(TEXT_COMP) - offsetof(TEXT_COMP, font); ++i) hash = (hash ^ rest[i]) * 0x100000001B3ULL;
    return hash;
}

static RENDER_TEXT_COMP text_show(const SCENE_SYNC* sync, const SCENE_TREE* tree, ENTITY_HANDLE entity, const TEXT_COMP* text, const Matrice4* matrix) {
    RENDER_TEXT_COMP result = {.shown = text_hash(text), .is_off = scene_tree_is_off(tree, entity)};
    if (!text->text[0] || text->size <= 0.0f) return result;
    char name[TEXT_MODEL_NAME_MAX];
    text_model_name_write(&(TEXT_MODEL_DESC){.text = text->text, .font = text->font, .size = text->size, .width = text->width, .line_height = text->line_height, .alignment = text->alignment, .color = text->color}, name);
    result.instance = render_scene_instance_add(sync->render_scene, entity_name(tree, entity), name, 0, transform_from_matrix(matrix));
    if (result.is_off && render_instance_handle_is_valid(result.instance)) render_scene_instance_visible_set(sync->render_scene, result.instance, false);
    return result;
}

static void texts_update(SCENE_SYNC* sync, SCENE_TREE* tree) {
    YWORLD* world = tree->world;
    remove_where(world, sync->render_text, tree->text);
    remove_where(world, sync->render_text, tree->world_transform);
    YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {tree->dirty, tree->text, tree->world_transform, sync->render_text}});
    while (yquery_next(&query)) {
        const TEXT_COMP* texts = yquery_column(&query, tree->text);
        const WORLD_TRANSFORM_COMP* places = yquery_column(&query, tree->world_transform);
        RENDER_TEXT_COMP* renders = yquery_column(&query, sync->render_text);
        for (u32 i = 0; i < query.count; ++i) {
            RENDER_TEXT_COMP* render = &renders[i];
            if (text_hash(&texts[i]) != render->shown) {
                // The new one first, so that they can share the picture of their letters.
                const RENDER_TEXT_COMP next = text_show(sync, tree, query.entities[i], &texts[i], &places[i].matrix);
                render_text_drop(render, 1, sync);
                *render = next;
                continue;
            }
            if (!render_instance_handle_is_valid(render->instance)) continue;
            const b8 is_off = scene_tree_is_off(tree, query.entities[i]);
            if (is_off != render->is_off) render_scene_instance_visible_set(sync->render_scene, render->instance, !is_off);
            render->is_off = is_off;
            render_scene_instance_matrix_set(sync->render_scene, render->instance, &places[i].matrix);
        }
    }
    query = yquery_begin(world, &(YQUERY_DESC){.with = {tree->text, tree->world_transform}, .without = {sync->render_text}});
    while (yquery_next(&query)) {
        const TEXT_COMP* texts = yquery_column(&query, tree->text);
        const WORLD_TRANSFORM_COMP* places = yquery_column(&query, tree->world_transform);
        for (u32 i = 0; i < query.count; ++i) {
            RENDER_TEXT_COMP render = text_show(sync, tree, query.entities[i], &texts[i], &places[i].matrix);
            if (!yworld_add(world, query.entities[i], sync->render_text, &render)) render_text_drop(&render, 1, sync);
        }
    }
}

// ---- Lights ----

static RENDER_POINT_LIGHT_DESC point_light_desc(const POINT_LIGHT_COMP* light, const Matrice4* matrix) {
    return (RENDER_POINT_LIGHT_DESC){
        .color = light->color,
        .position = {{{matrix->data[12], matrix->data[13], matrix->data[14], 0.0f}}},
        .constant_f = light->falloff_constant,
        .linear = light->falloff_linear,
        .quadratic = light->falloff_quadratic,
        .range = light->range,
    };
}

static RENDER_LIGHT_HANDLE point_light_show(const SCENE_SYNC* sync, const SCENE_TREE* tree, ENTITY_HANDLE entity, const POINT_LIGHT_COMP* light, const Matrice4* matrix) {
    return render_scene_point_light_add(sync->render_scene, entity_name(tree, entity), point_light_desc(light, matrix));
}

static void point_lights_update(SCENE_SYNC* sync, SCENE_TREE* tree) {
    YWORLD* world = tree->world;
    remove_where(world, sync->render_point_light, tree->point_light);
    remove_where(world, sync->render_point_light, tree->world_transform);

    YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {tree->dirty, tree->point_light, tree->world_transform, sync->render_point_light}});
    while (yquery_next(&query)) {
        const POINT_LIGHT_COMP* lights = yquery_column(&query, tree->point_light);
        const WORLD_TRANSFORM_COMP* places = yquery_column(&query, tree->world_transform);
        RENDER_POINT_LIGHT_COMP* renders = yquery_column(&query, sync->render_point_light);
        for (u32 i = 0; i < query.count; ++i) {
            const b8 is_off = scene_tree_is_off(tree, query.entities[i]);
            if (is_off || !render_light_handle_is_valid(renders[i].light)) {
                render_point_light_drop(&renders[i], 1, sync);
                renders[i].light = is_off ? RENDER_LIGHT_HANDLE_INVALID : point_light_show(sync, tree, query.entities[i], &lights[i], &places[i].matrix);
                continue;
            }
            render_scene_point_light_update(sync->render_scene, renders[i].light, point_light_desc(&lights[i], &places[i].matrix));
        }
    }
    query = yquery_begin(world, &(YQUERY_DESC){.with = {tree->point_light, tree->world_transform}, .without = {sync->render_point_light}});
    while (yquery_next(&query)) {
        const POINT_LIGHT_COMP* lights = yquery_column(&query, tree->point_light);
        const WORLD_TRANSFORM_COMP* places = yquery_column(&query, tree->world_transform);
        for (u32 i = 0; i < query.count; ++i) {
            RENDER_POINT_LIGHT_COMP render = {RENDER_LIGHT_HANDLE_INVALID};
            if (!scene_tree_is_off(tree, query.entities[i])) render.light = point_light_show(sync, tree, query.entities[i], &lights[i], &places[i].matrix);
            if (!yworld_add(world, query.entities[i], sync->render_point_light, &render)) render_point_light_drop(&render, 1, sync);
        }
    }
}

// The first entity with these that isn't off. `second` can be the same.
static ENTITY_HANDLE on_find(const SCENE_TREE* tree, COMPONENT_ID component, COMPONENT_ID second) {
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {component, second}});
    while (yquery_next(&query)) {
        for (u32 i = 0; i < query.count; ++i) {
            const ENTITY_HANDLE entity = query.entities[i];
            if (scene_tree_is_off(tree, entity)) continue;
            yquery_end(&query);
            return entity;
        }
    }
    return ENTITY_HANDLE_INVALID;
}

// The entity's component if it also has a place in the world, and that place.
static const void* placed_get(const SCENE_TREE* tree, ENTITY_HANDLE entity, COMPONENT_ID component, const Matrice4** out_matrix) {
    const WORLD_TRANSFORM_COMP* place = yworld_get(tree->world, entity, tree->world_transform);
    if (!place) return 0;
    *out_matrix = &place->matrix;
    return yworld_get(tree->world, entity, component);
}

static void sun_release(SCENE_SYNC* sync) {
    if (render_light_handle_is_valid(sync->sun_light)) render_scene_directional_light_remove(sync->render_scene, sync->sun_light);
    sync->sun_light = RENDER_LIGHT_HANDLE_INVALID;
    sync->sun = ENTITY_HANDLE_INVALID;
}

static void sun_update(SCENE_SYNC* sync, const SCENE_TREE* tree) {
    const Matrice4* matrix;
    const DIRECTIONAL_LIGHT_COMP* light = scene_tree_is_off(tree, sync->sun) ? 0 : placed_get(tree, sync->sun, tree->directional_light, &matrix);
    const b8 is_new = !light;
    if (light && !yworld_has(tree->world, sync->sun, tree->dirty)) return;
    if (is_new) {
        sun_release(sync);
        sync->sun = on_find(tree, tree->directional_light, tree->world_transform);
        light = placed_get(tree, sync->sun, tree->directional_light, &matrix);
        if (!light) return;
    }
    // Where the matrix takes -Z.
    const f32* z = &matrix->data[8];
    const f32 length = sqrtf(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
    const f32 scale = length > 0.0f ? -1.0f / length : 0.0f;
    const Vector4 direction = {{{z[0] * scale, z[1] * scale, z[2] * scale, 0.0f}}};
    if (is_new) {
        sync->sun_light = render_scene_directional_light_set(sync->render_scene, entity_name(tree, sync->sun), light->color, direction);
    } else {
        render_scene_directional_light_color_set(sync->render_scene, light->color);
        render_scene_directional_light_direction_set(sync->render_scene, direction);
    }
}

// ---- The sky ----

static void sky_release(SCENE_SYNC* sync) {
    if (render_skybox_handle_is_valid(sync->skybox)) render_scene_skybox_remove(sync->render_scene, sync->skybox);
    sync->skybox = RENDER_SKYBOX_HANDLE_INVALID;
    sync->shown_sky = ASSET_ID_NONE;
}

// By its value, so nobody has to mark it as dirty.
static void sky_update(SCENE_SYNC* sync, const SCENE_TREE* tree) {
    const SKY_COMP* sky = scene_tree_is_off(tree, sync->sky) ? 0 : yworld_get(tree->world, sync->sky, tree->sky);
    if (!sky) {
        sync->sky = on_find(tree, tree->sky, tree->sky);
        sky = yworld_get(tree->world, sync->sky, tree->sky);
    }
    const ASSET_ID wanted = sky ? sky->sky : ASSET_ID_NONE;
    if (asset_id_equal(wanted, sync->shown_sky)) {
        if (sky && render_skybox_handle_is_valid(sync->skybox)) render_scene_skybox_brightness_set(sync->render_scene, sync->skybox, sky->brightness);
        return;
    }
    sky_release(sync);
    sync->shown_sky = wanted;
    // With the whole path, because it is also the name of a texture.
    char name[RESOURCE_NAME_SIZE];
    if (asset_id_is_valid(wanted) && resource_name_get(wanted, ASSET_TYPE_SKY, "Sky", "sky", "", name)) {
        sync->skybox = render_scene_skybox_set(sync->render_scene, entity_name(tree, sync->sky), name);
        render_scene_skybox_brightness_set(sync->render_scene, sync->skybox, sky->brightness);
    }
}

// ---- Effects over the whole picture ----

typedef struct SHOWN_EFFECT {
    PICTURE_EFFECT_COMP effect;
    u32 entity;
} SHOWN_EFFECT;

static void effects_release(SCENE_SYNC* sync) {
    if (sync->picture_effects) render_scene_picture_effects_remove(sync->render_scene, sync->picture_effects);
    sync->picture_effects = 0;
    sync->shown_effects = 0;
}

static b8 effect_is_before(const SHOWN_EFFECT* a, const SHOWN_EFFECT* b) {
    return a->effect.order != b->effect.order ? a->effect.order < b->effect.order : a->entity < b->entity;
}

// By their values, as the sky.
static void effects_update(SCENE_SYNC* sync, const SCENE_TREE* tree) {
    SHOWN_EFFECT shown[PICTURE_EFFECTS_MAX];
    u32 count = 0, left_out = 0;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->picture_effect}});
    while (yquery_next(&query)) {
        const PICTURE_EFFECT_COMP* effects = yquery_column(&query, tree->picture_effect);
        for (u32 i = 0; i < query.count; ++i) {
            if (!effects[i].is_active || !asset_id_is_valid(effects[i].material) || scene_tree_is_off(tree, query.entities[i])) continue;
            const SHOWN_EFFECT effect = {effects[i], query.entities[i].index};
            // Into its place. If there are too many, the last ones are left out.
            u32 place = count;
            while (place > 0 && effect_is_before(&effect, &shown[place - 1])) --place;
            if (count == PICTURE_EFFECTS_MAX) ++left_out;
            else ++count;
            for (u32 k = count; k-- > place + 1;) shown[k] = shown[k - 1];
            if (place < PICTURE_EFFECTS_MAX) shown[place] = effect;
        }
    }
    u64 hash = count ? 0xCBF29CE484222325ULL : 0;
    for (u32 i = 0; i < count; ++i) {
        hash = (hash ^ shown[i].effect.material.hi) * 0x100000001B3ULL;
        hash = (hash ^ shown[i].effect.material.lo) * 0x100000001B3ULL;
    }
    if (hash == sync->shown_effects) return;
    if (left_out) PRINT_WARNING("Only %u PictureEffects can be active, so %u are left out.", PICTURE_EFFECTS_MAX, left_out);
    char names[PICTURE_EFFECTS_MAX][RESOURCE_NAME_SIZE];
    const char* materials[PICTURE_EFFECTS_MAX];
    u32 found = 0;
    for (u32 i = 0; i < count; ++i) {
        if (!resource_name_get(shown[i].effect.material, ASSET_TYPE_MATERIAL, "PictureEffect", "material", "materials", names[found])) continue;
        materials[found] = names[found];
        ++found;
    }
    if (found) sync->picture_effects = render_scene_picture_effects_set(sync->render_scene, materials, found);
    else effects_release(sync);
    sync->shown_effects = hash;
}

// ---- Cameras ----

// The angles that Matrice4_euler_xyz makes the matrix's rotation from.
static Vector3 matrix_euler_xyz(const Matrice4* matrix) {
    f32 m[12];
    for (u32 row = 0; row < 3; ++row) {
        const f32* r = &matrix->data[row * 4];
        const f32 length = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
        for (u32 i = 0; i < 3; ++i) m[row * 4 + i] = length > 0.0f ? r[i] / length : 0.0f;
    }
    const f32 sine = m[2] < -1.0f ? 1.0f : (m[2] > 1.0f ? -1.0f : -m[2]);
    // Straight to the side, x and z turn around the same axis.
    if (sine > 0.99999f || sine < -0.99999f) return (Vector3){{{atan2f(-m[9], m[5]), asinf(sine), 0.0f}}};
    return (Vector3){{{atan2f(m[6], m[10]), asinf(sine), atan2f(m[1], m[0])}}};
}

static ENTITY_HANDLE active_camera_find(const SCENE_TREE* tree) {
    ENTITY_HANDLE found = ENTITY_HANDLE_INVALID;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->camera, tree->world_transform}});
    while (yquery_next(&query)) {
        const CAMERA_COMP* cameras = yquery_column(&query, tree->camera);
        for (u32 i = 0; i < query.count; ++i) {
            if (!cameras[i].is_active) continue;
            found = query.entities[i];
            yquery_end(&query);
            return found;
        }
    }
    return found;
}

static void camera_update(SCENE_SYNC* sync, const SCENE_TREE* tree) {
    const Matrice4* matrix;
    const CAMERA_COMP* camera = placed_get(tree, sync->active_camera, tree->camera, &matrix);
    if (camera && camera->is_active && !yworld_has(tree->world, sync->active_camera, tree->dirty)) return;
    if (!camera || !camera->is_active) {
        sync->active_camera = active_camera_find(tree);
        camera = placed_get(tree, sync->active_camera, tree->camera, &matrix);
        if (!camera) return;
    }
    camera_position_set(sync->camera, (Vector3){{{matrix->data[12], matrix->data[13], matrix->data[14]}}});
    camera_rotation_euler_set(sync->camera, matrix_euler_xyz(matrix));
    camera_lens_set(sync->camera, camera->fov_degrees * DEGREES_TO_RADIANS, camera->near_clip, camera->far_clip);
}

// ---- All of it ----

void scene_sync_update(SCENE_SYNC* sync, SCENE_TREE* tree) {
    if (sync->camera) camera_update(sync, tree);
    if (!sync->render_scene) return;
    meshes_update(sync, tree);
    texts_update(sync, tree);
    point_lights_update(sync, tree);
    sun_update(sync, tree);
    sky_update(sync, tree);
    effects_update(sync, tree);
}

RENDER_INSTANCE_HANDLE scene_sync_instance_get(const SCENE_SYNC* sync, const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    if (!sync->render_scene) return RENDER_INSTANCE_HANDLE_INVALID;
    const RENDER_MESH_INSTANCE_COMP* render = yworld_get(tree->world, entity, sync->render_mesh_instance);
    if (render) return render->instance;
    const RENDER_TEXT_COMP* text = yworld_get(tree->world, entity, sync->render_text);
    return text ? text->instance : RENDER_INSTANCE_HANDLE_INVALID;
}

void scene_sync_entity_matrix_set(const SCENE_SYNC* sync, const SCENE_TREE* tree, ENTITY_HANDLE entity, const Matrice4* matrix) {
    if (!sync || !sync->render_scene || !matrix) return;
    const RENDER_MESH_INSTANCE_COMP* render = yworld_get(tree->world, entity, sync->render_mesh_instance);
    if (render && render_instance_handle_is_valid(render->instance)) {
        render_scene_instance_matrix_set(sync->render_scene, render->instance, matrix);
    }
    const RENDER_TEXT_COMP* text = yworld_get(tree->world, entity, sync->render_text);
    if (text && render_instance_handle_is_valid(text->instance)) {
        render_scene_instance_matrix_set(sync->render_scene, text->instance, matrix);
    }
    const RENDER_POINT_LIGHT_COMP* pl = yworld_get(tree->world, entity, sync->render_point_light);
    const POINT_LIGHT_COMP* light = yworld_get(tree->world, entity, tree->point_light);
    if (pl && light && render_light_handle_is_valid(pl->light)) {
        const RENDER_POINT_LIGHT_DESC desc = {
            .color = {{{light->color.r, light->color.g, light->color.b, light->color.a}}},
            .position = {{{matrix->data[12], matrix->data[13], matrix->data[14], 1.0f}}},
            .constant_f = light->falloff_constant,
            .linear = light->falloff_linear,
            .quadratic = light->falloff_quadratic,
            .range = light->range,
        };
        render_scene_point_light_update(sync->render_scene, pl->light, desc);
    }
}

ENTITY_HANDLE scene_sync_entity_from_instance(const SCENE_SYNC* sync, const SCENE_TREE* tree, RENDER_INSTANCE_HANDLE instance) {
    ENTITY_HANDLE found = ENTITY_HANDLE_INVALID;
    if (!sync->render_scene || !render_instance_handle_is_valid(instance)) return found;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {sync->render_mesh_instance}});
    while (yquery_next(&query)) {
        const RENDER_MESH_INSTANCE_COMP* meshes = yquery_column(&query, sync->render_mesh_instance);
        for (u32 i = 0; i < query.count; ++i) {
            if (meshes[i].instance.index == instance.index && meshes[i].instance.generation == instance.generation) found = query.entities[i];
        }
    }
    query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {sync->render_text}});
    while (yquery_next(&query)) {
        const RENDER_TEXT_COMP* texts = yquery_column(&query, sync->render_text);
        for (u32 i = 0; i < query.count; ++i) {
            if (texts[i].instance.index == instance.index && texts[i].instance.generation == instance.generation) found = query.entities[i];
        }
    }
    return found;
}

b8 scene_sync_create(SCENE_SYNC* sync, SCENE_TREE* tree) {
    if (!sync->render_scene) return true;
    sync->render_mesh_instance = yworld_component_register(tree->world, &(COMPONENT_DESC){
        .name = "RenderMeshInstance", .size = sizeof(RENDER_MESH_INSTANCE_COMP), .alignment = _Alignof(RENDER_MESH_INSTANCE_COMP),
        .drop = render_mesh_instance_drop, .user_data = sync});
    sync->render_point_light = yworld_component_register(tree->world, &(COMPONENT_DESC){
        .name = "RenderPointLight", .size = sizeof(RENDER_POINT_LIGHT_COMP), .alignment = _Alignof(RENDER_POINT_LIGHT_COMP),
        .drop = render_point_light_drop, .user_data = sync});
    sync->render_text = yworld_component_register(tree->world, &(COMPONENT_DESC){
        .name = "RenderText", .size = sizeof(RENDER_TEXT_COMP), .alignment = _Alignof(RENDER_TEXT_COMP),
        .drop = render_text_drop, .user_data = sync});
    sync->render_materials = yworld_component_register(tree->world, &(COMPONENT_DESC){.name = "RenderMaterials", .flags = COMP_FLAG_SPARSE_TAG});
    if (!sync->render_mesh_instance || !sync->render_text || !sync->render_point_light || !sync->render_materials) return false;
    render_scene_world_loaded_set(sync->render_scene);
    return true;
}

void scene_sync_destroy(SCENE_SYNC* sync) {
    if (!sync->render_scene) return;
    sun_release(sync);
    sky_release(sync);
    effects_release(sync);
}
