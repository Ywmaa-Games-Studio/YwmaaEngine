#pragma once

#include "assets/asset_types.h"
#include "core/uuid.h"
#include "defines.h"
#include "io/vfs.h"
#include "math/math_types.h"
#include "resources/resource_types.h"

struct GEOMETRY_CONFIG;

/**
 * What the cooker (assets/asset_cooker.h) makes, and the engine loads. All of it is in cooked://, which is .ywmaa/cache/assets
 * on PCs, and assets/cooked in apps, whose build makes it:
 *
 *     <ID of the model>.<target>.y_model    nodes, meshes, skeletons and animations
 *     <ID of a part>.<target>.y_model       only that part, with `separate_parts = true` in the .import file's [settings]
 *     <ID of a material>.y_material         as other materials, core/ytext.h
 *     <ID of a texture>.png                 a picture that is inside the model, as it is there
 *
 * A .y_model file is a list of chunks behind one another, each with the ID of its part. Places in it are in bytes from its
 * start, or from the start of the chunk, and are multiples of 16 for lists of numbers. Everything is little-endian.
 */

#define ASSET_COOKED_MOUNT "cooked"
#define ASSET_COOKED_EXTENSION ".y_model"
/** @brief Raise it when the form of the file, or what the cooker does with a document, changes. Files are then made again. */
#define ASSET_COOKED_VERSION 1

/** @brief What the files are for. Models are the same for all of them so far, pictures won't be. */
typedef enum E_ASSET_TARGET {
    ASSET_TARGET_PC,
    ASSET_TARGET_ANDROID,
    ASSET_TARGET_QUEST,
    ASSET_TARGET_WEB,
    ASSET_TARGET_HEADLESS,
    ASSET_TARGET_COUNT
} E_ASSET_TARGET;

/** @brief "pc", "android". */
YAPI const char* asset_target_name(E_ASSET_TARGET target);
YAPI b8 asset_target_from_name(const char* name, E_ASSET_TARGET* out_target);
/** @brief The one that this program was built for. */
YAPI E_ASSET_TARGET asset_target_current(void);

/**
 * @brief The path of the cooked file of an asset or a part.
 * @param type ASSET_TYPE_MATERIAL and ASSET_TYPE_TEXTURE are files of their own kind. Textures get no extension, as the names of
 * textures have none.
 * @param out_path At least VFS_PATH_MAX bytes.
 */
YAPI void asset_cooked_path(ASSET_ID id, E_ASSET_TYPE type, E_ASSET_TARGET target, char* out_path);

//START Form
typedef enum E_COOKED_SOURCE {
    COOKED_SOURCE_MISSING,  // Looked for, and not there.
    COOKED_SOURCE_THERE,    // Only that it is there matters.
    COOKED_SOURCE_READ
} E_COOKED_SOURCE;

typedef struct COOKED_HASH {
    u64 lo, hi;
} COOKED_HASH;

/** @brief A file that the model was made of. */
typedef struct COOKED_SOURCE {
    COOKED_HASH hash;  // Of its bytes.
    u64 size;
    i64 modified;      // filesystem_file_info(). 0 in apps.
    u32 path;          // In the texts.
    u32 state;         // E_COOKED_SOURCE
} COOKED_SOURCE;

typedef enum E_COOKED_CHUNK {
    COOKED_CHUNK_NODES = 1,
    COOKED_CHUNK_MESH,
    COOKED_CHUNK_SKELETON,
    COOKED_CHUNK_ANIMATION
} E_COOKED_CHUNK;

typedef struct COOKED_CHUNK {
    ASSET_ID id;  // Of the part. The nodes have none.
    u64 offset;
    u64 size;     // 0: it is in a file of its own.
    u32 kind;     // E_COOKED_CHUNK
    u32 name;     // In the texts.
} COOKED_CHUNK;

/** @brief Behind it: the sources, the chunks, the places of the paths of all other files that were made (u32) and the texts. */
typedef struct COOKED_HEADER {
    RESOURCE_HEADER resource;
    u32 target;
    u32 importer_version;
    ASSET_ID id;      // Of the model, also in the file of a part.
    COOKED_HASH key;  // Of everything it was made of: the sources and versions.
    u64 file_size;
    u32 source_count;
    u32 output_count;
    u32 chunk_count;
    u32 text_size;
} COOKED_HEADER;

#define COOKED_NONE 0xFFFFFFFFu

typedef enum E_COOKED_NODE {
    COOKED_NODE_MATRIX = 0x1,   // The matrix counts, not the other values.
    COOKED_NODE_HIDDEN = 0x2,
    COOKED_NODE_OUTSIDE = 0x4,  // Not in the scene that the file shows.
} E_COOKED_NODE;

// The nodes, parents first. Meshes and skeletons count those of their kind in the chunk list.
typedef struct COOKED_NODE {
    f32 matrix[16];
    f32 translation[3];
    f32 rotation[4];
    f32 scale[3];
    u32 parent;
    u32 mesh;
    u32 skeleton;
    u32 flags;
    u32 name;  // In the texts of the file.
    u32 reserved;
} COOKED_NODE;

// A mesh is its count (u32) and, from byte 16 on, these.
typedef struct COOKED_PRIMITIVE {
    f32 min[3];
    f32 max[3];
    u32 vertex_count;
    u32 index_count;
    u32 vertices;  // Vertex3D
    u32 skin;      // SKIN_VERTEX, or 0
    u32 indices;   // u32
    u32 material;  // The name that loads it. The place of a text in the chunk.
} COOKED_PRIMITIVE;

// A skeleton is its count (u32) and, from byte 16 on, these. Parents first, as skin vertices count them.
typedef struct COOKED_JOINT {
    SKELETON_JOINT joint;
    u32 node;
} COOKED_JOINT;

// An animation is its count of channels (u32) and, from byte 16 on, these.
typedef struct COOKED_CHANNEL {
    u32 node;
    u32 path;           // E_ANIMATION_PATH
    u32 interpolation;  // E_ANIMATION_INTERPOLATION
    u32 key_count;
    u32 times;
    u32 values;
} COOKED_CHANNEL;
//END Form

//START Reading
/** @brief A file in memory, checked as far as its lists go. */
typedef struct COOKED_FILE {
    u8* bytes;
    const COOKED_HEADER* header;
    const COOKED_SOURCE* sources;
    const u32* outputs;
    const COOKED_CHUNK* chunks;
    const char* texts;
} COOKED_FILE;

/**
 * @brief Reads a file.
 * @param lists_only Only what is in front of the chunks, for looking whether it is still right.
 * @returns False if it is missing, broken or of another version, without an error in the log: it has to be cooked again then.
 */
YAPI b8 asset_cooked_open(const char* path, b8 lists_only, COOKED_FILE* out_file);
YAPI void asset_cooked_close(COOKED_FILE* file);
/** @brief A text of the file. "" if the place is wrong. */
YAPI const char* asset_cooked_text(const COOKED_FILE* file, u32 place);

/**
 * @brief Loads a model as the engine draws it: one geometry for each place where a node puts a part of a mesh.
 * @param out_geometries Gets a darray. Give each back with geometry_system_config_dispose().
 * @param out_skeleton The first one that moves something, with its animations, or 0. Free it with skeleton_destroy().
 * @returns False, with an error in the log, and nothing to give back.
 */
YAPI b8 asset_cooked_model_load(const char* path, struct GEOMETRY_CONFIG** out_geometries, SKELETON** out_skeleton);
//END Reading
