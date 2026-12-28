// Makes what the engine draws of a cooked model.
#include "asset_cooked.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "data_structures/darray.h"
#include "math/ymath.h"
#include "systems/animation_clip.h"
#include "systems/animation_system.h"
#include "systems/geometry_system.h"

#include <stdio.h>
#include <string.h>

typedef struct CHUNK {
    const u8* bytes;
    u64 size;
    const char* name;
} CHUNK;

typedef struct MODEL {
    const char* path;
    COOKED_FILE file;
    COOKED_FILE* parts;  // darray, those in files of their own.
    // Of the nodes chunk.
    const COOKED_NODE* nodes;
    u32 node_count;
    Matrice4* worlds;  // One per node.
    u32 skeleton;      // The one that is used, or COOKED_NONE.
} MODEL;

//START Chunks
// The chunk with this number among those of its kind. Opens the file of the part if it has one. False if it isn't there.
static b8 chunk_find(MODEL* model, E_COOKED_CHUNK kind, u32 number, CHUNK* out_chunk) {
    const COOKED_CHUNK* found = 0;
    for (u32 i = 0; !found && i < model->file.header->chunk_count; ++i) {
        const COOKED_CHUNK* chunk = &model->file.chunks[i];
        if (chunk->kind == (u32)kind && number-- == 0) found = chunk;
    }
    if (!found) return false;
    out_chunk->name = asset_cooked_text(&model->file, found->name);
    if (found->size) {
        out_chunk->bytes = model->file.bytes + found->offset;
        out_chunk->size = found->size;
        return true;
    }
    char path[VFS_PATH_MAX];
    asset_cooked_path(found->id, ASSET_TYPE_MESH, (E_ASSET_TARGET)model->file.header->target, path);
    COOKED_FILE part;
    if (!asset_cooked_open(path, false, &part)) return false;
    // It stays open, as what is read points into it.
    darray_push(model->parts, part);
    if (part.header->chunk_count != 1 || part.chunks[0].kind != (u32)kind) return false;
    out_chunk->bytes = part.bytes + part.chunks[0].offset;
    out_chunk->size = part.chunks[0].size;
    return true;
}

static u32 chunk_count(const MODEL* model, E_COOKED_CHUNK kind) {
    u32 count = 0;
    for (u32 i = 0; i < model->file.header->chunk_count; ++i) count += model->file.chunks[i].kind == (u32)kind;
    return count;
}

// `count` items from a place in the chunk on. 0 if they aren't all in it.
static const void* items(const CHUNK* chunk, u32 place, u64 count, u64 size) {
    return place % 4 == 0 && place <= chunk->size && count <= (chunk->size - place) / size ? chunk->bytes + place : 0;
}

// Chunks begin with a count, and have their list from byte 16 on.
static const void* list(const CHUNK* chunk, u64 size, u32* out_count) {
    const u32* count = items(chunk, 0, 1, sizeof(u32));
    *out_count = count ? *count : 0;
    return *out_count ? items(chunk, 16, *out_count, size) : 0;
}
//END Chunks

//START Nodes
static b8 nodes_read(MODEL* model) {
    CHUNK chunk;
    if (!chunk_find(model, COOKED_CHUNK_NODES, 0, &chunk)) return false;
    model->nodes = list(&chunk, sizeof(COOKED_NODE), &model->node_count);
    if (!model->nodes) return false;
    model->worlds = yallocate_aligned(sizeof(Matrice4) * model->node_count, 16, MEMORY_TAG_RESOURCE);
    for (u32 i = 0; i < model->node_count; ++i) {
        const COOKED_NODE* node = &model->nodes[i];
        if (node->parent != COOKED_NONE && node->parent >= i) return false;
        Matrice4 local;
        if (node->flags & COOKED_NODE_MATRIX) {
            memcpy(local.data, node->matrix, sizeof(node->matrix));
        } else {
            Vector3 translation, scale;
            Quaternion rotation;
            memcpy(translation.elements, node->translation, sizeof(node->translation));
            memcpy(rotation.elements, node->rotation, sizeof(node->rotation));
            memcpy(scale.elements, node->scale, sizeof(node->scale));
            local = Matrice4_multiply(Matrice4_multiply(Matrice4_scale(scale), Quaternion_to_Matrice4(rotation)), Matrice4_translation(translation));
        }
        model->worlds[i] = node->parent == COOKED_NONE ? local : Matrice4_multiply(local, model->worlds[node->parent]);
    }
    return true;
}

static b8 node_is_drawn(const MODEL* model, const COOKED_NODE* node) {
    for (;; node = &model->nodes[node->parent]) {
        if (node->flags & (COOKED_NODE_HIDDEN | COOKED_NODE_OUTSIDE)) return false;
        if (node->parent == COOKED_NONE) return true;
    }
}
//END Nodes

//START Meshes
// Puts a geometry where its node is.
static void geometry_move(GEOMETRY_CONFIG* geometry, const Matrice4* world) {
    const Matrice4 identity = Matrice4_identity();
    if (memcmp(world, &identity, sizeof(identity)) == 0) return;

    // Normals are turned by the cofactors, which also works if the scale isn't the same in all directions, or is 0 in one.
    const f32* m = world->data;
    const Vector3 rows[3] = {{{{m[0], m[1], m[2]}}}, {{{m[4], m[5], m[6]}}}, {{{m[8], m[9], m[10]}}}};
    const Vector3 cofactors[3] = {Vector3_cross(rows[1], rows[2]), Vector3_cross(rows[2], rows[0]), Vector3_cross(rows[0], rows[1])};
    const b8 is_mirrored = Vector3_dot(rows[0], cofactors[0]) < 0.0f;
    Vertex3D* vertices = geometry->vertices;
    for (u32 v = 0; v < geometry->vertex_count; ++v) {
        const Vector3 position = vertices[v].position, normal = vertices[v].normal, tangent = vertices[v].tangent;
        Vector3 new_normal, new_tangent;
        for (u32 i = 0; i < 3; ++i) {
            new_normal.elements[i] = normal.x * cofactors[0].elements[i] + normal.y * cofactors[1].elements[i] + normal.z * cofactors[2].elements[i];
            new_tangent.elements[i] = tangent.x * rows[0].elements[i] + tangent.y * rows[1].elements[i] + tangent.z * rows[2].elements[i];
            vertices[v].position.elements[i] = position.x * rows[0].elements[i] + position.y * rows[1].elements[i] + position.z * rows[2].elements[i] + m[12 + i];
        }
        if (is_mirrored) new_normal = Vector3_multiply_scalar(new_normal, -1.0f);
        if (Vector3_dot(new_normal, new_normal) > 0.0f) vertices[v].normal = Vector3_normalized(new_normal);
        if (Vector3_dot(new_tangent, new_tangent) > 0.0f) vertices[v].tangent = Vector3_normalized(new_tangent);
        const Vector3 moved = vertices[v].position;
        for (u32 i = 0; i < 3; ++i) {
            if (v == 0 || moved.elements[i] < geometry->min_extents.elements[i]) geometry->min_extents.elements[i] = moved.elements[i];
            if (v == 0 || moved.elements[i] > geometry->max_extents.elements[i]) geometry->max_extents.elements[i] = moved.elements[i];
        }
    }
    // In a mirror, triangles go the other way round.
    u32* indices = geometry->indices;
    for (u32 i = 0; is_mirrored && i + 2 < geometry->index_count; i += 3) {
        const u32 index = indices[i + 1];
        indices[i + 1] = indices[i + 2];
        indices[i + 2] = index;
    }
}

// 0 if there is none that ends in the chunk.
static const char* text_at(const CHUNK* chunk, u32 place) {
    return place < chunk->size && memchr(chunk->bytes + place, 0, chunk->size - place) ? (const char*)chunk->bytes + place : 0;
}

static b8 primitive_read(const CHUNK* chunk, const COOKED_PRIMITIVE* source, u32 number, u32 joint_count, GEOMETRY_CONFIG* out) {
    const void* vertices = items(chunk, source->vertices, source->vertex_count, sizeof(Vertex3D));
    const u32* indices = items(chunk, source->indices, source->index_count, sizeof(u32));
    const SKIN_VERTEX* skin = source->skin ? items(chunk, source->skin, source->vertex_count, sizeof(SKIN_VERTEX)) : 0;
    if (!vertices || !indices || !source->vertex_count || !source->index_count || (source->skin && !skin)) return false;
    const char* material = text_at(chunk, source->material);
    const char* slot = text_at(chunk, source->slot);
    if (!material || !slot) return false;
    for (u32 i = 0; i < source->index_count; ++i) {
        if (indices[i] >= source->vertex_count) return false;
    }
    for (u32 v = 0; joint_count && skin && v < source->vertex_count; ++v) {
        for (u32 i = 0; i < SKIN_JOINTS_PER_VERTEX; ++i) {
            if (skin[v].joints[i] >= joint_count) return false;
        }
    }

    *out = (GEOMETRY_CONFIG){.vertex_size = sizeof(Vertex3D), .vertex_count = source->vertex_count, .index_size = sizeof(u32), .index_count = source->index_count};
    out->vertices = yallocate(sizeof(Vertex3D) * (u64)source->vertex_count, MEMORY_TAG_ARRAY);
    memcpy(out->vertices, vertices, sizeof(Vertex3D) * (u64)source->vertex_count);
    out->indices = yallocate(sizeof(u32) * (u64)source->index_count, MEMORY_TAG_ARRAY);
    memcpy(out->indices, indices, sizeof(u32) * (u64)source->index_count);
    if (joint_count && skin) {
        out->skin_vertices = yallocate_aligned(sizeof(SKIN_VERTEX) * (u64)source->vertex_count, 4, MEMORY_TAG_ARRAY);
        memcpy(out->skin_vertices, skin, sizeof(SKIN_VERTEX) * (u64)source->vertex_count);
    }
    memcpy(out->min_extents.elements, source->min, sizeof(source->min));
    memcpy(out->max_extents.elements, source->max, sizeof(source->max));
    if (number) {
        snprintf(out->name, sizeof(out->name), "%.240s%u", chunk->name, number);
    } else {
        snprintf(out->name, sizeof(out->name), "%s", chunk->name);
    }
    snprintf(out->material_name, sizeof(out->material_name), "%s", material);
    out->material_slot = slot[0] ? yname_create(slot) : YNAME_NONE;
    return true;
}

static b8 meshes_read(MODEL* model, u32 joint_count, const u32* joint_of_node, GEOMETRY_CONFIG** geometries) {
    const u32 mesh_count = chunk_count(model, COOKED_CHUNK_MESH);
    for (u32 m = 0; m < mesh_count; ++m) {
        CHUNK chunk = {0};
        const COOKED_PRIMITIVE* primitives = 0;
        u32 primitive_count = 0;
        for (u32 n = 0; n < model->node_count; ++n) {
            const COOKED_NODE* node = &model->nodes[n];
            if (node->mesh != m || !node_is_drawn(model, node)) continue;
            if (!chunk.bytes) {
                if (!chunk_find(model, COOKED_CHUNK_MESH, m, &chunk)) return false;
                primitives = list(&chunk, sizeof(COOKED_PRIMITIVE), &primitive_count);
                if (primitive_count && !primitives) return false;
            }
            const b8 is_moved_by_joints = node->skeleton != COOKED_NONE && node->skeleton == model->skeleton;
            if (node->skeleton != COOKED_NONE && !is_moved_by_joints) PRINT_WARNING("'%s' has several skeletons. Only the first one moves something.", model->path);
            u32 anc_node = COOKED_NONE;
            u32 anc_joint = COOKED_NONE;
            if (joint_of_node) {
                for (u32 cur = n; cur != COOKED_NONE; cur = model->nodes[cur].parent) {
                    if (joint_of_node[cur] != COOKED_NONE) {
                        anc_node = cur;
                        anc_joint = joint_of_node[cur];
                        break;
                    }
                }
            }
            for (u32 p = 0; p < primitive_count; ++p) {
                GEOMETRY_CONFIG geometry;
                if (!primitive_read(&chunk, &primitives[p], p, is_moved_by_joints ? joint_count : 0, &geometry)) return false;
                if (!geometry.skin_vertices) {
                    if (anc_joint != COOKED_NONE) {
                        const Matrice4 rel = Matrice4_multiply(model->worlds[n], Matrice4_inverse(model->worlds[anc_node]));
                        geometry_move(&geometry, &rel);
                        geometry.attached_joint_plus1 = anc_joint + 1U;
                    } else {
                        geometry_move(&geometry, &model->worlds[n]);
                    }
                }
                for (u32 i = 0; i < 3; ++i) geometry.center.elements[i] = (geometry.min_extents.elements[i] + geometry.max_extents.elements[i]) / 2.0f;
                darray_push(*geometries, geometry);
            }
        }
    }
    return true;
}
//END Meshes

//START Skeleton
static b8 clip_read(const CHUNK* chunk, const u32* joint_of_node, u32 node_count, u32 number, ANIMATION_CLIP* out) {
    u32 count = 0;
    const COOKED_CHANNEL* channels = list(chunk, sizeof(COOKED_CHANNEL), &count);
    if (!channels) return count == 0;
    out->channels = yallocate_aligned(sizeof(ANIMATION_CHANNEL) * count, 8, MEMORY_TAG_ARRAY);
    for (u32 i = 0; i < count; ++i) {
        const COOKED_CHANNEL* source = &channels[i];
        if (source->node >= node_count || source->path > ANIMATION_PATH_SCALE || source->interpolation > ANIMATION_INTERPOLATION_CUBIC || !source->key_count) return false;
        const u64 value_count = source->key_count * (u64)(source->path == ANIMATION_PATH_ROTATION ? 4 : 3) * (source->interpolation == ANIMATION_INTERPOLATION_CUBIC ? 3 : 1);
        const f32* times = items(chunk, source->times, source->key_count, sizeof(f32));
        const f32* values = items(chunk, source->values, value_count, sizeof(f32));
        if (!times || !values) return false;
        // Only joints can be moved so far.
        if (joint_of_node[source->node] == COOKED_NONE) continue;
        ANIMATION_CHANNEL* channel = &out->channels[out->channel_count++];
        *channel = (ANIMATION_CHANNEL){.joint = joint_of_node[source->node], .path = source->path, .interpolation = source->interpolation, .key_count = source->key_count};
        channel->times = yallocate_aligned(sizeof(f32) * source->key_count, 4, MEMORY_TAG_ARRAY);
        memcpy(channel->times, times, sizeof(f32) * source->key_count);
        channel->values = yallocate_aligned(sizeof(f32) * value_count, 4, MEMORY_TAG_ARRAY);
        memcpy(channel->values, values, sizeof(f32) * value_count);
        out->duration = YMAX(out->duration, times[source->key_count - 1]);
    }
    const u32* head = items(chunk, 0, 3, sizeof(u32));
    if (head && head[1]) {
        const ANIMATION_EVENT* events = items(chunk, head[2], head[1], sizeof(ANIMATION_EVENT));
        if (!events) return false;
        out->events = yallocate_aligned(sizeof(ANIMATION_EVENT) * head[1], 8, MEMORY_TAG_ARRAY);
        memcpy(out->events, events, sizeof(ANIMATION_EVENT) * head[1]);
        out->event_count = head[1];
        for (u32 i = 0; i < out->event_count; ++i) {
            // What isn't a joint can have been longer.
            out->events[i].time = YMIN(out->events[i].time, out->duration);
            out->events[i].name[SKELETON_NAME_MAX_LENGTH - 1] = 0;
        }
    }
    if (chunk->name[0]) {
        snprintf(out->name, sizeof(out->name), "%s", chunk->name);
    } else {
        snprintf(out->name, sizeof(out->name), "animation_%u", number);
    }
    return true;
}

static b8 skeleton_read(MODEL* model, SKELETON* skeleton, u32* joint_of_node) {
    CHUNK chunk;
    u32 joint_count = 0;
    const COOKED_JOINT* joints = chunk_find(model, COOKED_CHUNK_SKELETON, model->skeleton, &chunk) ? list(&chunk, sizeof(COOKED_JOINT), &joint_count) : 0;
    if (!joints || joint_count > 0xFFFF) return false;
    skeleton->joints = yallocate_aligned(sizeof(SKELETON_JOINT) * joint_count, 8, MEMORY_TAG_ARRAY);
    skeleton->joint_count = joint_count;
    for (u32 i = 0; i < joint_count; ++i) {
        if (joints[i].node >= model->node_count || joints[i].joint.parent < -1 || joints[i].joint.parent >= (i32)i) return false;
        skeleton->joints[i] = joints[i].joint;
        skeleton->joints[i].name[SKELETON_NAME_MAX_LENGTH - 1] = 0;
        joint_of_node[joints[i].node] = i;
    }

    const u32* head = items(&chunk, 0, 3, sizeof(u32));
    if (head && head[1]) {
        const SKELETON_SOCKET* sockets = items(&chunk, head[2], head[1], sizeof(SKELETON_SOCKET));
        if (!sockets) return false;
        skeleton->sockets = yallocate_aligned(sizeof(SKELETON_SOCKET) * head[1], 8, MEMORY_TAG_ARRAY);
        if (!skeleton->sockets) return false;
        for (u32 i = 0; i < head[1]; ++i) {
            if (sockets[i].joint >= joint_count) {
                yfree(skeleton->sockets);
                skeleton->sockets = 0;
                return false;
            }
            skeleton->sockets[i] = sockets[i];
            skeleton->sockets[i].name[SKELETON_NAME_MAX_LENGTH - 1] = 0;
        }
        skeleton->socket_count = head[1];
    }

    const u32 clip_count = chunk_count(model, COOKED_CHUNK_ANIMATION);
    if (clip_count) skeleton->clips = yallocate_aligned(sizeof(ANIMATION_CLIP) * clip_count, 8, MEMORY_TAG_ARRAY);
    for (u32 i = 0; i < clip_count; ++i) {
        ANIMATION_CLIP* clip = &skeleton->clips[skeleton->clip_count];
        yzero_memory(clip, sizeof(*clip));
        ++skeleton->clip_count;  // So that it is freed after a mistake.
        if (!chunk_find(model, COOKED_CHUNK_ANIMATION, i, &chunk) || !clip_read(&chunk, joint_of_node, model->node_count, i, clip)) return false;
        if (clip->channel_count) continue;
        animation_clip_free(clip);
        --skeleton->clip_count;
    }
    return true;
}
//END Skeleton

static b8 model_read(MODEL* model, GEOMETRY_CONFIG** geometries, SKELETON** out_skeleton) {
    if (!nodes_read(model)) return false;
    model->skeleton = COOKED_NONE;
    for (u32 i = 0; model->skeleton == COOKED_NONE && i < model->node_count; ++i) {
        if (model->nodes[i].mesh != COOKED_NONE && node_is_drawn(model, &model->nodes[i])) model->skeleton = model->nodes[i].skeleton;
    }
    u32 joint_count = 0;
    u32* joint_of_node = 0;
    if (model->skeleton != COOKED_NONE) {
        *out_skeleton = yallocate_aligned(sizeof(SKELETON), 8, MEMORY_TAG_ARRAY);
        yzero_memory(*out_skeleton, sizeof(SKELETON));
        joint_of_node = yallocate_aligned(sizeof(u32) * model->node_count, 4, MEMORY_TAG_RESOURCE);
        yset_memory(joint_of_node, 0xFF, sizeof(u32) * model->node_count);
        const b8 is_read = skeleton_read(model, *out_skeleton, joint_of_node);
        if (!is_read) {
            yfree(joint_of_node);
            return false;
        }
        joint_count = (*out_skeleton)->joint_count;
    }
    const b8 ok = meshes_read(model, joint_count, joint_of_node, geometries);
    if (joint_of_node) yfree(joint_of_node);
    if (!ok) return false;

    // A skeleton that moves nothing (neither skinned vertices nor rigid attached parts) is of no use.
    b8 has_driven = false;
    const u32 count = (u32)darray_length(*geometries);
    for (u32 i = 0; i < count; ++i) {
        has_driven = has_driven || (*geometries)[i].skin_vertices || (*geometries)[i].attached_joint_plus1 > 0U;
    }
    if (!has_driven) {
        skeleton_destroy(*out_skeleton);
        *out_skeleton = 0;
    }
    return true;
}

b8 asset_cooked_model_load(const char* path, GEOMETRY_CONFIG** out_geometries, SKELETON** out_skeleton) {
    *out_geometries = 0;
    *out_skeleton = 0;
    MODEL model = {.path = path};
    if (!asset_cooked_open(path, false, &model.file)) {
        PRINT_ERROR("The cooked model '%s' is missing, broken or of another version of the engine.", path);
        return false;
    }
    model.parts = darray_create(COOKED_FILE);
    GEOMETRY_CONFIG* geometries = darray_create(GEOMETRY_CONFIG);
    b8 result = model_read(&model, &geometries, out_skeleton);
    if (!result) {
        PRINT_ERROR("The cooked model '%s' is broken, or a file of its parts is missing.", path);
    } else if (!darray_length(geometries)) {
        PRINT_ERROR("There is nothing to draw in the cooked model '%s'.", path);
        result = false;
    }
    const u32 part_count = (u32)darray_length(model.parts);
    for (u32 i = 0; i < part_count; ++i) asset_cooked_close(&model.parts[i]);
    darray_destroy(model.parts);
    asset_cooked_close(&model.file);
    if (model.worlds) yfree(model.worlds);
    if (result) {
        *out_geometries = geometries;
        return true;
    }
    const u32 count = (u32)darray_length(geometries);
    for (u32 i = 0; i < count; ++i) geometry_system_config_dispose(&geometries[i]);
    darray_destroy(geometries);
    skeleton_destroy(*out_skeleton);
    *out_skeleton = 0;
    return false;
}
