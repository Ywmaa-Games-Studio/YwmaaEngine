// From an ASSET_DOC to the files that the engine loads.
#include "asset_cook_model.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "data_structures/darray.h"
#include "io/filesystem.h"
#include "math/geometry_utils.h"
#include "math/ymath.h"

#include <stdio.h>
#include <string.h>

typedef struct PART {
    COOKED_CHUNK chunk;
    const char* name;
    u8* bytes;  // darray
} PART;

typedef struct COOK {
    const ASSET_COOK_MODEL* model;
    const char** textures;  // One per texture: what a material calls it.
    const char** materials;  // The same for materials.
    u32** joint_places;      // One list per skeleton: where each joint of the document is in the cooked one.
    LINEAR_ALLOCATOR arena;
    PART* parts;           // darray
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

static void part_add(COOK* cook, E_COOKED_CHUNK kind, const char* key, const char* name, u8* bytes) {
    bytes_align(&bytes, 16);
    PART part = {.chunk = {.kind = (u32)kind}, .name = name, .bytes = bytes};
    if (key) part.chunk.id = cook->model->part_id(cook->model->user, key);
    darray_push(cook->parts, part);
}

static void output_add(COOK* cook, const char* path) {
    const char* kept = text_keep(cook, path);
    darray_push(cook->outputs, kept);
}
//END Bytes

//START Textures and materials
static b8 texture_write(COOK* cook, u32 index) {
    const ASSET_DOC_TEXTURE* texture = &cook->model->doc->textures[index];
    if (!texture->bytes) {
        cook->textures[index] = texture->path;
        return true;
    }
    char path[VFS_PATH_MAX], file[VFS_PATH_MAX];
    asset_cooked_path(cook->model->part_id(cook->model->user, texture->key), ASSET_TYPE_TEXTURE, cook->model->target, path);
    cook->textures[index] = text_keep(cook, path);
    snprintf(file, sizeof(file), "%s%s", path, texture->extension);
    output_add(cook, file);
    return filesystem_write_file(file, texture->bytes, texture->size);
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
    for (u32 i = 0; i < doc->texture_count; ++i) {
        if (!texture_write(cook, i)) return false;
    }
    for (u32 i = 0; i < doc->material_count; ++i) {
        const ASSET_DOC_MATERIAL* material = &doc->materials[i];
        char path[VFS_PATH_MAX], key[512];
        snprintf(key, sizeof(key), "%s.material", material->key);
        const char* other = ytext_get_string(cook->model->overrides, key, 0);
        if (other) {
            cook->materials[i] = material_name(cook, other);
            continue;
        }
        asset_cooked_path(cook->model->part_id(cook->model->user, material->key), ASSET_TYPE_MATERIAL, cook->model->target, path);
        cook->materials[i] = material_name(cook, path);
        output_add(cook, path);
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
        part_add(cook, COOKED_CHUNK_SKELETON, skeleton->key, skeleton->name, bytes);
    }
}

static void animations_make(COOK* cook) {
    const ASSET_DOC* doc = cook->model->doc;
    for (u32 a = 0; a < doc->animation_count; ++a) {
        const ASSET_DOC_ANIMATION* animation = &doc->animations[a];
        u8* bytes = chunk_begin(animation->channel_count, sizeof(COOKED_CHANNEL));
        u32 other_count = 0;
        for (u32 i = 0; i < animation->channel_count; ++i) {
            const ASSET_DOC_CHANNEL* source = &animation->channels[i];
            COOKED_CHANNEL channel = {.node = source->node, .path = source->path, .interpolation = source->interpolation, .key_count = source->key_count};
            channel.times = bytes_add(&bytes, source->times, sizeof(f32) * source->key_count);
            channel.values = bytes_add(&bytes, source->values, sizeof(f32) * asset_doc_channel_value_count(source));
            list_set(bytes, i, &channel, sizeof(channel));
            b8 is_joint = false;
            for (u32 s = 0; s < doc->skeleton_count; ++s) is_joint = is_joint || joint_of_node(&doc->skeletons[s], source->node) != ASSET_DOC_NONE;
            other_count += !is_joint;
        }
        if (other_count) PRINT_WARNING("'%s': animation '%s' also moves %u things that aren't joints, which stay still for now.", cook->model->source_name, animation->name, other_count);
        part_add(cook, COOKED_CHUNK_ANIMATION, animation->key, animation->name, bytes);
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

static void primitive_make(COOK* cook, const ASSET_DOC_PRIMITIVE* source, const u32* places, u8** bytes, COOKED_PRIMITIVE* out) {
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
    const char* material = source->material != ASSET_DOC_NONE ? cook->materials[source->material] : "default";
    out->material = bytes_add(bytes, material, strlen(material) + 1);
    if (vertices) yfree(vertices);
    if (vertex_skin) yfree(vertex_skin);
    if (skin) yfree(skin);
    yfree(indices);
    yfree(corners);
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
        for (u32 p = 0; p < mesh->primitive_count; ++p) {
            const ASSET_DOC_PRIMITIVE* source = &mesh->primitives[p];
            if (skeleton != ASSET_DOC_NONE && !source->joints) PRINT_WARNING("'%s': a part of mesh '%s' has no joints, although a skeleton moves it.", cook->model->source_name, mesh->name);
            COOKED_PRIMITIVE primitive = {0};
            primitive_make(cook, source, skeleton != ASSET_DOC_NONE ? cook->joint_places[skeleton] : 0, &bytes, &primitive);
            list_set(bytes, p, &primitive, sizeof(primitive));
        }
        part_add(cook, COOKED_CHUNK_MESH, mesh->key, mesh->name[0] ? mesh->name : "Unnamed Mesh", bytes);
    }
}
//END Meshes

//START Files
static u32 place_or_none(u32 index) {
    return index == ASSET_DOC_NONE ? COOKED_NONE : index;
}

static u32 text_add(char** texts, const char* text) {
    if (!text[0]) return 0;
    const u32 place = (u32)darray_length(*texts);
    do {
        const char c = *text;
        darray_push(*texts, c);
    } while (*text++);
    return place;
}

static void nodes_make(COOK* cook, char** texts) {
    const ASSET_DOC* doc = cook->model->doc;
    u8* bytes = chunk_begin(doc->node_count, sizeof(COOKED_NODE));
    for (u32 i = 0; i < doc->node_count; ++i) {
        const ASSET_DOC_NODE* source = &doc->nodes[i];
        COOKED_NODE node = {.parent = place_or_none(source->parent), .mesh = place_or_none(source->mesh), .skeleton = place_or_none(source->skeleton), .name = text_add(texts, source->name)};
        node.flags = (source->has_matrix ? COOKED_NODE_MATRIX : 0) | (source->is_hidden ? COOKED_NODE_HIDDEN : 0) | (source->is_outside ? COOKED_NODE_OUTSIDE : 0);
        memcpy(node.matrix, source->matrix.data, sizeof(node.matrix));
        memcpy(node.translation, source->translation.elements, sizeof(node.translation));
        memcpy(node.rotation, source->rotation.elements, sizeof(node.rotation));
        memcpy(node.scale, source->scale.elements, sizeof(node.scale));
        list_set(bytes, i, &node, sizeof(node));
    }
    part_add(cook, COOKED_CHUNK_NODES, 0, "", bytes);
}

/**
 * @param texts The names of nodes. Gets the others. Destroyed here.
 * @param is_whole With the sources, the outputs and empty chunks for the parts that have their own file.
 */
static b8 file_write(COOK* cook, const char* path, const PART* parts, u32 part_count, char* texts, b8 is_whole) {
    const ASSET_COOK_MODEL* model = cook->model;
    COOKED_HEADER header = {
        .resource = {.magic_number = RESOURCE_MAGIC, .resource_type = RESOURCE_TYPE_MESH, .version = ASSET_COOKED_VERSION},
        .target = model->target, .importer_version = model->importer_version, .id = model->id, .key = model->key, .chunk_count = part_count};
    if (is_whole) {
        header.source_count = model->source_count;
        header.output_count = (u32)darray_length(cook->outputs);
    }
    COOKED_SOURCE* sources = darray_reserve(COOKED_SOURCE, header.source_count + 1);
    for (u32 i = 0; i < header.source_count; ++i) {
        COOKED_SOURCE source = model->sources[i];
        source.path = text_add(&texts, model->source_texts + source.path);
        darray_push(sources, source);
    }
    u32* outputs = darray_reserve(u32, header.output_count + 1);
    for (u32 i = 0; i < header.output_count; ++i) {
        const u32 place = text_add(&texts, cook->outputs[i]);
        darray_push(outputs, place);
    }
    COOKED_CHUNK* chunks = darray_reserve(COOKED_CHUNK, part_count + 1);
    for (u32 i = 0; i < part_count; ++i) {
        COOKED_CHUNK chunk = parts[i].chunk;
        chunk.name = text_add(&texts, parts[i].name);
        const b8 is_elsewhere = is_whole && model->has_separate_parts && chunk.kind != COOKED_CHUNK_NODES;
        chunk.size = is_elsewhere ? 0 : darray_length(parts[i].bytes);
        darray_push(chunks, chunk);
    }
    header.text_size = (u32)darray_length(texts);
    u64 size = sizeof(header) + sizeof(COOKED_SOURCE) * (u64)header.source_count + sizeof(COOKED_CHUNK) * (u64)part_count + sizeof(u32) * (u64)header.output_count + header.text_size;
    for (u32 i = 0; i < part_count; ++i) {
        size = (size + 15) & ~15ULL;
        chunks[i].offset = size;
        size += chunks[i].size;
    }
    header.file_size = size;

    u8* bytes = yallocate_aligned(size, 16, MEMORY_TAG_RESOURCE);
    yzero_memory(bytes, size);
    u8* next = bytes;
#define PUT(source, put_size) memcpy(next, source, put_size), next += (put_size)
    PUT(&header, sizeof(header));
    PUT(sources, sizeof(COOKED_SOURCE) * (u64)header.source_count);
    PUT(chunks, sizeof(COOKED_CHUNK) * (u64)part_count);
    PUT(outputs, sizeof(u32) * (u64)header.output_count);
    PUT(texts, header.text_size);
#undef PUT
    for (u32 i = 0; i < part_count; ++i) memcpy(bytes + chunks[i].offset, parts[i].bytes, chunks[i].size);
    const b8 result = filesystem_write_file(path, bytes, size);
    yfree(bytes);
    darray_destroy(sources);
    darray_destroy(outputs);
    darray_destroy(chunks);
    darray_destroy(texts);
    return result;
}

static char* texts_begin(void) {
    char* texts = darray_reserve(char, 1024);
    const char end = 0;
    darray_push(texts, end);
    return texts;
}

b8 asset_cook_model_write(const ASSET_COOK_MODEL* model, const char* path) {
    const ASSET_DOC* doc = model->doc;
    COOK cook = {.model = model, .parts = darray_create(PART), .outputs = darray_create(const char*)};
    linear_allocator_create_growable(64 * 1024, 64 * 1024, &cook.arena);
    cook.textures = linear_allocator_allocate_aligned(&cook.arena, sizeof(char*) * (doc->texture_count + 1ULL), 8);
    cook.materials = linear_allocator_allocate_aligned(&cook.arena, sizeof(char*) * (doc->material_count + 1ULL), 8);
    cook.joint_places = linear_allocator_allocate_aligned(&cook.arena, sizeof(u32*) * (doc->skeleton_count + 1ULL), 8);

    char* texts = texts_begin();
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
        result = file_write(&cook, part_path, &cook.parts[i], 1, texts_begin(), false);
    }
    if (result) {
        result = file_write(&cook, path, cook.parts, part_count, texts, true);
    } else {
        darray_destroy(texts);
    }
    if (!result) PRINT_ERROR("The cooked files of '%s' can't be written.", model->source_name);
    for (u32 i = 0; i < part_count; ++i) darray_destroy(cook.parts[i].bytes);
    darray_destroy(cook.parts);
    darray_destroy(cook.outputs);
    linear_allocator_destroy(&cook.arena);
    return result;
}
//END Files
