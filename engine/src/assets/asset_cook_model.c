// From an ASSET_DOC to the files that the engine loads.
#include "asset_cook_model.h"

#include "assets/asset_cook_texture.h"
#include "assets/asset_import.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "data_structures/darray.h"
#include "io/filesystem.h"
#include "math/geometry_utils.h"
#include "math/ymath.h"
#include "renderer/skinning.h"
#include "systems/geometry_system.h"

#include <stdio.h>
#include <string.h>

typedef struct COOK {
    const ASSET_COOK_MODEL* model;
    const char** textures;  // One per texture: what a material calls it.
    const char** materials;  // The same for materials.
    u32** joint_places;      // One list per skeleton: where each joint of the document is in the cooked one.
    LINEAR_ALLOCATOR arena;
    COOK_PART* parts;       // darray. Their bytes are darrays too.
    ASSET_MEMORY_FOOTPRINT textures_footprint;  // Of the pictures inside the model.
    const char** outputs;  // darray
} COOK;

//START Bytes
// Puts zeros behind a list until its size is a multiple of `alignment`.
static void bytes_align(u8** bytes, u32 alignment) {
    const u8 zero = 0;
    while (darray_length(*bytes) % alignment) darray_push(*bytes, zero);
}

// Returns where they begin.
static u32 bytes_add(u8** bytes, const void* added, u64 size) {
    bytes_align(bytes, 16);
    const u64 place = darray_length(*bytes);
    const u64 needed = place + size;
    if (needed > darray_capacity(*bytes)) {
        u8* bigger = darray_reserve(u8, needed * 2);
        memcpy(bigger, *bytes, place);
        darray_destroy(*bytes);
        *bytes = bigger;
    }
    if (size) memcpy(*bytes + place, added, size);
    darray_length_set(*bytes, needed);
    return (u32)place;
}

// The count and the list that a chunk begins with, for list_set() to fill.
static u8* chunk_begin(u32 count, u64 item_size) {
    u8* bytes = darray_reserve(u8, 32 + count * item_size);
    yzero_memory(bytes, 16 + count * item_size);
    memcpy(bytes, &count, sizeof(count));
    darray_length_set(bytes, 16 + count * item_size);
    return bytes;
}

static void list_set(u8* bytes, u32 index, const void* item, u64 item_size) {
    memcpy(bytes + 16 + index * item_size, item, item_size);
}

static const char* text_keep(COOK* cook, const char* text) {
    const u64 size = strlen(text) + 1;
    char* copy = linear_allocator_allocate_aligned(&cook->arena, size, 1);
    memcpy(copy, text, size);
    return copy;
}

static void part_add(COOK* cook, E_COOKED_CHUNK kind, const char* key, const char* name, u8* bytes, const ASSET_MEMORY_FOOTPRINT* footprint) {
    bytes_align(&bytes, 16);
    COOK_PART part = {.chunk = {.kind = (u32)kind}, .name = name, .bytes = bytes, .size = darray_length(bytes)};
    if (footprint) part.chunk.footprint = *footprint;
    if (key) part.chunk.id = cook->model->part_id(cook->model->user, key);
    darray_push(cook->parts, part);
}

static void output_add(COOK* cook, const char* path) {
    const char* kept = text_keep(cook, path);
    darray_push(cook->outputs, kept);
}
//END Bytes

//START Textures and materials
// A picture inside the model, which is cooked by a thread of its own.
typedef struct PICTURE {
    const COOK* cook;
    const ASSET_DOC_TEXTURE* texture;
    const char* path;       // Of the cooked file.
    const char* file_path;  // Of the picture as it is, or 0.
    ASSET_MEMORY_FOOTPRINT footprint;
    b8 is_cooked;
    b8 has_failed;
} PICTURE;

static void picture_write(void* user, u32 index) {
    PICTURE* picture = &((PICTURE*)user)[index];
    const ASSET_COOK_MODEL* model = picture->cook->model;
    const ASSET_DOC_TEXTURE* texture = picture->texture;
    const ASSET_COOK_TEXTURE cook = {.source_name = model->source_name, .bytes = texture->bytes, .size = texture->size,
                                     .header = {.target = model->target, .importer_version = model->importer_version, .id = model->id, .key = model->key}};
    // One that can't be read doesn't stop the model, which then shows its other textures.
    picture->is_cooked = asset_cook_texture_write(&cook, picture->path, &picture->footprint);
    picture->has_failed = picture->file_path && !filesystem_write_file(picture->file_path, texture->bytes, texture->size);
}

static b8 textures_write(COOK* cook) {
    const ASSET_COOK_MODEL* model = cook->model;
    const u32 count = model->doc->texture_count;
    PICTURE* pictures = linear_allocator_allocate_aligned(&cook->arena, sizeof(PICTURE) * (count + 1ULL), 8);
    u32 picture_count = 0;
    for (u32 i = 0; i < count; ++i) {
        const ASSET_DOC_TEXTURE* texture = &model->doc->textures[i];
        if (!texture->bytes) {
            cook->textures[i] = texture->path;
            continue;
        }
        char name[VFS_PATH_MAX], path[VFS_PATH_MAX];
        const ASSET_ID id = model->part_id(model->user, texture->key);
        asset_cooked_texture_name(id, name);
        cook->textures[i] = text_keep(cook, name);
        asset_cooked_path(id, ASSET_TYPE_TEXTURE, model->target, path);
        PICTURE picture = {.cook = cook, .texture = texture, .path = text_keep(cook, path)};
        // On the web, the cooked file has it inside.
        if (model->target != ASSET_TARGET_WEB) {
            snprintf(path, sizeof(path), "%s%s", name, texture->extension);
            picture.file_path = text_keep(cook, path);
        }
        pictures[picture_count++] = picture;
    }
    asset_cook_parallel(picture_count, picture_write, pictures);
    b8 result = true;
    for (u32 i = 0; i < picture_count; ++i) {
        const PICTURE* picture = &pictures[i];
        if (picture->is_cooked) {
            output_add(cook, picture->path);
            asset_footprint_add(&cook->textures_footprint, &picture->footprint);
        }
        if (picture->file_path) output_add(cook, picture->file_path);
        result = result && !picture->has_failed;
    }
    return result;
}

static void numbers_set(YTEXT* text, const char* key, const f32* numbers, const f32* defaults, u32 count) {
    if (memcmp(numbers, defaults, sizeof(f32) * count) == 0) return;
    if (count == 1) {
        ytext_set_f32(text, ytext_root(text), key, numbers[0]);
    } else {
        ytext_set_f32s(text, ytext_root(text), key, numbers, count);
    }
}

// Has to fit material_loader.h, which reads it.
static b8 material_write(COOK* cook, const ASSET_DOC_MATERIAL* material, const char* path) {
    static const char* const map_keys[MATERIAL_MAP_COUNT] = {"albedo_map", "metallic_roughness_map", "normal_map", "occlusion_map", "emissive_map"};
    ASSET_DOC_MATERIAL defaults = asset_doc_material_default();
    // Without these, a texture alone would change nothing.
    if (material->textures[MATERIAL_MAP_METALLIC_ROUGHNESS] != ASSET_DOC_NONE) defaults.metallic = 1.0f;
    if (material->textures[MATERIAL_MAP_EMISSIVE] != ASSET_DOC_NONE) defaults.emissive = (Vector3){{{1.0f, 1.0f, 1.0f}}};

    YTEXT* text = ytext_create();
    YTEXT_TABLE* root = ytext_root(text);
    numbers_set(text, "albedo", material->albedo.elements, defaults.albedo.elements, 4);
    numbers_set(text, "metallic", &material->metallic, &defaults.metallic, 1);
    numbers_set(text, "roughness", &material->roughness, &defaults.roughness, 1);
    numbers_set(text, "roughness_range", material->roughness_range.elements, defaults.roughness_range.elements, 2);
    numbers_set(text, "normal_scale", &material->normal_scale, &defaults.normal_scale, 1);
    numbers_set(text, "occlusion", &material->occlusion, &defaults.occlusion, 1);
    numbers_set(text, "emissive", material->emissive.elements, defaults.emissive.elements, 3);
    numbers_set(text, "emissive_strength", &material->emissive_strength, &defaults.emissive_strength, 1);
    numbers_set(text, "alpha_cutoff", &material->alpha_cutoff, &defaults.alpha_cutoff, 1);
    if (material->alpha != MATERIAL_ALPHA_OPAQUE) ytext_set_string(text, root, "alpha", material->alpha == MATERIAL_ALPHA_BLEND ? "blend" : "cutout");
    if (material->double_sided) ytext_set_b8(text, root, "double_sided", true);
    for (u32 i = 0; i < MATERIAL_MAP_COUNT; ++i) {
        const char* texture = material->textures[i] != ASSET_DOC_NONE ? cook->textures[material->textures[i]] : "";
        if (texture[0]) ytext_set_string(text, root, map_keys[i], texture);
    }
    const b8 result = ytext_save(text, path, 0);
    ytext_destroy(text);
    return result;
}

// What loads a material: its path without the extension, and also without the folder if it is that of all materials.
static const char* material_name(COOK* cook, const char* path) {
    static const char folder[] = "res://materials/";
    if (strncmp(path, folder, sizeof(folder) - 1) == 0) path += sizeof(folder) - 1;
    char* name = (char*)text_keep(cook, path);
    char* dot = strrchr(name, '.');
    if (dot && !strchr(dot, '/')) *dot = 0;
    return name;
}

static b8 materials_write(COOK* cook) {
    const ASSET_DOC* doc = cook->model->doc;
    if (!textures_write(cook)) return false;
    for (u32 i = 0; i < doc->material_count; ++i) {
        const ASSET_DOC_MATERIAL* material = &doc->materials[i];
        char path[VFS_PATH_MAX];
        YTEXT_ASSET other;
        if (asset_import_material_get(cook->model->import, material->key, &other)) {
            // By its ID it is found wherever it is moved.
            char name[8 + UUID_TEXT_SIZE] = "asset://";
            asset_id_to_string(other.id, name + 8);
            cook->materials[i] = asset_id_is_valid(other.id) ? text_keep(cook, name) : material_name(cook, other.path);
            continue;
        }
        asset_cooked_path(cook->model->part_id(cook->model->user, material->key), ASSET_TYPE_MATERIAL, cook->model->target, path);
        cook->materials[i] = material_name(cook, path);
        output_add(cook, path);
        ++cook->textures_footprint.material_count;
        if (!material_write(cook, material, path)) return false;
    }
    return true;
}
//END Textures and materials

//START Skeletons
static u32 joint_of_node(const ASSET_DOC_SKELETON* skeleton, u32 node) {
    for (u32 i = 0; i < skeleton->joint_count; ++i) {
        if (skeleton->joints[i] == node) return i;
    }
    return ASSET_DOC_NONE;
}

static void joint_make(const ASSET_DOC* doc, const ASSET_DOC_SKELETON* skeleton, u32 index, const u32* places, COOKED_JOINT* out) {
    const ASSET_DOC_NODE* node = &doc->nodes[skeleton->joints[index]];
    SKELETON_JOINT* joint = &out->joint;
    out->node = skeleton->joints[index];
    snprintf(joint->name, sizeof(joint->name), "%s", node->name[0] ? node->name : "joint");

    // The nearest node above it that is a joint too, and what the nodes in between do.
    joint->parent = -1;
    joint->parent_offset = Matrice4_identity();
    for (u32 i = node->parent; i != ASSET_DOC_NONE; i = doc->nodes[i].parent) {
        const u32 parent = joint_of_node(skeleton, i);
        if (parent != ASSET_DOC_NONE) {
            joint->parent = (i32)places[parent];
            break;
        }
        joint->parent_offset = Matrice4_multiply(joint->parent_offset, asset_doc_node_local(&doc->nodes[i]));
    }
    joint->translation = Vector3_zero();
    joint->rotation = Quaternion_identity();
    joint->scale = Vector3_one();
    if (node->has_matrix) {
        // Such a node can't be animated, so its matrix can be part of the offset.
        joint->parent_offset = Matrice4_multiply(node->matrix, joint->parent_offset);
    } else {
        joint->translation = node->translation;
        joint->rotation = node->rotation;
        joint->scale = node->scale;
    }
    joint->inverse_bind = skeleton->inverse_binds[index];
}

static void skeletons_make(COOK* cook) {
    const ASSET_DOC* doc = cook->model->doc;
    for (u32 s = 0; s < doc->skeleton_count; ++s) {
        const ASSET_DOC_SKELETON* skeleton = &doc->skeletons[s];
        u32* places = linear_allocator_allocate_aligned(&cook->arena, sizeof(u32) * skeleton->joint_count, 4);
        cook->joint_places[s] = places;
        u8* bytes = chunk_begin(skeleton->joint_count, sizeof(COOKED_JOINT));
        // Nodes come after their parents, so joints do too in the order of their nodes.
        for (u32 i = 0; i < skeleton->joint_count; ++i) {
            places[i] = 0;
            for (u32 j = 0; j < skeleton->joint_count; ++j) {
                places[i] += skeleton->joints[j] < skeleton->joints[i] || (skeleton->joints[j] == skeleton->joints[i] && j < i);
            }
        }
        for (u32 i = 0; i < skeleton->joint_count; ++i) {
            COOKED_JOINT joint;
            yzero_memory(&joint, sizeof(joint));
            joint_make(doc, skeleton, i, places, &joint);
            list_set(bytes, places[i], &joint, sizeof(joint));
        }
        u32 socket_count = 0U;
        if (cook->model->import) {
            ASSET_IMPORT_SOCKET* import_sockets = yallocate_aligned(sizeof(ASSET_IMPORT_SOCKET) * ASSET_SOCKETS_MAX, 8, MEMORY_TAG_RESOURCE);
            const u32 raw_count = import_sockets ? asset_import_sockets_get(cook->model->import, skeleton->key, import_sockets) : 0U;
            SKELETON_SOCKET resolved[ASSET_SOCKETS_MAX];
            for (u32 i = 0; i < raw_count; ++i) {
                u32 found_joint = COOKED_NONE;
                for (u32 j = 0; j < skeleton->joint_count; ++j) {
                    const COOKED_JOINT* cj = (const COOKED_JOINT*)(bytes + 16 + places[j] * sizeof(COOKED_JOINT));
                    if (strcmp(cj->joint.name, import_sockets[i].joint) == 0) {
                        found_joint = places[j];
                        break;
                    }
                }
                if (found_joint == COOKED_NONE) {
                    PRINT_WARNING("'%s': socket '%s' references unknown joint '%s'.", cook->model->source_name, import_sockets[i].name, import_sockets[i].joint);
                    continue;
                }
                SKELETON_SOCKET s = {
                    .joint = found_joint,
                    .position = import_sockets[i].position,
                    .rotation = import_sockets[i].rotation,
                    .scale = import_sockets[i].scale,
                };
                snprintf(s.name, sizeof(s.name), "%s", import_sockets[i].name);
                resolved[socket_count++] = s;
            }
            if (import_sockets) yfree(import_sockets);
            if (socket_count) {
                const u32 head[2] = {socket_count, bytes_add(&bytes, resolved, sizeof(SKELETON_SOCKET) * socket_count)};
                memcpy(bytes + sizeof(u32), head, sizeof(head));
            }
        }
        const ASSET_MEMORY_FOOTPRINT footprint = {
            .cpu_persistent_bytes = sizeof(SKELETON) + sizeof(SKELETON_JOINT) * (u64)skeleton->joint_count + sizeof(SKELETON_SOCKET) * (u64)socket_count,
            .skeleton_count = 1,
            .bone_count = skeleton->joint_count};
        part_add(cook, COOKED_CHUNK_SKELETON, skeleton->key, skeleton->name, bytes, &footprint);
    }
}

// What the .import file says about them.
static u32 events_add(const COOK* cook, const ASSET_DOC_ANIMATION* animation, u8** bytes) {
    ANIMATION_EVENT* events = yallocate_aligned(sizeof(ANIMATION_EVENT) * ASSET_EVENTS_MAX, 8, MEMORY_TAG_RESOURCE);
    const u32 count = asset_import_events_get(cook->model->import, animation->key, events);
    f32 duration = 0.0f;
    for (u32 i = 0; i < animation->channel_count; ++i) if (animation->channels[i].key_count) duration = YMAX(duration, animation->channels[i].times[animation->channels[i].key_count - 1]);
    for (u32 i = 0; i < count; ++i) {
        if (events[i].time <= duration) continue;
        PRINT_WARNING("'%s': an event of '%s' is at %.3f s, but the animation ends at %.3f s. It is moved there.", cook->model->source_name, animation->name, (f64)events[i].time, (f64)duration);
        events[i].time = duration;
    }
    if (count) {
        const u32 head[2] = {count, bytes_add(bytes, events, sizeof(ANIMATION_EVENT) * count)};
        memcpy(*bytes + sizeof(u32), head, sizeof(head));
    }
    yfree(events);
    return count;
}

static void animations_make(COOK* cook) {
    const ASSET_DOC* doc = cook->model->doc;
    for (u32 a = 0; a < doc->animation_count; ++a) {
        const ASSET_DOC_ANIMATION* animation = &doc->animations[a];
        u8* bytes = chunk_begin(animation->channel_count, sizeof(COOKED_CHANNEL));
        u32 other_count = 0;
        ASSET_MEMORY_FOOTPRINT footprint = {.cpu_persistent_bytes = sizeof(ANIMATION_CLIP) + sizeof(ANIMATION_CHANNEL) * (u64)animation->channel_count};
        for (u32 i = 0; i < animation->channel_count; ++i) {
            const ASSET_DOC_CHANNEL* source = &animation->channels[i];
            COOKED_CHANNEL channel = {.node = source->node, .path = source->path, .interpolation = source->interpolation, .key_count = source->key_count};
            channel.times = bytes_add(&bytes, source->times, sizeof(f32) * source->key_count);
            channel.values = bytes_add(&bytes, source->values, sizeof(f32) * asset_doc_channel_value_count(source));
            list_set(bytes, i, &channel, sizeof(channel));
            b8 is_joint = false;
            for (u32 s = 0; s < doc->skeleton_count; ++s) is_joint = is_joint || joint_of_node(&doc->skeletons[s], source->node) != ASSET_DOC_NONE;
            other_count += !is_joint;
            if (is_joint) footprint.cpu_persistent_bytes += sizeof(f32) * (source->key_count + asset_doc_channel_value_count(source));
        }
        if (other_count) PRINT_WARNING("'%s': animation '%s' also moves %u things that aren't joints, which stay still for now.", cook->model->source_name, animation->name, other_count);
        footprint.cpu_persistent_bytes += sizeof(ANIMATION_EVENT) * (u64)events_add(cook, animation, &bytes);
        part_add(cook, COOKED_CHUNK_ANIMATION, animation->key, animation->name, bytes, &footprint);
    }
}
//END Skeletons

//START Meshes
// Weights that are 1 together, with joints in the order of the cooked skeleton.
static SKIN_VERTEX skin_vertex_make(const ASSET_DOC_PRIMITIVE* primitive, u32 vertex, const u32* places) {
    const u16* joints = &primitive->joints[vertex * SKIN_JOINTS_PER_VERTEX];
    const f32* weights = &primitive->weights[vertex * SKIN_JOINTS_PER_VERTEX];
    SKIN_VERTEX skin = {0};
    f32 sum = 0.0f;
    for (u32 i = 0; i < SKIN_JOINTS_PER_VERTEX; ++i) sum += weights[i] > 0.0f ? weights[i] : 0.0f;
    for (u32 i = 0; i < SKIN_JOINTS_PER_VERTEX; ++i) {
        if (weights[i] <= 0.0f) continue;
        skin.joints[i] = (u16)places[joints[i]];
        skin.weights[i] = weights[i] / sum;
    }
    // A vertex that no joint holds would collapse into the origin.
    if (sum <= 0.0f) skin.weights[0] = 1.0f;
    return skin;
}

static void primitive_make(COOK* cook, const ASSET_DOC_PRIMITIVE* source, const u32* places, u8** bytes, COOKED_PRIMITIVE* out, ASSET_MEMORY_FOOTPRINT* footprint) {
    // One vertex for each corner of a triangle first, then the same ones are put together.
    const u32 count = source->indices ? source->index_count : source->vertex_count;
    Vertex3D* corners = yallocate_aligned(sizeof(Vertex3D) * (u64)count, 16, MEMORY_TAG_RESOURCE);
    u32* indices = yallocate_aligned(sizeof(u32) * (u64)count, 16, MEMORY_TAG_RESOURCE);
    SKIN_VERTEX* skin = source->joints && places ? yallocate_aligned(sizeof(SKIN_VERTEX) * (u64)count, 16, MEMORY_TAG_RESOURCE) : 0;
    // Zeros, so that a tangent, which comes later, doesn't keep vertices apart.
    yzero_memory(corners, sizeof(Vertex3D) * (u64)count);
    for (u32 i = 0; i < count; ++i) {
        const u32 v = source->indices ? source->indices[i] : i;
        Vertex3D* corner = &corners[i];
        indices[i] = i;
        corner->position = source->positions[v];
        if (source->normals) corner->normal = source->normals[v];
        if (source->uvs[0]) corner->texcoord = source->uvs[0][v];
        // Shaders don't use source->colors yet.
        corner->color = Vector4_one();
        if (skin) skin[i] = skin_vertex_make(source, v, places);
        for (u32 c = 0; c < 3; ++c) {
            const f32 value = corner->position.elements[c];
            if (i == 0 || value < out->min[c]) out->min[c] = value;
            if (i == 0 || value > out->max[c]) out->max[c] = value;
        }
    }
    // Flat ones, as no corner belongs to two triangles yet.
    if (!source->normals) geometry_generate_normals(count, corners, count, indices);

    Vertex3D* vertices = 0;
    SKIN_VERTEX* vertex_skin = 0;
    u32 vertex_count = 0;
    geometry_deduplicate_vertices(count, corners, count, indices, &vertex_count, &vertices, skin, &vertex_skin);
    geometry_generate_tangents(vertex_count, vertices, count, indices);
    out->vertex_count = vertex_count;
    out->index_count = count;
    out->vertices = bytes_add(bytes, vertices, sizeof(Vertex3D) * (u64)vertex_count);
    if (vertex_skin) out->skin = bytes_add(bytes, vertex_skin, sizeof(SKIN_VERTEX) * (u64)vertex_count);
    out->indices = bytes_add(bytes, indices, sizeof(u32) * (u64)count);
    ++footprint->geometry_count;
    footprint->gpu_vertex_bytes += sizeof(Vertex3D) * (u64)vertex_count;
    footprint->gpu_index_bytes += sizeof(u32) * (u64)count;
    if (vertex_skin) footprint->gpu_skinning_bytes += sizeof(SKIN_SOURCE_VERTEX) * (u64)vertex_count;
    const char* material = source->material != ASSET_DOC_NONE ? cook->materials[source->material] : "default";
    out->material = bytes_add(bytes, material, strlen(material) + 1);
    const char* slot = source->material != ASSET_DOC_NONE ? cook->model->doc->materials[source->material].key : "";
    out->slot = bytes_add(bytes, slot, strlen(slot) + 1);
    if (vertices) yfree(vertices);
    if (vertex_skin) yfree(vertex_skin);
    if (skin) yfree(skin);
    yfree(indices);
    yfree(corners);
}

// What the loader makes of a mesh for the GPU.
static u64 mesh_scratch(const ASSET_MEMORY_FOOTPRINT* mesh, b8 is_skinned) {
    return sizeof(GEOMETRY_CONFIG) * (u64)mesh->geometry_count + mesh->gpu_vertex_bytes + mesh->gpu_index_bytes +
           (is_skinned ? mesh->gpu_skinning_bytes / sizeof(SKIN_SOURCE_VERTEX) * sizeof(SKIN_VERTEX) : 0);
}

static void meshes_make(COOK* cook) {
    const ASSET_DOC* doc = cook->model->doc;
    for (u32 m = 0; m < doc->mesh_count; ++m) {
        const ASSET_DOC_MESH* mesh = &doc->meshes[m];
        u32 skeleton = ASSET_DOC_NONE;
        for (u32 i = 0; i < doc->node_count; ++i) {
            const ASSET_DOC_NODE* node = &doc->nodes[i];
            if (node->mesh != m || node->skeleton == ASSET_DOC_NONE) continue;
            if (skeleton == ASSET_DOC_NONE) skeleton = node->skeleton;
            if (skeleton != node->skeleton) PRINT_WARNING("'%s': mesh '%s' is moved by several skeletons. Only the first one can be used.", cook->model->source_name, mesh->name);
        }
        u8* bytes = chunk_begin(mesh->primitive_count, sizeof(COOKED_PRIMITIVE));
        ASSET_MEMORY_FOOTPRINT footprint = {0};
        for (u32 p = 0; p < mesh->primitive_count; ++p) {
            const ASSET_DOC_PRIMITIVE* source = &mesh->primitives[p];
            if (skeleton != ASSET_DOC_NONE && !source->joints) PRINT_WARNING("'%s': a part of mesh '%s' has no joints, although a skeleton moves it.", cook->model->source_name, mesh->name);
            COOKED_PRIMITIVE primitive = {0};
            primitive_make(cook, source, skeleton != ASSET_DOC_NONE ? cook->joint_places[skeleton] : 0, &bytes, &primitive, &footprint);
            list_set(bytes, p, &primitive, sizeof(primitive));
        }
        footprint.cpu_load_scratch_bytes = mesh_scratch(&footprint, footprint.gpu_skinning_bytes != 0);
        part_add(cook, COOKED_CHUNK_MESH, mesh->key, mesh->name[0] ? mesh->name : "Unnamed Mesh", bytes, &footprint);
    }
}
//END Meshes

//START Files
static u32 place_or_none(u32 index) {
    return index == ASSET_DOC_NONE ? COOKED_NONE : index;
}

static void nodes_make(COOK* cook, char** texts) {
    const ASSET_DOC* doc = cook->model->doc;
    u8* bytes = chunk_begin(doc->node_count, sizeof(COOKED_NODE));
    for (u32 i = 0; i < doc->node_count; ++i) {
        const ASSET_DOC_NODE* source = &doc->nodes[i];
        COOKED_NODE node = {.parent = place_or_none(source->parent), .mesh = place_or_none(source->mesh), .skeleton = place_or_none(source->skeleton), .name = asset_cook_text_add(texts, source->name)};
        node.flags = (source->has_matrix ? COOKED_NODE_MATRIX : 0) | (source->is_hidden ? COOKED_NODE_HIDDEN : 0) | (source->is_outside ? COOKED_NODE_OUTSIDE : 0);
        memcpy(node.matrix, source->matrix.data, sizeof(node.matrix));
        memcpy(node.translation, source->translation.elements, sizeof(node.translation));
        memcpy(node.rotation, source->rotation.elements, sizeof(node.rotation));
        memcpy(node.scale, source->scale.elements, sizeof(node.scale));
        list_set(bytes, i, &node, sizeof(node));
    }
    part_add(cook, COOKED_CHUNK_NODES, 0, "", bytes, 0);
}

static b8 node_is_drawn(const ASSET_DOC* doc, const ASSET_DOC_NODE* node) {
    for (;; node = &doc->nodes[node->parent]) {
        if (node->is_hidden || node->is_outside) return false;
        if (node->parent == ASSET_DOC_NONE) return true;
    }
}

// What asset_cooked_model_load() makes of it, and the pictures and materials.
static ASSET_MEMORY_FOOTPRINT footprint_make(const COOK* cook) {
    const ASSET_DOC* doc = cook->model->doc;
    ASSET_MEMORY_FOOTPRINT result = {0};
    // Parts are in the order nodes, skeletons, meshes, animations.
    const COOK_PART *skeletons = cook->parts + 1, *meshes = skeletons + doc->skeleton_count, *animations = meshes + doc->mesh_count;
    u32 skeleton = ASSET_DOC_NONE;
    for (u32 i = 0; skeleton == ASSET_DOC_NONE && i < doc->node_count; ++i) {
        if (doc->nodes[i].mesh != ASSET_DOC_NONE && node_is_drawn(doc, &doc->nodes[i])) skeleton = doc->nodes[i].skeleton;
    }
    u64 scratch = sizeof(Matrice4) * (u64)doc->node_count;
    for (u32 m = 0; m < doc->mesh_count; ++m) {
        // Each place where it is shown is a geometry of its own. The bound vertices are shared.
        ASSET_MEMORY_FOOTPRINT mesh = meshes[m].chunk.footprint;
        const u64 skinning_bytes = mesh.gpu_skinning_bytes;
        b8 is_bound = false;
        for (u32 i = 0; i < doc->node_count; ++i) {
            const ASSET_DOC_NODE* node = &doc->nodes[i];
            if (node->mesh != m || !node_is_drawn(doc, node)) continue;
            const b8 is_skinned = skinning_bytes && node->skeleton != ASSET_DOC_NONE && node->skeleton == skeleton;
            scratch += mesh_scratch(&meshes[m].chunk.footprint, is_skinned);
            mesh.gpu_skinning_bytes = is_skinned && !is_bound ? skinning_bytes : 0;
            is_bound = is_bound || is_skinned;
            asset_footprint_add(&result, &mesh);
        }
    }
    if (result.gpu_skinning_bytes) {
        asset_footprint_add(&result, &skeletons[skeleton].chunk.footprint);
        for (u32 a = 0; a < doc->animation_count; ++a) asset_footprint_add(&result, &animations[a].chunk.footprint);
    }
    result.cpu_load_scratch_bytes = scratch;
    return result;
}

static Matrice4 node_local_get(const ASSET_DOC_NODE* node) {
    if (node->has_matrix) return node->matrix;
    return Matrice4_multiply(Matrice4_multiply(Matrice4_scale(node->scale), Quaternion_to_Matrice4(node->rotation)), Matrice4_translation(node->translation));
}

static Vector3 point_move(const Matrice4* matrix, Vector3 p) {
    const f32* m = matrix->data;
    Vector3 result;
    for (u32 i = 0; i < 3; ++i) result.elements[i] = p.x * m[i] + p.y * m[4 + i] + p.z * m[8 + i] + m[12 + i];
    return result;
}

// Around all that asset_cooked_model_load() makes of it, with the skeleton as it rests.
static void box_make(const COOK* cook, COOKED_HEADER* header) {
    const ASSET_DOC* doc = cook->model->doc;
    if (!doc->node_count) return;
    const COOK_PART *skeletons = cook->parts + 1, *meshes = skeletons + doc->skeleton_count;
    Matrice4* worlds = yallocate_aligned(sizeof(Matrice4) * doc->node_count, 16, MEMORY_TAG_RESOURCE);
    u32 skeleton = ASSET_DOC_NONE;
    for (u32 i = 0; i < doc->node_count; ++i) {
        const ASSET_DOC_NODE* node = &doc->nodes[i];
        const Matrice4 local = node_local_get(node);
        worlds[i] = node->parent == ASSET_DOC_NONE ? local : Matrice4_multiply(local, worlds[node->parent]);
        if (skeleton == ASSET_DOC_NONE && node->mesh != ASSET_DOC_NONE && node_is_drawn(doc, node)) skeleton = node->skeleton;
    }
    Matrice4* skin_matrices = 0;
    if (skeleton != ASSET_DOC_NONE) {
        const COOKED_JOINT* joints = (const COOKED_JOINT*)(skeletons[skeleton].bytes + 16);
        const u32 joint_count = doc->skeletons[skeleton].joint_count;
        skin_matrices = yallocate_aligned(sizeof(Matrice4) * (joint_count + 1ULL), 16, MEMORY_TAG_RESOURCE);
        for (u32 i = 0; i < joint_count; ++i) skin_matrices[i] = Matrice4_multiply(joints[i].joint.inverse_bind, worlds[joints[i].node]);
    }
    b8 is_empty = true;
    for (u32 i = 0; i < doc->node_count; ++i) {
        const ASSET_DOC_NODE* node = &doc->nodes[i];
        if (node->mesh == ASSET_DOC_NONE || !node_is_drawn(doc, node)) continue;
        const u8* bytes = meshes[node->mesh].bytes;
        const COOKED_PRIMITIVE* primitives = (const COOKED_PRIMITIVE*)(bytes + 16);
        for (u32 p = 0; p < *(const u32*)bytes; ++p) {
            const Vertex3D* vertices = (const Vertex3D*)(bytes + primitives[p].vertices);
            const b8 is_skinned = primitives[p].skin && skin_matrices && node->skeleton == skeleton;
            const SKIN_VERTEX* skin = is_skinned ? (const SKIN_VERTEX*)(bytes + primitives[p].skin) : 0;
            for (u32 v = 0; v < primitives[p].vertex_count; ++v) {
                Vector3 point = skin ? Vector3_zero() : point_move(&worlds[i], vertices[v].position);
                for (u32 j = 0; skin && j < SKIN_JOINTS_PER_VERTEX; ++j) {
                    if (skin[v].weights[j] > 0.0f) point = Vector3_add(point, Vector3_multiply_scalar(point_move(&skin_matrices[skin[v].joints[j]], vertices[v].position), skin[v].weights[j]));
                }
                for (u32 axis = 0; axis < 3; ++axis) {
                    header->box_min[axis] = is_empty ? point.elements[axis] : YMIN(header->box_min[axis], point.elements[axis]);
                    header->box_max[axis] = is_empty ? point.elements[axis] : YMAX(header->box_max[axis], point.elements[axis]);
                }
                is_empty = false;
            }
        }
    }
    if (skin_matrices) yfree(skin_matrices);
    yfree(worlds);
}

/**
 * @param texts The names of nodes. Gets the others. Destroyed here.
 * @param is_whole With the sources, the outputs and empty chunks for the parts that have their own file.
 */
static b8 file_write(COOK* cook, const char* path, const COOK_PART* parts, u32 part_count, char* texts, b8 is_whole) {
    const ASSET_COOK_MODEL* model = cook->model;
    COOK_PART* written = yallocate_aligned(sizeof(COOK_PART) * (part_count + 1ULL), 8, MEMORY_TAG_RESOURCE);
    ASSET_COOK_FILE file = {
        .header = {.resource = {.resource_type = RESOURCE_TYPE_MESH}, .target = model->target, .importer_version = model->importer_version, .id = model->id, .key = model->key, .chunk_count = part_count},
        .sources = model->sources, .source_texts = model->source_texts, .outputs = cook->outputs, .parts = written, .texts = &texts};
    for (u32 i = 0; i < part_count; ++i) {
        written[i] = parts[i];
        if (is_whole && model->has_separate_parts && parts[i].chunk.kind != COOKED_CHUNK_NODES) written[i].size = 0;
    }
    if (is_whole) {
        file.header.source_count = model->source_count;
        file.header.output_count = (u32)darray_length(cook->outputs);
        file.header.footprint = footprint_make(cook);
        // The files of its parts are read too.
        for (u32 i = 0; i < part_count; ++i) file.header.footprint.cpu_load_scratch_bytes += parts[i].size - written[i].size;
        const u64 scratch = file.header.footprint.cpu_load_scratch_bytes;
        asset_footprint_add(&file.header.footprint, &cook->textures_footprint);
        file.header.footprint.cpu_load_scratch_bytes = scratch;
        box_make(cook, &file.header);
    } else {
        file.header.footprint = parts[0].chunk.footprint;
    }
    const b8 result = asset_cook_file_write(&file, path);
    yfree(written);
    darray_destroy(texts);
    return result;
}

b8 asset_cook_model_write(const ASSET_COOK_MODEL* model, const char* path) {
    const ASSET_DOC* doc = model->doc;
    COOK cook = {.model = model, .parts = darray_create(COOK_PART), .outputs = darray_create(const char*)};
    linear_allocator_create_growable(64 * 1024, 64 * 1024, &cook.arena);
    cook.textures = linear_allocator_allocate_aligned(&cook.arena, sizeof(char*) * (doc->texture_count + 1ULL), 8);
    cook.materials = linear_allocator_allocate_aligned(&cook.arena, sizeof(char*) * (doc->material_count + 1ULL), 8);
    cook.joint_places = linear_allocator_allocate_aligned(&cook.arena, sizeof(u32*) * (doc->skeleton_count + 1ULL), 8);

    char* texts = asset_cook_texts_create();
    b8 result = materials_write(&cook);
    if (result) {
        nodes_make(&cook, &texts);
        skeletons_make(&cook);
        meshes_make(&cook);
        animations_make(&cook);
    }
    const u32 part_count = (u32)darray_length(cook.parts);
    for (u32 i = 0; result && model->has_separate_parts && i < part_count; ++i) {
        if (cook.parts[i].chunk.kind == COOKED_CHUNK_NODES) continue;
        char part_path[VFS_PATH_MAX];
        asset_cooked_path(cook.parts[i].chunk.id, ASSET_TYPE_MESH, model->target, part_path);
        output_add(&cook, part_path);
        result = file_write(&cook, part_path, &cook.parts[i], 1, asset_cook_texts_create(), false);
    }
    if (result) {
        result = file_write(&cook, path, cook.parts, part_count, texts, true);
    } else {
        darray_destroy(texts);
    }
    if (!result) PRINT_ERROR("The cooked files of '%s' can't be written.", model->source_name);
    for (u32 i = 0; i < part_count; ++i) darray_destroy((void*)cook.parts[i].bytes);
    darray_destroy(cook.parts);
    darray_destroy(cook.outputs);
    linear_allocator_destroy(&cook.arena);
    return result;
}
//END Files
