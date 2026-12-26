#include "asset_doc.h"

#include "assets/asset_model.h"
#include "assets/asset_plugin.h"
#include "core/logger.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "math/ymath.h"

#include <stdio.h>
#include <string.h>

#define ARENA_CHUNK_SIZE (256 * 1024)

void asset_doc_create(ASSET_DOC* out_doc) {
    memset(out_doc, 0, sizeof(*out_doc));
    linear_allocator_create_growable(ARENA_CHUNK_SIZE, ARENA_CHUNK_SIZE, &out_doc->arena);
    out_doc->meters_per_unit = 1.0f;
}

void asset_doc_destroy(ASSET_DOC* doc) {
    linear_allocator_destroy(&doc->arena);
    memset(doc, 0, sizeof(*doc));
}

void* asset_doc_allocate(ASSET_DOC* doc, u64 size) {
    if (!size) return 0;
    void* block = linear_allocator_allocate_aligned(&doc->arena, size, 16);
    if (block) memset(block, 0, size);
    return block;
}

const char* asset_doc_text(ASSET_DOC* doc, const char* text) {
    if (!text || !text[0]) return "";
    const u64 size = strlen(text) + 1;
    char* copy = linear_allocator_allocate_aligned(&doc->arena, size, 1);
    memcpy(copy, text, size);
    return copy;
}

ASSET_DOC_MATERIAL asset_doc_material_default(void) {
    ASSET_DOC_MATERIAL material = {
        .name = "",
        .albedo = {{{1.0f, 1.0f, 1.0f, 1.0f}}},
        .roughness = 1.0f,
        .roughness_range = {{{0.0f, 1.0f}}},
        .emissive_strength = 1.0f,
        .normal_scale = 1.0f,
        .occlusion = 1.0f,
        .alpha_cutoff = 0.5f};
    for (u32 i = 0; i < MATERIAL_MAP_COUNT; ++i) material.textures[i] = ASSET_DOC_NONE;
    return material;
}

ASSET_DOC_NODE asset_doc_node_default(void) {
    return (ASSET_DOC_NODE){
        .name = "",
        .parent = ASSET_DOC_NONE,
        .matrix = Matrice4_identity(),
        .rotation = Quaternion_identity(),
        .scale = Vector3_one(),
        .mesh = ASSET_DOC_NONE,
        .skeleton = ASSET_DOC_NONE,
        .camera = ASSET_DOC_NONE,
        .light = ASSET_DOC_NONE};
}

//START Finish
// The key of one of several parts, which counts those before it with the same name.
#define KEYS_SET(array, array_count, prefix)                                                                                              \
    for (u32 index = 0; index < (array_count); ++index) {                                                                                 \
        u32 same_before = 0;                                                                                                              \
        for (u32 i = 0; (array)[index].name[0] && i < index; ++i) same_before += strcmp((array)[i].name, (array)[index].name) == 0;        \
        asset_key_make(key, prefix, (array)[index].name, index, same_before);                                                             \
        (array)[index].key = asset_doc_text(doc, key);                                                                                    \
    }

static b8 fits(u32 index, u32 count) {
    return index == ASSET_DOC_NONE || index < count;
}

static b8 primitive_check(const ASSET_DOC* doc, const ASSET_DOC_PRIMITIVE* primitive, u32 joint_count) {
    if (!fits(primitive->material, doc->material_count)) return false;
    if (!primitive->positions || (primitive->joints != 0) != (primitive->weights != 0)) return false;
    if (primitive->indices ? primitive->index_count % 3 != 0 : primitive->vertex_count % 3 != 0) return false;
    for (u32 i = 0; primitive->indices && i < primitive->index_count; ++i) {
        if (primitive->indices[i] >= primitive->vertex_count) return false;
    }
    for (u64 i = 0; primitive->joints && i < (u64)primitive->vertex_count * SKIN_JOINTS_PER_VERTEX; ++i) {
        if (primitive->weights[i] > 0.0f && primitive->joints[i] >= joint_count) return false;
    }
    return true;
}

// The joints of the smallest skeleton that moves a mesh. Without one its joints mean nothing, and any will do.
static u32 mesh_joint_count(const ASSET_DOC* doc, u32 mesh) {
    u32 count = 0x10000;
    for (u32 i = 0; i < doc->node_count; ++i) {
        const ASSET_DOC_NODE* node = &doc->nodes[i];
        if (node->mesh == mesh && node->skeleton != ASSET_DOC_NONE) count = YMIN(count, doc->skeletons[node->skeleton].joint_count);
    }
    return count;
}

static const char* mistake_find(const ASSET_DOC* doc) {
    for (u32 i = 0; i < doc->node_count; ++i) {
        const ASSET_DOC_NODE* node = &doc->nodes[i];
        if (node->parent != ASSET_DOC_NONE && node->parent >= i) return "a node comes before its parent";
        if (!fits(node->mesh, doc->mesh_count) || !fits(node->skeleton, doc->skeleton_count) || !fits(node->camera, doc->camera_count) ||
            !fits(node->light, doc->light_count)) return "a node refers to something that isn't there";
    }
    for (u32 i = 0; i < doc->skeleton_count; ++i) {
        const ASSET_DOC_SKELETON* skeleton = &doc->skeletons[i];
        if (!skeleton->joint_count || skeleton->joint_count > 0xFFFF) return "a skeleton has no joints, or too many";
        for (u32 j = 0; j < skeleton->joint_count; ++j) {
            if (skeleton->joints[j] >= doc->node_count) return "a joint isn't there";
        }
    }
    for (u32 i = 0; i < doc->mesh_count; ++i) {
        const u32 joint_count = mesh_joint_count(doc, i);
        for (u32 p = 0; p < doc->meshes[i].primitive_count; ++p) {
            if (!primitive_check(doc, &doc->meshes[i].primitives[p], joint_count)) return "a mesh refers to vertices, joints or a material that aren't there";
        }
    }
    for (u32 i = 0; i < doc->material_count; ++i) {
        for (u32 m = 0; m < MATERIAL_MAP_COUNT; ++m) {
            if (!fits(doc->materials[i].textures[m], doc->texture_count)) return "a texture isn't there";
        }
    }
    for (u32 i = 0; i < doc->animation_count; ++i) {
        for (u32 c = 0; c < doc->animations[i].channel_count; ++c) {
            const ASSET_DOC_CHANNEL* channel = &doc->animations[i].channels[c];
            if (channel->node >= doc->node_count || !channel->key_count || !channel->times || !channel->values) return "an animation moves nothing";
        }
    }
    return 0;
}

b8 asset_doc_finish(ASSET_DOC* doc, const char* source_name) {
    const char* mistake = mistake_find(doc);
    if (mistake) {
        PRINT_ERROR("'%s' is broken: %s.", source_name, mistake);
        return false;
    }
    char key[ASSET_KEY_MAX];
    KEYS_SET(doc->meshes, doc->mesh_count, "mesh:")
    KEYS_SET(doc->materials, doc->material_count, "mat:")
    KEYS_SET(doc->skeletons, doc->skeleton_count, "skel:")
    KEYS_SET(doc->animations, doc->animation_count, "anim:")
    for (u32 index = 0; index < doc->texture_count; ++index) {
        ASSET_DOC_TEXTURE* texture = &doc->textures[index];
        texture->key = "";
        if (!texture->bytes) continue;
        u32 same_before = 0;
        for (u32 i = 0; texture->name[0] && i < index; ++i) same_before += doc->textures[i].bytes && strcmp(doc->textures[i].name, texture->name) == 0;
        asset_key_make(key, "tex:", texture->name, index, same_before);
        texture->key = asset_doc_text(doc, key);
    }
    return true;
}
//END Finish

//START Normalize
static void vector_scale(f32* values, f32 scale) {
    for (u32 i = 0; i < 3; ++i) values[i] *= scale;
}

void asset_doc_normalize(ASSET_DOC* doc, f32 scale) {
    scale *= doc->meters_per_unit;
    if (scale != 1.0f) {
        // Everything that is a length. Joints then stay where they are on the mesh.
        for (u32 i = 0; i < doc->node_count; ++i) {
            vector_scale(doc->nodes[i].translation.elements, scale);
            vector_scale(&doc->nodes[i].matrix.data[12], scale);
        }
        for (u32 i = 0; i < doc->mesh_count; ++i) {
            for (u32 p = 0; p < doc->meshes[i].primitive_count; ++p) {
                ASSET_DOC_PRIMITIVE* primitive = &doc->meshes[i].primitives[p];
                for (u32 v = 0; v < primitive->vertex_count; ++v) vector_scale(primitive->positions[v].elements, scale);
            }
        }
        for (u32 i = 0; i < doc->skeleton_count; ++i) {
            for (u32 j = 0; j < doc->skeletons[i].joint_count; ++j) vector_scale(&doc->skeletons[i].inverse_binds[j].data[12], scale);
        }
        for (u32 i = 0; i < doc->animation_count; ++i) {
            for (u32 c = 0; c < doc->animations[i].channel_count; ++c) {
                const ASSET_DOC_CHANNEL* channel = &doc->animations[i].channels[c];
                const u64 count = channel->path == ANIMATION_PATH_TRANSLATION ? asset_doc_channel_value_count(channel) : 0;
                for (u64 v = 0; v < count; ++v) channel->values[v] *= scale;
            }
        }
        for (u32 i = 0; i < doc->camera_count; ++i) {
            doc->cameras[i].near_clip *= scale;
            doc->cameras[i].far_clip *= scale;
            if (doc->cameras[i].is_orthographic) doc->cameras[i].fov_y *= scale;
        }
        for (u32 i = 0; i < doc->light_count; ++i) doc->lights[i].range *= scale;
        doc->meters_per_unit = 1.0f;
    }

    if (doc->up_axis == ASSET_AXIS_Z && doc->node_count) {
        // A node above all others turns it, so that animations of the topmost ones stay right.
        ASSET_DOC_NODE* nodes = asset_doc_allocate(doc, sizeof(ASSET_DOC_NODE) * (doc->node_count + 1));
        nodes[0] = asset_doc_node_default();
        nodes[0].rotation = (Quaternion){{{-0.70710678f, 0.0f, 0.0f, 0.70710678f}}};
        for (u32 i = 0; i < doc->node_count; ++i) {
            nodes[i + 1] = doc->nodes[i];
            nodes[i + 1].parent = doc->nodes[i].parent == ASSET_DOC_NONE ? 0 : doc->nodes[i].parent + 1;
        }
        doc->nodes = nodes;
        ++doc->node_count;
        for (u32 i = 0; i < doc->skeleton_count; ++i) {
            for (u32 j = 0; j < doc->skeletons[i].joint_count; ++j) ++doc->skeletons[i].joints[j];
        }
        for (u32 i = 0; i < doc->animation_count; ++i) {
            for (u32 c = 0; c < doc->animations[i].channel_count; ++c) ++doc->animations[i].channels[c].node;
        }
    }
    doc->up_axis = ASSET_AXIS_Y;
}
//END Normalize

Matrice4 asset_doc_node_local(const ASSET_DOC_NODE* node) {
    if (node->has_matrix) return node->matrix;
    const Matrice4 turned = Matrice4_multiply(Matrice4_scale(node->scale), Quaternion_to_Matrice4(node->rotation));
    return Matrice4_multiply(turned, Matrice4_translation(node->translation));
}

Matrice4 asset_doc_node_world(const ASSET_DOC* doc, u32 node) {
    Matrice4 world = asset_doc_node_local(&doc->nodes[node]);
    for (u32 i = doc->nodes[node].parent; i != ASSET_DOC_NONE; i = doc->nodes[i].parent) {
        world = Matrice4_multiply(world, asset_doc_node_local(&doc->nodes[i]));
    }
    return world;
}

u64 asset_doc_channel_value_count(const ASSET_DOC_CHANNEL* channel) {
    const u64 components = channel->path == ANIMATION_PATH_ROTATION ? 4 : 3;
    return channel->key_count * components * (channel->interpolation == ANIMATION_INTERPOLATION_CUBIC ? 3 : 1);
}

b8 asset_import_texture_find(const ASSET_IMPORT_REQUEST* request, const char* name, char* out_path) {
    char path[VFS_PATH_MAX], file[VFS_PATH_MAX];
    if (snprintf(file, sizeof(file), "%s", name) >= (i32)sizeof(file)) return false;
    for (char* c = file; *c; ++c) {
        if (*c == '\\') *c = '/';
    }
    const char* model_end = strrchr(request->path, '/');
    const i32 folder_length = model_end ? (i32)(model_end - request->path) + 1 : 0;
    if (snprintf(path, sizeof(path), "%.*s%s", folder_length, request->path, file) < (i32)sizeof(path) && vfs_path_normalize(path, out_path, VFS_PATH_MAX)) {
        request->source_add(request->user, out_path, false);
        if (filesystem_exists(out_path)) return true;
    }

    const char* slash = strrchr(file, '/');
    const char* bare = slash ? slash + 1 : file;
    const char* dot = strrchr(bare, '.');
    const i32 length = dot ? (i32)(dot - bare) : (i32)strlen(bare);
    static const char* const extensions[] = {".tga", ".png", ".jpg", ".bmp"};  // In the order of the image loader.
    for (u32 i = 0; length && i < sizeof(extensions) / sizeof(extensions[0]); ++i) {
        if (snprintf(out_path, VFS_PATH_MAX, "res://textures/%.*s%s", length, bare, extensions[i]) >= VFS_PATH_MAX) continue;
        request->source_add(request->user, out_path, false);
        if (filesystem_exists(out_path)) return true;
    }
    snprintf(out_path, VFS_PATH_MAX, "%.*s", length, bare);
    return false;
}
