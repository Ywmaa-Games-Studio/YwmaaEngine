#include "mesh_loader.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "data_structures/darray.h"
#include "core/ymutex.h"
#include "resources/resource_types.h"
#include "systems/resource_system.h"
#include "systems/geometry_system.h"
#include "systems/animation_system.h"
#include "math/ymath.h"
#include "math/geometry_utils.h"
#include "assets/asset_model.h"
#include "image_loader.h"
#include "loader_utils.h"
#include "material_loader.h"

#include "io/filesystem.h"
#include "io/vfs.h"

#include <math.h>
#include <stdio.h>   // sscanf
#include <stdlib.h>  // free
#include "vendor/cgltf.h"

typedef enum E_MESH_FILE_TYPE {
    MESH_FILE_TYPE_NOT_FOUND,
    MESH_FILE_TYPE_YMESH,
    MESH_FILE_TYPE_OBJ,
    MESH_FILE_TYPE_GLB,
    MESH_FILE_TYPE_GLTF,
} E_MESH_FILE_TYPE;

typedef struct SUPPORTED_MESH_FILETYPE {
    char* extension;
    E_MESH_FILE_TYPE type;
    b8 is_binary;
} SUPPORTED_MESH_FILETYPE;

typedef struct MESH_VERTEX_INDEX_DATA {
    u32 position_index;
    u32 normal_index;
    u32 texcoord_index;
} MESH_VERTEX_INDEX_DATA;

typedef struct MESH_FACE_DATA {
    MESH_VERTEX_INDEX_DATA vertices[3];
} MESH_FACE_DATA;

typedef struct MESH_GROUP_DATA {
    // darray
    MESH_FACE_DATA* faces;
} MESH_GROUP_DATA;

//gltf error messages
const char* cgltf_error_messages[] = {
    "No error",
    "Invalid JSON",
    "Invalid file format",
    "Invalid file version",
    "Invalid file structure",
    "Invalid data type",
    "Invalid data value",
    "Out of memory",
    "Unknown error"
};

static b8 import_gltf_file(FILE_HANDLE* gltf_file, const char* path, const char* out_y_mesh_filename, GEOMETRY_CONFIG** out_geometries_darray, b8 is_binary, SKELETON** out_skeleton);
static b8 import_obj_file(FILE_HANDLE* obj_file, const char* out_y_mesh_filename, GEOMETRY_CONFIG** out_geometries_darray);
static void process_subobject(Vector3* positions, Vector3* normals, Vector2* tex_coords, MESH_FACE_DATA* faces, GEOMETRY_CONFIG* out_data);
static b8 import_obj_material_library_file(const char* mtl_file_path);
static void import_gltf_texture(const cgltf_data* data, const cgltf_image* image, const char* gltf_path, char* out_name);
static void gltf_material_name(const cgltf_data* data, const cgltf_material* material, const char* gltf_path, char* out_name);

static b8 load_y_mesh_file(FILE_HANDLE* y_mesh_file, GEOMETRY_CONFIG** out_geometries_darray, SKELETON** out_skeleton);
static b8 write_y_mesh_file(const char* path, const char* name, u32 geometry_count, GEOMETRY_CONFIG* geometries, const SKELETON* skeleton);
static b8 write_y_material_file(const MATERIAL_CONFIG* config);

// Held while a file is looked for and imported. Otherwise several instances of a new model, each loaded by its own job,
// would all import it, and could read the .y_mesh file another one is still writing.
static YMUTEX import_mutex;

// .y_mesh versions: 4 is a static mesh, 5 adds skin vertices and a skeleton. 2 and 3 were the same, but the materials
// that were imported with them have an old form. They are imported again.
#define Y_MESH_VERSION_STATIC 0x0004U
#define Y_MESH_VERSION_SKINNED 0x0005U

static b8 y_mesh_is_foreign(const char* path) {
    FILE_HANDLE f;
    u16 version = 0;
    u64 bytes_read = 0;
    if (!filesystem_open(path, FILE_MODE_READ, true, &f)) return false;
    filesystem_read(&f, sizeof(u16), &version, &bytes_read);
    filesystem_close(&f);
    return version != Y_MESH_VERSION_STATIC && version != Y_MESH_VERSION_SKINNED;
}

static b8 mesh_loader_load(struct RESOURCE_LOADER* self, const char* name, void* params, RESOURCE* out_resource) {
    if (!self || !name || !out_resource) {
        return false;
    }

    FILE_HANDLE f;
    // Supported extensions. Note that these are in order of priority when looked up.
    // This is to prioritize the loading of a binary version of the mesh, followed by
    // importing various types of meshes to binary types, which would be loaded on the
    // next run.
    // TODO: Might be good to be able to specify an override to always import (i.e. skip
    // binary versions) for debug purposes.
#define SUPPORTED_FILETYPE_COUNT 4
    SUPPORTED_MESH_FILETYPE supported_filetypes[SUPPORTED_FILETYPE_COUNT];
    supported_filetypes[0] = (SUPPORTED_MESH_FILETYPE){".y_mesh", MESH_FILE_TYPE_YMESH, true};
    supported_filetypes[1] = (SUPPORTED_MESH_FILETYPE){".obj", MESH_FILE_TYPE_OBJ, false};
    supported_filetypes[2] = (SUPPORTED_MESH_FILETYPE){".glb", MESH_FILE_TYPE_GLB, true};
    supported_filetypes[3] = (SUPPORTED_MESH_FILETYPE){".gltf", MESH_FILE_TYPE_GLTF, false};

    char full_file_path[VFS_PATH_MAX];
    E_MESH_FILE_TYPE type = MESH_FILE_TYPE_NOT_FOUND;
    ymutex_lock(&import_mutex);
    // Try each supported extension.
    for (u32 i = 0; i < SUPPORTED_FILETYPE_COUNT; ++i) {
        // If the file exists, open it and stop looking.
        if (resource_path_find(self, name, supported_filetypes[i].extension, full_file_path) && filesystem_exists(full_file_path)) {
            if (supported_filetypes[i].type == MESH_FILE_TYPE_YMESH && y_mesh_is_foreign(full_file_path)) {
                PRINT_INFO("'%s' has another version, so its model is imported again.", full_file_path);
                continue;
            }
            if (filesystem_open(full_file_path, FILE_MODE_READ, supported_filetypes[i].is_binary, &f)) {
                type = supported_filetypes[i].type;
                break;
            }
        }
    }

    if (type == MESH_FILE_TYPE_NOT_FOUND || type == MESH_FILE_TYPE_YMESH) {
        ymutex_unlock(&import_mutex);
    }
    if (type == MESH_FILE_TYPE_NOT_FOUND) {
        PRINT_ERROR("Unable to find mesh of supported type called '%s'.", name);
        return false;
    }

    out_resource->full_path = string_duplicate(full_file_path);

    MESH_RESOURCE_PARAMS* mesh_params = (MESH_RESOURCE_PARAMS*)params;
    if (mesh_params) {
        mesh_params->out_skeleton = 0;
    }
    SKELETON* skeleton = 0;

    // The resource data is just an array of configs.
    GEOMETRY_CONFIG* resource_data = darray_create(GEOMETRY_CONFIG);

    b8 result = false;
    switch (type) {
        case MESH_FILE_TYPE_OBJ: {
            // Generate the y_mesh filename.
            char y_mesh_file_name[VFS_PATH_MAX];
            result = resource_path_with_extension(full_file_path, ".obj", ".y_mesh", y_mesh_file_name) &&
                     import_obj_file(&f, y_mesh_file_name, &resource_data);
            break;
        }
        case MESH_FILE_TYPE_GLB: {
            // Generate the y_mesh filename.
            char y_glb_file_name[VFS_PATH_MAX];
            result = resource_path_with_extension(full_file_path, ".glb", ".y_mesh", y_glb_file_name) &&
                     import_gltf_file(&f, full_file_path, y_glb_file_name, &resource_data, true, &skeleton);
            break;
        }
        case MESH_FILE_TYPE_GLTF: {
            // Generate the y_mesh filename.
            char y_gltf_file_name[VFS_PATH_MAX];
            result = resource_path_with_extension(full_file_path, ".gltf", ".y_mesh", y_gltf_file_name) &&
                     import_gltf_file(&f, full_file_path, y_gltf_file_name, &resource_data, false, &skeleton);
            break;
        }
        case MESH_FILE_TYPE_YMESH:
            result = load_y_mesh_file(&f, &resource_data, &skeleton);
            break;
        case MESH_FILE_TYPE_NOT_FOUND:
            PRINT_ERROR("Unable to find mesh of supported type called '%s'.", name);
            result = false;
            break;
    }

    filesystem_close(&f);
    if (type != MESH_FILE_TYPE_YMESH) {
        ymutex_unlock(&import_mutex);
    }

    if (!result) {
        PRINT_ERROR("Failed to process mesh file '%s'.", full_file_path);
        darray_destroy(resource_data);
        skeleton_destroy(skeleton);
        out_resource->data = 0;
        out_resource->data_size = 0;
        return false;
    }

    // Every mesh format ends up here, so this is where the engine learns about the mesh.
    u32 geometry_count = darray_length(resource_data);
    for (u32 i = 0; i < geometry_count; ++i) {
        geometry_config_analyze(&resource_data[i]);
    }

    if (mesh_params) {
        mesh_params->out_skeleton = skeleton;
    } else {
        skeleton_destroy(skeleton);
    }

    out_resource->data = resource_data;
    // Use the data size as a count.
    out_resource->data_size = darray_length(resource_data);

    return true;
}

static void mesh_loader_unload(struct RESOURCE_LOADER* self, RESOURCE* resource) {
    u32 count = darray_length(resource->data);
    for (u32 i = 0; i < count; ++i) {
        GEOMETRY_CONFIG* config = &((GEOMETRY_CONFIG*)resource->data)[i];
        geometry_system_config_dispose(config);
    }
    darray_destroy(resource->data);
    resource->data = 0;
    resource->data_size = 0;
}


// More keys than any real channel has, to reject broken files before allocating for them.
#define Y_MESH_MAX_KEYS (1U << 24)

static b8 read_exact(FILE_HANDLE* f, u64 size, void* out_data) {
    u64 bytes_read = 0;
    return filesystem_read(f, size, out_data, &bytes_read);
}

static u64 channel_value_count(const ANIMATION_CHANNEL* channel) {
    u64 components = channel->path == ANIMATION_PATH_ROTATION ? 4 : 3;
    u64 groups = channel->interpolation == ANIMATION_INTERPOLATION_CUBIC ? 3 : 1;
    return channel->key_count * components * groups;
}

static void write_skeleton(FILE_HANDLE* f, const SKELETON* skeleton) {
    u64 written = 0;
    filesystem_write(f, sizeof(u32), &skeleton->joint_count, &written);
    filesystem_write(f, sizeof(SKELETON_JOINT) * skeleton->joint_count, skeleton->joints, &written);
    filesystem_write(f, sizeof(u32), &skeleton->clip_count, &written);
    for (u32 c = 0; c < skeleton->clip_count; ++c) {
        const ANIMATION_CLIP* clip = &skeleton->clips[c];
        filesystem_write(f, sizeof(clip->name), clip->name, &written);
        filesystem_write(f, sizeof(f32), &clip->duration, &written);
        filesystem_write(f, sizeof(u32), &clip->channel_count, &written);
        for (u32 i = 0; i < clip->channel_count; ++i) {
            const ANIMATION_CHANNEL* channel = &clip->channels[i];
            filesystem_write(f, sizeof(u32), &channel->joint, &written);
            filesystem_write(f, sizeof(u32), &channel->path, &written);
            filesystem_write(f, sizeof(u32), &channel->interpolation, &written);
            filesystem_write(f, sizeof(u32), &channel->key_count, &written);
            filesystem_write(f, sizeof(f32) * channel->key_count, channel->times, &written);
            filesystem_write(f, sizeof(f32) * channel_value_count(channel), channel->values, &written);
        }
    }
}

// On failure the skeleton is left partly filled, for the caller to destroy.
static b8 read_skeleton(FILE_HANDLE* f, SKELETON* skeleton) {
    u32 joint_count = 0;
    if (!read_exact(f, sizeof(u32), &joint_count) || joint_count == 0 || joint_count > 0xFFFF) {
        return false;
    }
    skeleton->joints = yallocate_aligned(sizeof(SKELETON_JOINT) * joint_count, 8, MEMORY_TAG_ARRAY);
    skeleton->joint_count = joint_count;
    if (!read_exact(f, sizeof(SKELETON_JOINT) * joint_count, skeleton->joints)) {
        return false;
    }
    for (u32 i = 0; i < joint_count; ++i) {
        if (skeleton->joints[i].parent < -1 || skeleton->joints[i].parent >= (i32)i) {
            return false;
        }
    }

    u32 clip_count = 0;
    if (!read_exact(f, sizeof(u32), &clip_count) || clip_count > 0xFFFF) {
        return false;
    }
    if (clip_count) {
        skeleton->clips = yallocate_aligned(sizeof(ANIMATION_CLIP) * clip_count, 8, MEMORY_TAG_ARRAY);
        skeleton->clip_count = clip_count;
    }
    for (u32 c = 0; c < clip_count; ++c) {
        ANIMATION_CLIP* clip = &skeleton->clips[c];
        u32 channel_count = 0;
        if (!read_exact(f, sizeof(clip->name), clip->name) || !read_exact(f, sizeof(f32), &clip->duration) ||
            !read_exact(f, sizeof(u32), &channel_count) || channel_count == 0 || channel_count > 3 * 0xFFFF) {
            return false;
        }
        clip->channels = yallocate_aligned(sizeof(ANIMATION_CHANNEL) * channel_count, 8, MEMORY_TAG_ARRAY);
        clip->channel_count = channel_count;
        for (u32 i = 0; i < channel_count; ++i) {
            ANIMATION_CHANNEL* channel = &clip->channels[i];
            if (!read_exact(f, sizeof(u32), &channel->joint) || !read_exact(f, sizeof(u32), &channel->path) ||
                !read_exact(f, sizeof(u32), &channel->interpolation) || !read_exact(f, sizeof(u32), &channel->key_count)) {
                return false;
            }
            if (channel->joint >= joint_count || channel->path > ANIMATION_PATH_SCALE ||
                channel->interpolation > ANIMATION_INTERPOLATION_CUBIC || channel->key_count == 0 || channel->key_count > Y_MESH_MAX_KEYS) {
                return false;
            }
            channel->times = yallocate_aligned(sizeof(f32) * channel->key_count, 4, MEMORY_TAG_ARRAY);
            channel->values = yallocate_aligned(sizeof(f32) * channel_value_count(channel), 4, MEMORY_TAG_ARRAY);
            if (!read_exact(f, sizeof(f32) * channel->key_count, channel->times) ||
                !read_exact(f, sizeof(f32) * channel_value_count(channel), channel->values)) {
                return false;
            }
        }
    }
    return true;
}

static b8 load_y_mesh_file(FILE_HANDLE* y_mesh_file, GEOMETRY_CONFIG** out_geometries_darray, SKELETON** out_skeleton) {
    // Version
    u64 bytes_read = 0;
    u16 version = 0;
    filesystem_read(y_mesh_file, sizeof(u16), &version, &bytes_read);

    // Name length
    u32 name_length = 0;
    filesystem_read(y_mesh_file, sizeof(u32), &name_length, &bytes_read);
    // Name + terminator
    char name[256];
    filesystem_read(y_mesh_file, sizeof(char) * name_length, name, &bytes_read);

    // Geometry count
    u32 geometry_count = 0;
    filesystem_read(y_mesh_file, sizeof(u32), &geometry_count, &bytes_read);

    // Each geometry
    for (u32 i = 0; i < geometry_count; ++i) {
        GEOMETRY_CONFIG g = {0};

        // Vertices (size/count/array)
        filesystem_read(y_mesh_file, sizeof(u32), &g.vertex_size, &bytes_read);
        filesystem_read(y_mesh_file, sizeof(u32), &g.vertex_count, &bytes_read);
        if (g.vertex_size == 0 || g.vertex_count == 0) {
            PRINT_ERROR("Invalid vertex size or count for geometry %u in mesh file '%s'.", i, name);
            return false;
        }
        g.vertices = yallocate(g.vertex_size * g.vertex_count, MEMORY_TAG_ARRAY);
        filesystem_read(y_mesh_file, g.vertex_size * g.vertex_count, g.vertices, &bytes_read);

        // Indices (size/count/array)
        filesystem_read(y_mesh_file, sizeof(u32), &g.index_size, &bytes_read);
        filesystem_read(y_mesh_file, sizeof(u32), &g.index_count, &bytes_read);
        if (g.index_size == 0 || g.index_count == 0) {
            PRINT_ERROR("Invalid index size or count for geometry %u in mesh file '%s'.", i, name);
            yfree(g.vertices);
            return false;
        }
        g.indices = yallocate(g.index_size * g.index_count, MEMORY_TAG_ARRAY);
        filesystem_read(y_mesh_file, g.index_size * g.index_count, g.indices, &bytes_read);

        // Name
        u32 g_name_length = 0;
        filesystem_read(y_mesh_file, sizeof(u32), &g_name_length, &bytes_read);
        filesystem_read(y_mesh_file, sizeof(char) * g_name_length, g.name, &bytes_read);

        // Material Name
        u32 m_name_length = 0;
        filesystem_read(y_mesh_file, sizeof(u32), &m_name_length, &bytes_read);
        filesystem_read(y_mesh_file, sizeof(char) * m_name_length, g.material_name, &bytes_read);

        u64 extent_size = sizeof(Vector3);

        // Center
        filesystem_read(y_mesh_file, extent_size, &g.center, &bytes_read);

        // Extents (min/max)
        filesystem_read(y_mesh_file, extent_size, &g.min_extents, &bytes_read);
        filesystem_read(y_mesh_file, extent_size, &g.max_extents, &bytes_read);

        // Skin vertices, one per vertex or none.
        if (version >= Y_MESH_VERSION_SKINNED) {
            u32 skin_vertex_count = 0;
            if (!read_exact(y_mesh_file, sizeof(u32), &skin_vertex_count) || (skin_vertex_count && skin_vertex_count != g.vertex_count)) {
                PRINT_ERROR("Invalid skin vertex count for geometry %u in mesh file '%s'.", i, name);
                geometry_system_config_dispose(&g);
                return false;
            }
            if (skin_vertex_count) {
                g.skin_vertices = yallocate_aligned(sizeof(SKIN_VERTEX) * skin_vertex_count, 4, MEMORY_TAG_ARRAY);
                if (!read_exact(y_mesh_file, sizeof(SKIN_VERTEX) * skin_vertex_count, g.skin_vertices)) {
                    PRINT_ERROR("Mesh file '%s' ends inside the skin vertices of geometry %u.", name, i);
                    geometry_system_config_dispose(&g);
                    return false;
                }
            }
        }

        // Add to the output array.
        darray_push(*out_geometries_darray, g);
    }

    if (version >= Y_MESH_VERSION_SKINNED) {
        *out_skeleton = yallocate_aligned(sizeof(SKELETON), 8, MEMORY_TAG_ARRAY);
        if (!read_skeleton(y_mesh_file, *out_skeleton)) {
            PRINT_ERROR("Invalid skeleton in mesh file '%s'.", name);
            return false;
        }
        // The skin vertices index into the skeleton, which is only known now.
        u32 loaded_count = darray_length(*out_geometries_darray);
        for (u32 i = 0; i < loaded_count; ++i) {
            const GEOMETRY_CONFIG* g = &(*out_geometries_darray)[i];
            for (u32 v = 0; g->skin_vertices && v < g->vertex_count; ++v) {
                for (u32 j = 0; j < SKIN_JOINTS_PER_VERTEX; ++j) {
                    if (g->skin_vertices[v].joints[j] >= (*out_skeleton)->joint_count) {
                        PRINT_ERROR("A vertex in mesh file '%s' has a joint that isn't in the skeleton.", name);
                        return false;
                    }
                }
            }
        }
    }

    filesystem_close(y_mesh_file);

    return true;
}

static b8 write_y_mesh_file(const char* path, const char* name, u32 geometry_count, GEOMETRY_CONFIG* geometries, const SKELETON* skeleton) {
    if (filesystem_exists(path)) {
        PRINT_INFO("File '%s' already exists and will be overwritten.", path);
    }

    FILE_HANDLE f;
    if (!filesystem_open(path, FILE_MODE_WRITE, true, &f)) {
        PRINT_ERROR("Unable to open file '%s' for writing. Y_Mesh write failed.", path);
        return false;
    }

    // Version
    u64 written = 0;
    u16 version = skeleton ? Y_MESH_VERSION_SKINNED : Y_MESH_VERSION_STATIC;
    filesystem_write(&f, sizeof(u16), &version, &written);

    // Name length
    u32 name_length = string_length(name) + 1;
    filesystem_write(&f, sizeof(u32), &name_length, &written);
    // Name + terminator
    filesystem_write(&f, sizeof(char) * name_length, name, &written);

    // Geometry count
    filesystem_write(&f, sizeof(u32), &geometry_count, &written);

    // Each geometry
    for (u32 i = 0; i < geometry_count; ++i) {
        GEOMETRY_CONFIG* g = &geometries[i];

        // Vertices (size/count/array)
        filesystem_write(&f, sizeof(u32), &g->vertex_size, &written);
        filesystem_write(&f, sizeof(u32), &g->vertex_count, &written);
        filesystem_write(&f, g->vertex_size * g->vertex_count, g->vertices, &written);

        // Indices (size/count/array)
        filesystem_write(&f, sizeof(u32), &g->index_size, &written);
        filesystem_write(&f, sizeof(u32), &g->index_count, &written);
        filesystem_write(&f, g->index_size * g->index_count, g->indices, &written);

        // Name
        u32 g_name_length = string_length(g->name) + 1;
        filesystem_write(&f, sizeof(u32), &g_name_length, &written);
        filesystem_write(&f, sizeof(char) * g_name_length, g->name, &written);

        // Material Name
        u32 m_name_length = string_length(g->material_name) + 1;
        filesystem_write(&f, sizeof(u32), &m_name_length, &written);
        filesystem_write(&f, sizeof(char) * m_name_length, g->material_name, &written);

        // Center
        filesystem_write(&f, sizeof(Vector3), &g->center, &written);

        // Extents (min/max)
        filesystem_write(&f, sizeof(Vector3), &g->min_extents, &written);
        filesystem_write(&f, sizeof(Vector3), &g->max_extents, &written);

        if (skeleton) {
            u32 skin_vertex_count = g->skin_vertices ? g->vertex_count : 0;
            filesystem_write(&f, sizeof(u32), &skin_vertex_count, &written);
            if (skin_vertex_count) {
                filesystem_write(&f, sizeof(SKIN_VERTEX) * skin_vertex_count, g->skin_vertices, &written);
            }
        }
    }

    if (skeleton) {
        write_skeleton(&f, skeleton);
    }

    filesystem_close(&f);

    return true;
}

/**
 * @brief Imports an obj file. This reads the obj, creates geometry configs, then calls logic to write
 * those geometries out to a binary y_mesh file. That file can be used on the next load.
 *
 * @param obj_file A pointer to the obj file handle to be read.
 * @param out_y_mesh_filename The path to the y_mesh file to be written to.
 * @param out_geometries_darray A darray of geometries parsed from the file.
 * @return True on success; otherwise false.
 */
static b8 import_obj_file(FILE_HANDLE* obj_file, const char* out_y_mesh_filename, GEOMETRY_CONFIG** out_geometries_darray) {
    // Positions
    Vector3* positions = darray_reserve(Vector3, 16384);

    // Normals
    Vector3* normals = darray_reserve(Vector3, 16384);

    // Texture coordinates
    Vector2* tex_coords = darray_reserve(Vector2, 16384);

    // Groups
    MESH_GROUP_DATA* groups = darray_reserve(MESH_GROUP_DATA, 4);

    char material_file_name[512] = "";

    char name[512];
    yzero_memory(name, sizeof(char) * 512);
    u8 current_mat_name_count = 0;
    char material_names[32][64];

    char line_buf[512] = "";
    char* p = &line_buf[0];
    u64 line_length = 0;

    // index 0 is previous, 1 is previous before that.
    char prev_first_chars[2] = {0, 0};
    while (true) {
        if (!filesystem_read_line(obj_file, 511, &p, &line_length)) {
            break;
        }

        // Skip blank lines.
        if (line_length < 1) {
            continue;
        }

        char first_char = line_buf[0];

        switch (first_char) {
            case '#':
                // Skip comments
                continue;
            case 'v': {
                char second_char = line_buf[1];
                switch (second_char) {
                    case ' ': {
                        // Vertex position
                        Vector3 pos;
                        char t[2];
                        sscanf(
                            line_buf,
                            "%s %f %f %f",
                            t,
                            &pos.x,
                            &pos.y,
                            &pos.z);

                        darray_push(positions, pos);
                    } break;
                    case 'n': {
                        // Vertex normal
                        Vector3 norm;
                        char t[2];
                        sscanf(
                            line_buf,
                            "%s %f %f %f",
                            t,
                            &norm.x,
                            &norm.y,
                            &norm.z);

                        darray_push(normals, norm);
                    } break;
                    case 't': {
                        // Vertex texture coords.
                        Vector2 tex_coord;
                        char t[2];

                        // NOTE: Ignoring Z if present.
                        sscanf(
                            line_buf,
                            "%s %f %f",
                            t,
                            &tex_coord.x,
                            &tex_coord.y);

                        darray_push(tex_coords, tex_coord);
                    } break;
                }
            } break;
            case 's': {
            } break;
            case 'f': {
                // face
                // f 1/1/1 2/2/2 3/3/3  = pos/tex/norm pos/tex/norm pos/tex/norm
                MESH_FACE_DATA face;
                char t[2];

                u64 normal_count = darray_length(normals);
                u64 tex_coord_count = darray_length(tex_coords);

                if (normal_count == 0 || tex_coord_count == 0) {
                    sscanf(
                        line_buf,
                        "%s %d %d %d",
                        t,
                        &face.vertices[0].position_index,
                        &face.vertices[1].position_index,
                        &face.vertices[2].position_index);
                } else {
                    sscanf(
                        line_buf,
                        "%s %d/%d/%d %d/%d/%d %d/%d/%d",
                        t,
                        &face.vertices[0].position_index,
                        &face.vertices[0].texcoord_index,
                        &face.vertices[0].normal_index,

                        &face.vertices[1].position_index,
                        &face.vertices[1].texcoord_index,
                        &face.vertices[1].normal_index,

                        &face.vertices[2].position_index,
                        &face.vertices[2].texcoord_index,
                        &face.vertices[2].normal_index);
                }
                // Faces before any usemtl go to a group without a material.
                if (darray_length(groups) == 0) {
                    MESH_GROUP_DATA new_group;
                    new_group.faces = darray_reserve(MESH_FACE_DATA, 16384);
                    darray_push(groups, new_group);
                    material_names[0][0] = 0;
                    current_mat_name_count = 1;
                }
                u64 group_index = darray_length(groups) - 1;
                darray_push(groups[group_index].faces, face);
            } break;
            case 'u': {
                // Any time there is a usemtl, assume a new group.
                // New named group or smoothing group, all faces coming after should be added to it.
                MESH_GROUP_DATA new_group;
                new_group.faces = darray_reserve(MESH_FACE_DATA, 16384);
                darray_push(groups, new_group);

                // usemtl
                // Read the material name.
                char t[8];
                sscanf(line_buf, "%s %s", t, material_names[current_mat_name_count]);
                current_mat_name_count++;
            } break;
            case 'm': {
                // Material library file.
                char substr[7];

                sscanf(
                    line_buf,
                    "%s %s",
                    substr,
                    material_file_name);

                // If found, save off the material file name.
                if (strings_nequali(substr, "mtllib", 6)) {
                    // TODO: verification
                }
            } break;
            case 'g': {
                u64 group_count = darray_length(groups);

                // Process each group as a subobject.
                for (u64 i = 0; i < group_count; ++i) {
                    GEOMETRY_CONFIG new_data = {0};
                    string_ncopy(new_data.name, name, 255);
                    if (i > 0) {
                        string_append_int(new_data.name, new_data.name, i);
                    }
                    string_ncopy(new_data.material_name, material_names[i], 255);

                    process_subobject(positions, normals, tex_coords, groups[i].faces, &new_data);
                    new_data.vertex_count = darray_length(new_data.vertices);
                    new_data.vertex_size = sizeof(Vertex3D);
                    new_data.index_count = darray_length(new_data.indices);
                    new_data.index_size = sizeof(u32);

                    darray_push(*out_geometries_darray, new_data);

                    // Increment the number of objects.
                    darray_destroy(groups[i].faces);
                    yzero_memory(material_names[i], 64);
                }
                current_mat_name_count = 0;
                darray_clear(groups);
                yzero_memory(name, 512);

                // Read the name
                char t[2];
                sscanf(line_buf, "%s %s", t, name);

            } break;
        }

        prev_first_chars[1] = prev_first_chars[0];
        prev_first_chars[0] = first_char;
    }  // each line

    // Process the remaining group since the last one will not have been trigged
    // by the finding of a new name.
    // Process each group as a subobject.
    u64 group_count = darray_length(groups);
    for (u64 i = 0; i < group_count; ++i) {
        GEOMETRY_CONFIG new_data = {0};
        string_ncopy(new_data.name, name, 255);
        if (i > 0) {
            string_append_int(new_data.name, new_data.name, i);
        }
        string_ncopy(new_data.material_name, material_names[i], 255);

        process_subobject(positions, normals, tex_coords, groups[i].faces, &new_data);
        new_data.vertex_count = darray_length(new_data.vertices);
        new_data.vertex_size = sizeof(Vertex3D);
        new_data.index_count = darray_length(new_data.indices);
        new_data.index_size = sizeof(u32);

        darray_push(*out_geometries_darray, new_data);

        // Increment the number of objects.
        darray_destroy(groups[i].faces);
    }

    darray_destroy(groups);
    darray_destroy(positions);
    darray_destroy(normals);
    darray_destroy(tex_coords);

    if (string_length(material_file_name) > 0) {
        // Load up the material file
        char folder[VFS_PATH_MAX];
        string_directory_from_path(folder, out_y_mesh_filename);
        char full_mtl_path[VFS_PATH_MAX + 512];
        string_format(full_mtl_path, "%s%s", folder, material_file_name);

        // Process material library file.
        if (!import_obj_material_library_file(full_mtl_path)) {
            PRINT_ERROR("Error reading obj mtl file.");
        }
    }

    // De-duplicate geometry
    u32 count = darray_length(*out_geometries_darray);
    for (u64 i = 0; i < count; ++i) {
        GEOMETRY_CONFIG* g = &((*out_geometries_darray)[i]);
        PRINT_DEBUG("Geometry de-duplication process starting on geometry object named '%s'...", g->name);

        u32 new_vert_count = 0;
        Vertex3D* unique_verts = 0;
        geometry_deduplicate_vertices(g->vertex_count, g->vertices, g->index_count, g->indices, &new_vert_count, &unique_verts, 0, 0);

        // Destroy the old, large array...
        darray_destroy(g->vertices);

        // And replace with the de-duplicated one.
        g->vertices = unique_verts;
        g->vertex_count = new_vert_count;

        // Take a copy of the indices as a normal, non-darray
        if (g->index_count > 0) {
            u32* indices = yallocate(sizeof(u32) * g->index_count, MEMORY_TAG_ARRAY);
            ycopy_memory(indices, g->indices, sizeof(u32) * g->index_count);
            // Destroy the darray
            darray_destroy(g->indices);
            // Replace with the non-darray version.
            g->indices = indices;

            // Also generate tangents here, this way tangents are also stored in the output file.
            geometry_generate_tangents(g->vertex_count, g->vertices, g->index_count, g->indices);
        }
    }

    // Output a y_mesh file, which will be loaded in the future.
    return write_y_mesh_file(out_y_mesh_filename, name, count, *out_geometries_darray, 0);
}

static u32 gltf_skin_joint_of_node(const cgltf_skin* skin, const cgltf_node* node) {
    for (u32 i = 0; i < skin->joints_count; ++i) {
        if (skin->joints[i] == node) {
            return i;
        }
    }
    return INVALID_ID;
}

/**
 * @brief Reads the joints of a skin and every animation that moves them.
 *
 * @param out_joint_remap One per joint of the skin: its index in the skeleton, where parents come first.
 */
static SKELETON* import_gltf_skeleton(const cgltf_data* data, const cgltf_skin* skin, u32* out_joint_remap) {
    u32 joint_count = skin->joints_count;
    SKELETON* skeleton = yallocate_aligned(sizeof(SKELETON), 8, MEMORY_TAG_ARRAY);
    skeleton->joint_count = joint_count;
    skeleton->joints = yallocate_aligned(sizeof(SKELETON_JOINT) * joint_count, 8, MEMORY_TAG_ARRAY);

    for (u32 i = 0; i < joint_count; ++i) {
        out_joint_remap[i] = INVALID_ID;
    }

    // Place every joint after its parent.
    u32 placed = 0;
    while (placed < joint_count) {
        u32 placed_before = placed;
        for (u32 i = 0; i < joint_count; ++i) {
            if (out_joint_remap[i] != INVALID_ID) {
                continue;
            }
            const cgltf_node* node = skin->joints[i];

            // The nearest ancestor that is a joint too, and what the nodes in between do.
            Matrice4 offset = Matrice4_identity();
            u32 parent = INVALID_ID;
            for (const cgltf_node* n = node->parent; n; n = n->parent) {
                parent = gltf_skin_joint_of_node(skin, n);
                if (parent != INVALID_ID) {
                    break;
                }
                Matrice4 local;
                cgltf_node_transform_local(n, local.data);
                offset = Matrice4_multiply(offset, local);
            }
            if (parent != INVALID_ID && out_joint_remap[parent] == INVALID_ID) {
                continue;
            }

            SKELETON_JOINT* joint = &skeleton->joints[placed];
            string_ncopy(joint->name, node->name ? node->name : "joint", SKELETON_NAME_MAX_LENGTH - 1);
            joint->parent = parent == INVALID_ID ? -1 : (i32)out_joint_remap[parent];
            joint->parent_offset = offset;
            joint->translation = Vector3_zero();
            joint->rotation = Quaternion_identity();
            joint->scale = Vector3_one();
            if (node->has_matrix) {
                // Such a node can't be animated, so the matrix can be part of the offset.
                Matrice4 local;
                cgltf_node_transform_local(node, local.data);
                joint->parent_offset = Matrice4_multiply(local, offset);
            } else {
                if (node->has_translation) {
                    joint->translation = Vector3_create(node->translation[0], node->translation[1], node->translation[2]);
                }
                if (node->has_rotation) {
                    joint->rotation = (Quaternion){{{node->rotation[0], node->rotation[1], node->rotation[2], node->rotation[3]}}};
                }
                if (node->has_scale) {
                    joint->scale = Vector3_create(node->scale[0], node->scale[1], node->scale[2]);
                }
            }

            joint->inverse_bind = Matrice4_identity();
            if (skin->inverse_bind_matrices) {
                cgltf_accessor_read_float(skin->inverse_bind_matrices, i, joint->inverse_bind.data, 16);
            }

            out_joint_remap[i] = placed++;
        }
        if (placed == placed_before) {
            PRINT_ERROR("The joints of a glTF skin don't form a tree.");
            skeleton_destroy(skeleton);
            return 0;
        }
    }

    if (data->animations_count == 0) {
        return skeleton;
    }
    skeleton->clips = yallocate_aligned(sizeof(ANIMATION_CLIP) * data->animations_count, 8, MEMORY_TAG_ARRAY);
    for (u32 a = 0; a < data->animations_count; ++a) {
        const cgltf_animation* animation = &data->animations[a];
        ANIMATION_CLIP* clip = &skeleton->clips[skeleton->clip_count];
        if (animation->channels_count == 0) {
            continue;
        }
        clip->channels = yallocate_aligned(sizeof(ANIMATION_CHANNEL) * animation->channels_count, 8, MEMORY_TAG_ARRAY);
        clip->channel_count = 0;
        clip->duration = 0.0f;
        if (animation->name) {
            string_ncopy(clip->name, animation->name, SKELETON_NAME_MAX_LENGTH - 1);
        } else {
            string_format(clip->name, "animation_%u", a);
        }

        for (u32 i = 0; i < animation->channels_count; ++i) {
            const cgltf_animation_channel* source = &animation->channels[i];
            const cgltf_animation_sampler* sampler = source->sampler;
            u32 joint = source->target_node ? gltf_skin_joint_of_node(skin, source->target_node) : INVALID_ID;

            u32 path;
            if (source->target_path == cgltf_animation_path_type_translation) {
                path = ANIMATION_PATH_TRANSLATION;
            } else if (source->target_path == cgltf_animation_path_type_rotation) {
                path = ANIMATION_PATH_ROTATION;
            } else if (source->target_path == cgltf_animation_path_type_scale) {
                path = ANIMATION_PATH_SCALE;
            } else {
                joint = INVALID_ID;  // Morph target weights.
                path = 0;
            }
            if (joint == INVALID_ID) {
                PRINT_WARNING("Animation '%s': skipping a channel that doesn't move a joint.", clip->name);
                continue;
            }

            ANIMATION_CHANNEL* channel = &clip->channels[clip->channel_count];
            channel->joint = out_joint_remap[joint];
            channel->path = path;
            channel->interpolation = sampler->interpolation == cgltf_interpolation_type_step           ? ANIMATION_INTERPOLATION_STEP
                                     : sampler->interpolation == cgltf_interpolation_type_cubic_spline ? ANIMATION_INTERPOLATION_CUBIC
                                                                                                      : ANIMATION_INTERPOLATION_LINEAR;
            channel->key_count = sampler->input->count;

            u32 components = path == ANIMATION_PATH_ROTATION ? 4 : 3;
            u64 value_count = channel_value_count(channel);
            if (channel->key_count == 0 || channel->key_count > Y_MESH_MAX_KEYS || sampler->output->count * components != value_count) {
                PRINT_WARNING("Animation '%s': skipping a channel with a wrong number of keys.", clip->name);
                continue;
            }
            channel->times = yallocate_aligned(sizeof(f32) * channel->key_count, 4, MEMORY_TAG_ARRAY);
            channel->values = yallocate_aligned(sizeof(f32) * value_count, 4, MEMORY_TAG_ARRAY);
            b8 read = cgltf_accessor_unpack_floats(sampler->input, channel->times, channel->key_count) == channel->key_count &&
                      cgltf_accessor_unpack_floats(sampler->output, channel->values, value_count) == value_count;
            if (!read) {
                PRINT_WARNING("Animation '%s': skipping a channel that can't be read.", clip->name);
                yfree(channel->times);
                yfree(channel->values);
                channel->times = 0;
                channel->values = 0;
                continue;
            }
            if (channel->times[channel->key_count - 1] > clip->duration) {
                clip->duration = channel->times[channel->key_count - 1];
            }
            clip->channel_count++;
        }

        if (clip->channel_count == 0) {
            yfree(clip->channels);
            clip->channels = 0;
            continue;
        }
        skeleton->clip_count++;
    }
    return skeleton;
}

/** @brief True if a node draws the mesh with this skin. */
static b8 gltf_mesh_uses_skin(const cgltf_data* data, const cgltf_mesh* mesh, const cgltf_skin* skin) {
    for (u32 i = 0; i < data->nodes_count; ++i) {
        if (data->nodes[i].mesh == mesh && data->nodes[i].skin == skin) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Reads JOINTS_0 and WEIGHTS_0 of a primitive, one entry per glTF vertex.
 *
 * @return 0 if the primitive has none, or they are broken.
 */
static SKIN_VERTEX* import_gltf_skin_vertices(const cgltf_primitive* primitive, u32 vertex_count, const u32* joint_remap, u32 joint_count) {
    const cgltf_accessor* joints = 0;
    const cgltf_accessor* weights = 0;
    for (u32 i = 0; i < primitive->attributes_count; ++i) {
        const cgltf_attribute* attribute = &primitive->attributes[i];
        if (attribute->type == cgltf_attribute_type_joints) {
            if (attribute->index == 0) {
                joints = attribute->data;
            } else {
                PRINT_WARNING("Only %d joints per vertex are supported, ignoring the others.", SKIN_JOINTS_PER_VERTEX);
            }
        } else if (attribute->type == cgltf_attribute_type_weights && attribute->index == 0) {
            weights = attribute->data;
        }
    }
    if (!joints || !weights || vertex_count == 0 || joints->count != vertex_count || weights->count != vertex_count) {
        return 0;
    }

    SKIN_VERTEX* skin_vertices = yallocate_aligned(sizeof(SKIN_VERTEX) * vertex_count, 4, MEMORY_TAG_ARRAY);
    for (u32 v = 0; v < vertex_count; ++v) {
        cgltf_uint joint[SKIN_JOINTS_PER_VERTEX] = {0};
        cgltf_float weight[SKIN_JOINTS_PER_VERTEX] = {0};
        b8 valid = cgltf_accessor_read_uint(joints, v, joint, SKIN_JOINTS_PER_VERTEX) &&
                   cgltf_accessor_read_float(weights, v, weight, SKIN_JOINTS_PER_VERTEX);
        f32 sum = 0.0f;
        for (u32 i = 0; i < SKIN_JOINTS_PER_VERTEX; ++i) {
            if (weight[i] > 0.0f) {
                valid = valid && joint[i] < joint_count;
                sum += weight[i];
            }
        }
        if (!valid) {
            PRINT_WARNING("A glTF vertex has a joint that isn't in the skin.");
            yfree(skin_vertices);
            return 0;
        }
        for (u32 i = 0; i < SKIN_JOINTS_PER_VERTEX; ++i) {
            if (weight[i] > 0.0f) {
                skin_vertices[v].joints[i] = joint_remap[joint[i]];
                skin_vertices[v].weights[i] = weight[i] / sum;
            }
        }
        // A vertex no joint holds would collapse into the origin.
        if (sum <= 0.0f) {
            skin_vertices[v].weights[0] = 1.0f;
        }
    }
    return skin_vertices;
}

// Reads the .bin files beside a .gltf file, whose paths have a mount.
static cgltf_result gltf_buffer_read(const cgltf_memory_options* memory_options, const cgltf_file_options* file_options, const char* path, cgltf_size* size, void** data) {
    FILE_HANDLE file;
    if (!filesystem_exists(path) || !filesystem_open(path, FILE_MODE_READ, true, &file)) return cgltf_result_file_not_found;

    // cgltf asks for as much as the .gltf file says, or for the whole file with 0.
    u64 read_size = *size;
    if (read_size == 0 && !filesystem_size(&file, &read_size)) {
        filesystem_close(&file);
        return cgltf_result_io_error;
    }
    void* bytes = yallocate_aligned(read_size, 16, MEMORY_TAG_ARRAY);
    u64 bytes_read = 0;
    const b8 result = bytes && filesystem_read(&file, read_size, bytes, &bytes_read);
    filesystem_close(&file);
    if (!result) {
        if (bytes) yfree(bytes);
        return bytes ? cgltf_result_io_error : cgltf_result_out_of_memory;
    }
    *size = read_size;
    *data = bytes;
    return cgltf_result_success;
}

static void gltf_buffer_release(const cgltf_memory_options* memory_options, const cgltf_file_options* file_options, void* data) {
    if (data) yfree(data);
}

// glTF has linear color factors, materials have colors as on the screen.
static void gltf_color_get(const f32 factors[3], f32 out_color[3]) {
    for (u32 i = 0; i < 3; ++i) out_color[i] = powf(factors[i], 1.0f / 2.2f);
}

static b8 import_gltf_file(FILE_HANDLE* gltf_file, const char* path, const char* out_y_mesh_filename, GEOMETRY_CONFIG** out_geometries_darray, b8 is_binary, SKELETON** out_skeleton) {
    // read the file and parse it.
    if (!gltf_file || !out_y_mesh_filename || !out_geometries_darray) {
        PRINT_ERROR("Invalid parameters passed to import_gltf_file.");
        return false;
    }
    u8 *file_data = 0;
    u64 file_size = 0;
    if (is_binary) {
        if (!filesystem_size(gltf_file, &file_size)) {
            PRINT_ERROR("Failed to read binary glTF file '%s'.", path);
            filesystem_close(gltf_file);
            return false;
        }

        file_data = yallocate(sizeof(u8) * file_size, MEMORY_TAG_ARRAY);
        u64 read_size = 0;
        if (!filesystem_read_all_bytes(gltf_file, file_data, &read_size)) {
            PRINT_ERROR("Failed to read binary glTF file '%s'.", path);
            filesystem_close(gltf_file);
            return false;
        }
    } else {
        // If it's a glTF, we need to read it in a way that cgltf
        // can parse it correctly.
        filesystem_size(gltf_file, &file_size);
        if (file_size == 0) {
            PRINT_ERROR("File '%s' is empty.", path);
            return false;
        }
        file_data = yallocate(file_size, MEMORY_TAG_STRING);
        u64 bytes_read = 0;
        if (!filesystem_read(gltf_file, file_size, file_data, &bytes_read) || bytes_read != file_size) {
            PRINT_ERROR("Failed to read glTF file '%s'.", path);
            filesystem_close(gltf_file);
            yfree(file_data);
            return false;
        }
    }

    // Use cgltf to parse the file.
    cgltf_options options = {0};
    options.file.read = gltf_buffer_read;
    options.file.release = gltf_buffer_release;
    cgltf_data* data = 0;
    cgltf_result result = cgltf_parse(
        &options,
        file_data,
        file_size,
        &data);
    if (result != cgltf_result_success) {
        PRINT_ERROR("Failed to parse glTF file '%s'.", path);
        yfree(file_data);
        return false;
    }

    // Load the data.
    result = cgltf_load_buffers(
        &options,
        data,
        path);
    if (result != cgltf_result_success) {
        PRINT_ERROR("Failed to load buffers for glTF file '%s'. error: '%s'", path, cgltf_error_messages[result]);
        cgltf_free(data);
        yfree(file_data);
        return false;
    }

    // One skeleton per mesh file: the first skin's.
    const cgltf_skin* skin = data->skins_count && data->skins[0].joints_count && data->skins[0].joints_count <= 0xFFFF ? &data->skins[0] : 0;
    SKELETON* skeleton = 0;
    u32* joint_remap = 0;
    b8 has_skin_vertices = false;
    if (data->skins_count > 1) {
        PRINT_WARNING("glTF file '%s' has several skins, only the first one is used.", path);
    }
    if (skin) {
        joint_remap = yallocate_aligned(sizeof(u32) * skin->joints_count, 4, MEMORY_TAG_ARRAY);
        skeleton = import_gltf_skeleton(data, skin, joint_remap);
    }

    // Process the data and create geometry configs.
    for (u32 i = 0; i < data->meshes_count; ++i) {
        const cgltf_mesh* mesh = &data->meshes[i];
        GEOMETRY_CONFIG new_data = {0};
        string_ncopy(new_data.name, mesh->name ? mesh->name : "Unnamed Mesh", 255);

        // Process each primitive in the mesh.
        for (u32 j = 0; j < mesh->primitives_count; ++j) {
            const cgltf_primitive* primitive = &mesh->primitives[j];

            // Positions
            Vector3* positions = darray_reserve(Vector3, 16384);

            // Normals
            Vector3* normals = darray_reserve(Vector3, 16384);

            // Texture coordinates
            Vector2* tex_coords = darray_reserve(Vector2, 16384);

            // Faces
            MESH_FACE_DATA* faces = darray_reserve(MESH_FACE_DATA, primitive->indices ? primitive->indices->count / 3 : 16384);

            // Read attributes
            for (u32 k = 0; k < primitive->attributes_count; ++k) {
                const cgltf_attribute* attribute = &primitive->attributes[k];
                const cgltf_accessor* accessor = attribute->data;

                if (attribute->type == cgltf_attribute_type_position) {
                    for (u32 l = 0; l < accessor->count; ++l) {
                        cgltf_float pos_f[3];
                        cgltf_accessor_read_float(accessor, l, pos_f, 3);
                        Vector3 pos = Vector3_create(pos_f[0], pos_f[1], pos_f[2]);
                        darray_push(positions, pos);
                    }
                } else if (attribute->type == cgltf_attribute_type_normal) {
                    for (u32 l = 0; l < accessor->count; ++l) {
                        cgltf_float norm_f[3];
                        cgltf_accessor_read_float(accessor, l, norm_f, 3);
                        Vector3 norm = Vector3_create(norm_f[0], norm_f[1], norm_f[2]);
                        darray_push(normals, norm);
                    }
                } else if (attribute->type == cgltf_attribute_type_texcoord) {
                    for (u32 l = 0; l < accessor->count; ++l) {
                        cgltf_float tex_f[2];
                        cgltf_accessor_read_float(accessor, l, tex_f, 2);
                        // glTF counts v from the top, the engine (like OBJ) from the bottom: textures are flipped when loaded.
                        Vector2 tex = Vector2_create(tex_f[0], 1.0f - tex_f[1]);
                        darray_push(tex_coords, tex);
                    }
                }
            }
            // Read indices
            if (primitive->indices) {
                const cgltf_accessor* accessor = primitive->indices;
                for (u32 l = 0; l < accessor->count; l += 3) {
                    MESH_FACE_DATA face;
                    cgltf_uint i0, i1, i2;
                    cgltf_accessor_read_uint(accessor, l, &i0, 1);
                    cgltf_accessor_read_uint(accessor, l + 1, &i1, 1);
                    cgltf_accessor_read_uint(accessor, l + 2, &i2, 1);

                    face.vertices[0].position_index = i0 + 1;
                    face.vertices[1].position_index = i1 + 1;
                    face.vertices[2].position_index = i2 + 1;

                    // NOTE: Assumes that if normals/texcoords exist, they are indexed the same as positions.
                    face.vertices[0].normal_index = darray_length(normals) > 0 ? i0 + 1 : 0;
                    face.vertices[1].normal_index = darray_length(normals) > 0 ? i1 + 1 : 0;
                    face.vertices[2].normal_index = darray_length(normals) > 0 ? i2 + 1 : 0;

                    face.vertices[0].texcoord_index = darray_length(tex_coords) > 0 ? i0 + 1 : 0;
                    face.vertices[1].texcoord_index = darray_length(tex_coords) > 0 ? i1 + 1 : 0;
                    face.vertices[2].texcoord_index = darray_length(tex_coords) > 0 ? i2 + 1 : 0;

                    darray_push(faces, face);
                }
            } else {
                // Not indexed. Create faces from the vertex data.
                u32 vertex_count = darray_length(positions);
                for (u32 l = 0; l < vertex_count; l += 3) {
                    MESH_FACE_DATA face;

                    // Position indices
                    face.vertices[0].position_index = l + 1;
                    face.vertices[1].position_index = l + 2;
                    face.vertices[2].position_index = l + 3;

                    // Normal indices
                    if (darray_length(normals) > 0) {
                        face.vertices[0].normal_index = l + 1;
                        face.vertices[1].normal_index = l + 2;
                        face.vertices[2].normal_index = l + 3;
                    } else {
                        face.vertices[0].normal_index = 0;
                        face.vertices[1].normal_index = 0;
                        face.vertices[2].normal_index = 0;
                    }

                    // Texcoord indices
                    if (darray_length(tex_coords) > 0) {
                        face.vertices[0].texcoord_index = l + 1;
                        face.vertices[1].texcoord_index = l + 2;
                        face.vertices[2].texcoord_index = l + 3;
                    } else {
                        face.vertices[0].texcoord_index = 0;
                        face.vertices[1].texcoord_index = 0;
                        face.vertices[2].texcoord_index = 0;
                    }

                    darray_push(faces, face);
                }
            }
            // Process the subobject
            process_subobject(positions, normals, tex_coords, faces, &new_data);
            new_data.vertex_count = darray_length(new_data.vertices);
            new_data.vertex_size = sizeof(Vertex3D);
            new_data.index_count = darray_length(new_data.indices);
            new_data.index_size = sizeof(u32);
            new_data.skin_vertices = 0;
            if (skeleton && gltf_mesh_uses_skin(data, mesh, skin)) {
                u32 position_count = darray_length(positions);
                SKIN_VERTEX* source = import_gltf_skin_vertices(primitive, position_count, joint_remap, skeleton->joint_count);
                if (source && new_data.vertex_count) {
                    // The same order as the vertices: three per face.
                    new_data.skin_vertices = yallocate_aligned(sizeof(SKIN_VERTEX) * new_data.vertex_count, 4, MEMORY_TAG_ARRAY);
                    for (u32 v = 0; v < new_data.vertex_count; ++v) {
                        new_data.skin_vertices[v] = source[faces[v / 3].vertices[v % 3].position_index - 1];
                    }
                    has_skin_vertices = true;
                } else {
                    PRINT_WARNING("A primitive of skinned mesh '%s' has no usable joints and weights.", new_data.name);
                }
                if (source) {
                    yfree(source);
                }
            }
            // Set the material name if available
            if (primitive->material) {
                gltf_material_name(data, primitive->material, path, new_data.material_name);
            } else {
                string_ncopy(new_data.material_name, "default", 255);
            }
            // Add the geometry config to the output array.
            darray_push(*out_geometries_darray, new_data);
            // Clean up
            darray_destroy(positions);
            darray_destroy(normals);
            darray_destroy(tex_coords);
            darray_destroy(faces);
        }
    }
    if (joint_remap) {
        yfree(joint_remap);
    }
    // A skeleton that moves nothing is of no use.
    if (!has_skin_vertices) {
        skeleton_destroy(skeleton);
        skeleton = 0;
    }
    *out_skeleton = skeleton;

    // If there are no geometries, return false.
    if (darray_length(*out_geometries_darray) == 0) {
        PRINT_ERROR("No geometries found in glTF file '%s'.", path);
        cgltf_free(data);
        yfree(file_data);
        return false;
    }

    // De-duplicate geometry and generate tangents
    u32 count = darray_length(*out_geometries_darray);
    for (u64 i = 0; i < count; ++i) {
        GEOMETRY_CONFIG* g = &((*out_geometries_darray)[i]);
        PRINT_DEBUG("Geometry de-duplication process starting on geometry object named '%s'...", g->name);

        u32 new_vert_count = 0;
        Vertex3D* unique_verts = 0;
        SKIN_VERTEX* unique_skin = 0;
        geometry_deduplicate_vertices(g->vertex_count, g->vertices, g->index_count, g->indices, &new_vert_count, &unique_verts,
                                      g->skin_vertices, &unique_skin);

        // Destroy the old, large array...
        darray_destroy(g->vertices);
        if (g->skin_vertices) {
            yfree(g->skin_vertices);
        }

        // And replace with the de-duplicated one.
        g->skin_vertices = unique_skin;
        g->vertices = unique_verts;
        g->vertex_count = new_vert_count;

        // Take a copy of the indices as a normal, non-darray
        if (g->index_count > 0) {
            u32* indices = yallocate(sizeof(u32) * g->index_count, MEMORY_TAG_ARRAY);
            ycopy_memory(indices, g->indices, sizeof(u32) * g->index_count);
            // Destroy the darray
            darray_destroy(g->indices);
            // Replace with the non-darray version.
            g->indices = indices;

            // Also generate tangents here, this way tangents are also stored in the output file.
            geometry_generate_tangents(g->vertex_count, g->vertices, g->index_count, g->indices);
        }
    }

    // Process materials
    PRINT_DEBUG("Processing glTF materials...");
    for (u32 i = 0; i < data->materials_count; ++i) {
        const cgltf_material* material = &data->materials[i];

        MATERIAL_CONFIG m = material_config_default();
        gltf_material_name(data, material, path, m.name);
        m.shader_name = "shader.builtin.material";

        // What a glTF material leaves out makes it white, rough metal.
        m.metallic = 1.0f;
        if (material->has_pbr_metallic_roughness) {
            const cgltf_pbr_metallic_roughness* pbr = &material->pbr_metallic_roughness;
            gltf_color_get(pbr->base_color_factor, m.albedo.elements);
            m.albedo.a = pbr->base_color_factor[3];
            m.metallic = pbr->metallic_factor;
            m.roughness = pbr->roughness_factor;
            if (pbr->base_color_texture.texture) import_gltf_texture(data, pbr->base_color_texture.texture->image, path, m.map_names[MATERIAL_MAP_ALBEDO]);
            if (pbr->metallic_roughness_texture.texture) import_gltf_texture(data, pbr->metallic_roughness_texture.texture->image, path, m.map_names[MATERIAL_MAP_METALLIC_ROUGHNESS]);
        }
        if (material->normal_texture.texture) {
            import_gltf_texture(data, material->normal_texture.texture->image, path, m.map_names[MATERIAL_MAP_NORMAL]);
            m.normal_scale = material->normal_texture.scale;
        }
        if (material->occlusion_texture.texture) {
            import_gltf_texture(data, material->occlusion_texture.texture->image, path, m.map_names[MATERIAL_MAP_OCCLUSION]);
            m.occlusion = material->occlusion_texture.scale;
        }
        gltf_color_get(material->emissive_factor, m.emissive.elements);
        if (material->emissive_texture.texture) import_gltf_texture(data, material->emissive_texture.texture->image, path, m.map_names[MATERIAL_MAP_EMISSIVE]);
        if (material->has_emissive_strength) m.emissive_strength = material->emissive_strength.emissive_strength;
        if (material->alpha_mode == cgltf_alpha_mode_mask) {
            m.alpha = MATERIAL_ALPHA_CUTOUT;
            m.alpha_cutoff = material->alpha_cutoff;
        } else if (material->alpha_mode == cgltf_alpha_mode_blend) {
            m.alpha = MATERIAL_ALPHA_BLEND;
        }
        m.double_sided = material->double_sided;

        // Write the material file.
        if (!write_y_material_file(&m)) {
            PRINT_WARNING("Failed to write material file for glTF material: '%s'.", m.name);
        }
    }

    // set name
    char name[512];
    string_filename_from_path(name, out_y_mesh_filename);
    // Write the y_mesh file.
    if (!write_y_mesh_file(out_y_mesh_filename, name, darray_length(*out_geometries_darray), *out_geometries_darray, skeleton)) {
        PRINT_ERROR("Failed to write y_mesh file '%s'.", out_y_mesh_filename);
        cgltf_free(data);
        yfree(file_data);
        return false;
    }
    // Free the cgltf data.
    cgltf_free(data);
    // Now we can free the file data since we're done with everything
    yfree(file_data);
    PRINT_DEBUG("Successfully imported glTF file '%s' and wrote to '%s'.", path, out_y_mesh_filename);
    filesystem_close(gltf_file);

    return true;
}

static void process_subobject(Vector3* positions, Vector3* normals, Vector2* tex_coords, MESH_FACE_DATA* faces, GEOMETRY_CONFIG* out_data) {
    out_data->indices = darray_create(u32);
    out_data->vertices = darray_create(Vertex3D);
    b8 extent_set = false;
    yzero_memory(&out_data->min_extents, sizeof(Vector3));
    yzero_memory(&out_data->max_extents, sizeof(Vector3));

    u64 face_count = darray_length(faces);
    u64 normal_count = darray_length(normals);
    u64 tex_coord_count = darray_length(tex_coords);

    b8 skip_normals = false;
    b8 skip_tex_coords = false;
    if (normal_count == 0) {
        PRINT_DEBUG("No normals are present in this model, its faces get flat ones.");
        skip_normals = true;
    }
    if (tex_coord_count == 0) {
        PRINT_WARNING("No texture coordinates are present in this model.");
        skip_tex_coords = true;
    }
    for (u64 f = 0; f < face_count; ++f) {
        MESH_FACE_DATA face = faces[f];

        // Each vertex
        for (u64 i = 0; i < 3; ++i) {
            MESH_VERTEX_INDEX_DATA index_data = face.vertices[i];
            darray_push(out_data->indices, (u32)(i + (f * 3)));

            // Zeroed, so the tangent (generated later) doesn't keep vertices apart when de-duplicating.
            Vertex3D vert = {0};

            Vector3 pos = positions[index_data.position_index - 1];
            vert.position = pos;

            // Check extents - min
            if (pos.x < out_data->min_extents.x || !extent_set) {
                out_data->min_extents.x = pos.x;
            }
            if (pos.y < out_data->min_extents.y || !extent_set) {
                out_data->min_extents.y = pos.y;
            }
            if (pos.z < out_data->min_extents.z || !extent_set) {
                out_data->min_extents.z = pos.z;
            }

            // Check extents - max
            if (pos.x > out_data->max_extents.x || !extent_set) {
                out_data->max_extents.x = pos.x;
            }
            if (pos.y > out_data->max_extents.y || !extent_set) {
                out_data->max_extents.y = pos.y;
            }
            if (pos.z > out_data->max_extents.z || !extent_set) {
                out_data->max_extents.z = pos.z;
            }

            extent_set = true;

            if (skip_normals) {
                vert.normal = Vector3_create(0.0f, 0.0f, 1.0f); // Replaced below.
            } else {
                vert.normal = normals[index_data.normal_index - 1];
            }

            if (skip_tex_coords) {
                vert.texcoord = Vector2_zero();
            } else {
                vert.texcoord = tex_coords[index_data.texcoord_index - 1];
            }

            // TODO: Color. Hardcode to white for now.
            vert.color = Vector4_one();

            darray_push(out_data->vertices, vert);
        }
    }

    if (skip_normals && face_count > 0) {
        // The faces share no vertices yet, so each vertex gets its own face's normal.
        geometry_generate_normals((u32)darray_length(out_data->vertices), out_data->vertices, (u32)darray_length(out_data->indices), out_data->indices);
    }

    // Calculate the center based on the extents.
    for (u8 i = 0; i < 3; ++i) {
        out_data->center.elements[i] = (out_data->min_extents.elements[i] + out_data->max_extents.elements[i]) / 2.0f;
    }
}

// TODO: Load the material library file, and create material definitions from it.
// These definitions should be output to .y_material files. These .y_material files are then
// loaded when the material is acquired on mesh load.
// NOTE: This should eventually account for duplicate materials. When the .y_material
// files are written, if the file already exists the material should have something
// such as a number appended to its name and a warning thrown to the console. The artist
// should make sure material names are unique. When the material is acquired, the _original_
// existing material name would be used, which would visually be wrong and serve as additional
// reinforcement of the message for material uniqueness.
// Material configs should not be returned or used here.
/** @brief A material of a .mtl file, as far as it was read. */
typedef struct MTL_MATERIAL {
    MATERIAL_CONFIG config;
    f32 shininess;     // Ns, or 0 without one
    b8 has_roughness;  // Pr
} MTL_MATERIAL;

static MTL_MATERIAL mtl_material_begin(const char* name) {
    MTL_MATERIAL material = {.config = material_config_default()};
    material.config.shader_name = "shader.builtin.material";
    string_ncopy(material.config.name, name, MATERIAL_NAME_MAX_LENGTH);
    return material;
}

// These files describe highlights, not how rough a surface is, so that is worked out from them.
static b8 mtl_material_write(MTL_MATERIAL* material) {
    MATERIAL_CONFIG* config = &material->config;
    if (config->map_names[MATERIAL_MAP_METALLIC_ROUGHNESS][0]) {
        // A specular map: its bright places are smooth.
        if (!material->has_roughness) config->roughness = 1.0f;
        config->roughness_range = (Vector2){{{1.0f, 0.25f}}};
    } else if (!material->has_roughness) {
        const f32 shininess = material->shininess > 0.0f ? material->shininess : 8.0f;
        config->roughness = YCLAMP(ysqrt(2.0f / (shininess + 2.0f)), 0.15f, 0.92f);
        if (shininess <= 1.0f) config->roughness = YCLAMP(1.0f - shininess, 0.08f, 0.95f);
    }
    if (config->map_names[MATERIAL_MAP_EMISSIVE][0] && config->emissive.r + config->emissive.g + config->emissive.b == 0.0f) {
        config->emissive = (Vector3){{{1.0f, 1.0f, 1.0f}}};
    }
    const char* albedo_map = config->map_names[MATERIAL_MAP_ALBEDO];
    if (config->albedo.a < 1.0f || (albedo_map[0] && image_resource_has_transparency(albedo_map))) config->alpha = MATERIAL_ALPHA_BLEND;
    return write_y_material_file(config);
}

static b8 import_obj_material_library_file(const char* mtl_file_path) {
    PRINT_DEBUG("Importing obj .mtl file '%s'...", mtl_file_path);
    // Grab the .mtl file, if it exists, and read the material information.
    FILE_HANDLE mtl_file;
    if (!filesystem_open(mtl_file_path, FILE_MODE_READ, false, &mtl_file)) {
        PRINT_ERROR("Unable to open mtl file: %s", mtl_file_path);
        return false;
    }

    MTL_MATERIAL material = mtl_material_begin("");

    b8 hit_name = false;

    char* line = 0;
    char line_buffer[512];
    char* p = &line_buffer[0];
    u64 line_length = 0;
    while (true) {
        if (!filesystem_read_line(&mtl_file, 512, &p, &line_length)) {
            break;
        }
        // Trim the line first.
        line = string_trim(line_buffer);
        line_length = string_length(line);

        // Skip blank lines.
        if (line_length < 1) {
            continue;
        }

        char first_char = line[0];

        switch (first_char) {
            case '#':
                // Skip comments
                continue;
            case 'K': {
                char second_char = line[1];
                switch (second_char) {
                    case 'a':
                    case 'd': {
                        // Ambient/Diffuse color are treated the same at this level.
                        // ambient color is determined by the level.
                        char t[2];
                        sscanf(
                            line,
                            "%s %f %f %f",
                            t,
                            &material.config.albedo.r,
                            &material.config.albedo.g,
                            &material.config.albedo.b);

                    } break;
                    case 'e':
                        sscanf(line, "%*s %f %f %f", &material.config.emissive.r, &material.config.emissive.g, &material.config.emissive.b);
                        break;
                    case 's': {
                        // Specular color
                        char t[2];

                        // NOTE: Not using this for now.
                        f32 spec_rubbish = 0.0f;
                        sscanf(
                            line,
                            "%s %f %f %f",
                            t,
                            &spec_rubbish,
                            &spec_rubbish,
                            &spec_rubbish);
                    } break;
                }
            } break;
            case 'N': {
                char second_char = line[1];
                switch (second_char) {
                    case 's': {
                        // Specular exponent
                        char t[2];

                        sscanf(line, "%s %f", t, &material.shininess);
                    } break;
                }
            } break;
            case 'P':
                // Physically based values, which some programs add.
                if (line[1] == 'r' && sscanf(line, "%*s %f", &material.config.roughness) == 1) material.has_roughness = true;
                if (line[1] == 'm') sscanf(line, "%*s %f", &material.config.metallic);
                break;
            case 'd':
                // How opaque it is.
                sscanf(line, "%*s %f", &material.config.albedo.a);
                break;
            case 'm': {
                // map
                char substr[10];
                char texture_file_name[512];

                sscanf(
                    line,
                    "%s %s",
                    substr,
                    texture_file_name);

                //
                if (strings_nequali(substr, "map_Kd", 6)) {
                    // Is a diffuse texture map
                    string_filename_no_extension_from_path(material.config.map_names[MATERIAL_MAP_ALBEDO], texture_file_name);
                } else if (strings_nequali(substr, "map_Ks", 6)) {
                    // Is a specular texture map
                    string_filename_no_extension_from_path(material.config.map_names[MATERIAL_MAP_METALLIC_ROUGHNESS], texture_file_name);
                } else if (strings_nequali(substr, "map_Ke", 6)) {
                    string_filename_no_extension_from_path(material.config.map_names[MATERIAL_MAP_EMISSIVE], texture_file_name);
                } else if (strings_nequali(substr, "map_bump", 8)) {
                    // Is a bump texture map
                    string_filename_no_extension_from_path(material.config.map_names[MATERIAL_MAP_NORMAL], texture_file_name);
                }
            } break;
            case 'b': {
                // Some implementations use 'bump' instead of 'map_bump'.
                char substr[10];
                char texture_file_name[512];

                sscanf(
                    line,
                    "%s %s",
                    substr,
                    texture_file_name);
                if (strings_nequali(substr, "bump", 4)) {
                    // Is a bump (normal) texture map
                    string_filename_no_extension_from_path(material.config.map_names[MATERIAL_MAP_NORMAL], texture_file_name);
                }
            }
            case 'n': {
                // Some implementations use 'bump' instead of 'map_bump'.
                char substr[10];
                char material_name[512];

                sscanf(
                    line,
                    "%s %s",
                    substr,
                    material_name);
                if (strings_nequali(substr, "newmtl", 6)) {
                    // Is a material name.

                    if (hit_name) {
                        //  Write out a y_material file and move on.
                        if (!mtl_material_write(&material)) {
                            PRINT_ERROR("Unable to write y_material file.");
                            return false;
                        }
                    }

                    hit_name = true;

                    material = mtl_material_begin(material_name);
                }
            }
        }

    }  // each line

    // Write out the remaining y_material file.
    if (!mtl_material_write(&material)) {
        PRINT_ERROR("Unable to write y_material file.");
        return false;
    }

    filesystem_close(&mtl_file);
    return true;
}

// Writes a material where the mesh finds it by its name.
static b8 write_y_material_file(const MATERIAL_CONFIG* config) {
    char path[VFS_PATH_MAX];
    if (snprintf(path, sizeof(path), "res://materials/%s.y_material", config->name) >= (i32)sizeof(path)) return false;
    PRINT_DEBUG("Writing .y_material file '%s'...", path);
    return material_config_save(config, path);
}

static void gltf_material_name(const cgltf_data* data, const cgltf_material* material, const char* gltf_path, char* out_name) {
    char key[ASSET_KEY_MAX], path[VFS_PATH_MAX];
    asset_gltf_material_key(data, material, key);
    if (!asset_model_output_path(gltf_path, key, path) || !resource_name_from_path("materials", path, out_name, MATERIAL_NAME_MAX_LENGTH)) {
        string_ncopy(out_name, "DefaultMaterial", MATERIAL_NAME_MAX_LENGTH);
    }
}

// Writes an image that is inside a glTF file as a file. The name depends only on the model, so that importing it again
// replaces the file.
static b8 write_gltf_image(const cgltf_image* image, const char* path_without_extension, char* out_path) {
    const u8* bytes = 0;
    void* decoded = 0;
    u64 size = 0;
    const char* mime_type = image->mime_type ? image->mime_type : "";
    if (image->buffer_view) {
        bytes = cgltf_buffer_view_data(image->buffer_view);
        size = image->buffer_view->size;
    } else {
        // "data:image/png;base64,..."
        mime_type = image->uri + 5;
        const char* text = strstr(image->uri, ";base64,");
        if (text) {
            text += 8;
            u64 length = strlen(text);
            while (length && text[length - 1] == '=') --length;
            size = length * 3 / 4;
            const cgltf_options options = {0};
            if (size && cgltf_load_buffer_base64(&options, size, text, &decoded) == cgltf_result_success) bytes = decoded;
        }
    }
    const char* extension = strncmp(mime_type, "image/jpeg", 10) == 0 ? ".jpg" : strncmp(mime_type, "image/webp", 10) == 0 ? ".webp" : ".png";
    const b8 result = bytes && size && snprintf(out_path, VFS_PATH_MAX, "%s%s", path_without_extension, extension) < VFS_PATH_MAX &&
                      filesystem_write_file(out_path, bytes, size);
    free(decoded);  // cgltf uses malloc here.
    return result;
}

// The name under which the texture system finds an image of a glTF file. Stays empty if there is none.
static void import_gltf_texture(const cgltf_data* data, const cgltf_image* image, const char* gltf_path, char* out_name) {
    if (!image) return;
    char key[ASSET_KEY_MAX], path[VFS_PATH_MAX], image_path[VFS_PATH_MAX];
    if (asset_gltf_image_key(data, image, key)) {
        if (!asset_model_output_path(gltf_path, key, path) || !write_gltf_image(image, path, image_path)) {
            PRINT_ERROR("Unable to save the texture '%s' of '%s'.", key, gltf_path);
            return;
        }
        resource_name_from_path("textures", image_path, out_name, TEXTURE_NAME_MAX_LENGTH);
        return;
    }
    if (!image->uri) return;

    // A file of its own, beside the model.
    char uri[VFS_PATH_MAX];
    if (snprintf(uri, sizeof(uri), "%s", image->uri) >= (i32)sizeof(uri)) return;
    cgltf_decode_uri(uri);
    char folder[VFS_PATH_MAX];
    string_directory_from_path(folder, gltf_path);
    if (snprintf(path, sizeof(path), "%s%s", folder, uri) < (i32)sizeof(path) && vfs_path_normalize(path, image_path, sizeof(image_path)) &&
        filesystem_exists(image_path)) {
        resource_name_from_path("textures", image_path, out_name, TEXTURE_NAME_MAX_LENGTH);
        return;
    }
    // Or in the folder of all textures.
    string_filename_no_extension_from_path(out_name, uri);
}

RESOURCE_LOADER mesh_resource_loader_create(void) {
    if (!import_mutex.internal_data) {
        ymutex_create(&import_mutex);
    }
    RESOURCE_LOADER loader;
    loader.type = RESOURCE_TYPE_MESH;
    loader.custom_type = 0;
    loader.load = mesh_loader_load;
    loader.unload = mesh_loader_unload;
    loader.type_path = "models";

    return loader;
}
