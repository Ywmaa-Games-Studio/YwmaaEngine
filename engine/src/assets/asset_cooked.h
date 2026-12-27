#pragma once

#include "assets/asset_types.h"
#include "core/content_hash.h"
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
 *     <ID of a texture>.<target>.y_texture  a picture, from a file of its own or from inside a model
 *     <ID of a texture>.png                 a picture that is inside a model, as it is there. Only programs with importers need it,
 *                                           for GPUs that can't read the format of the other file
 *
 * .y_model and .y_texture files are a list of chunks behind one another, each with the ID of its part. Places in them are in
 * bytes from the start, or from the start of the chunk, and are multiples of 16 for lists of numbers. Everything is
 * little-endian.
 */

#define ASSET_COOKED_MOUNT "cooked"
#define ASSET_COOKED_EXTENSION ".y_model"
#define ASSET_COOKED_TEXTURE_EXTENSION ".y_texture"
/** @brief Raise it when the form of the file, or what the cooker does with a document, changes. Files are then made again. */
#define ASSET_COOKED_VERSION 5

/** @brief What the files are for. Models are the same for all of them so far. Pictures are BC7 on PCs, ASTC on Android and Quest,
 * and as they are on the web. Without a screen they have no pixels, only their size. */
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
 * @param type ASSET_TYPE_MATERIAL and ASSET_TYPE_TEXTURE are files of their own kind.
 * @param out_path At least VFS_PATH_MAX bytes.
 */
YAPI void asset_cooked_path(ASSET_ID id, E_ASSET_TYPE type, E_ASSET_TARGET target, char* out_path);
/** @brief What the engine loads a texture inside a model by: the same on all targets, "cooked://<ID>". @param out_path At least VFS_PATH_MAX bytes. */
YAPI void asset_cooked_texture_name(ASSET_ID id, char* out_path);

/**
 * @brief Shows cooked:// where this program has its cooked files: in the assets of an app, or else in cache://.
 * Call it after the folder of res:// or cache:// changed.
 * @returns Whether it is an app.
 */
YAPI b8 asset_cooked_mount(void);

/** @brief Writes a cooked file to another place, without the times of its sources: the same sources give the same bytes then. */
YAPI b8 asset_cooked_copy(const char* from, const char* to);

//START Memory
/**
 * @brief What an asset takes once it is loaded, known without loading it. For models, with the materials and pictures inside
 * them. What is in files of its own isn't in it, as others may use it too.
 *
 * Slots in the engine's fixed lists are only counted. What each object in a scene needs, such as the vertices that its skeleton
 * has moved, isn't in it either.
 */
typedef struct ASSET_MEMORY_FOOTPRINT {
    /** @brief Skeletons and animations. The rest is on the GPU. */
    u64 cpu_persistent_bytes;
    /** @brief At most, while it is loaded: the file, and what is made of it for the GPU. */
    u64 cpu_load_scratch_bytes;
    u64 gpu_vertex_bytes;
    u64 gpu_index_bytes;
    /** @brief The vertices as they were bound, for the shader that moves them. */
    u64 gpu_skinning_bytes;
    /** @brief With all mipmaps, in the format of the target. */
    u64 gpu_texture_bytes;
    u32 geometry_count;
    u32 material_count;
    u32 texture_count;
    u32 skeleton_count;
    u32 bone_count;
    /** @brief Always 0 so far: the lights of models aren't loaded. */
    u32 light_count;
} ASSET_MEMORY_FOOTPRINT;

/** @brief Adds one to another. Of the scratch memory the larger counts, as they are loaded one after the other. */
YAPI void asset_footprint_add(ASSET_MEMORY_FOOTPRINT* footprint, const ASSET_MEMORY_FOOTPRINT* added);
//END Memory

//START Form
typedef enum E_COOKED_SOURCE {
    COOKED_SOURCE_MISSING,  // Looked for, and not there.
    COOKED_SOURCE_THERE,    // Only that it is there matters.
    COOKED_SOURCE_READ
} E_COOKED_SOURCE;

typedef CONTENT_HASH COOKED_HASH;

/** @brief A file that it was made of. */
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
    COOKED_CHUNK_ANIMATION,
    COOKED_CHUNK_TEXTURE
} E_COOKED_CHUNK;

typedef struct COOKED_CHUNK {
    ASSET_ID id;  // Of the part. The nodes have none.
    u64 offset;
    u64 size;     // 0: it is in a file of its own.
    u32 kind;     // E_COOKED_CHUNK
    u32 name;     // In the texts.
    ASSET_MEMORY_FOOTPRINT footprint;  // Of a mesh that is there once.
} COOKED_CHUNK;

/** @brief Behind it: the sources, the chunks, the places of the paths of all other files that were made (u32) and the texts. */
typedef struct COOKED_HEADER {
    RESOURCE_HEADER resource;
    u32 target;
    u32 importer_version;
    ASSET_ID id;      // Of the model, also in the file of a part. Of the texture.
    COOKED_HASH key;  // Of everything it was made of: the sources and versions.
    ASSET_MEMORY_FOOTPRINT footprint;  // Of all that is in the file, and of what was inside the model.
    u64 file_size;
    u32 source_count;
    u32 output_count;
    u32 chunk_count;
    u32 text_size;
    f32 box_min[3];  // Around the whole model as it stands before anything moves it. Not in files of parts and textures.
    f32 box_max[3];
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
    u32 slot;      // What the model calls it, "mat:Fur", or "". The same.
} COOKED_PRIMITIVE;

// A skeleton is its count (u32) and, from byte 16 on, these. Parents first, as skin vertices count them.
typedef struct COOKED_JOINT {
    SKELETON_JOINT joint;
    u32 node;
} COOKED_JOINT;

// An animation is its count of channels (u32), its count of events (u32), where those are (u32) and, from byte 16 on, these. The events are ANIMATION_EVENTs by their times.
typedef struct COOKED_CHANNEL {
    u32 node;
    u32 path;           // E_ANIMATION_PATH
    u32 interpolation;  // E_ANIMATION_INTERPOLATION
    u32 key_count;
    u32 times;
    u32 values;
} COOKED_CHANNEL;

typedef enum E_COOKED_TEXTURE {
    COOKED_TEXTURE_FLIPPED = 0x1,      // Begins with the lowest row, as materials need it.
    COOKED_TEXTURE_TRANSPARENT = 0x2,  // A pixel is less than fully opaque.
    COOKED_TEXTURE_FILE = 0x4,         // Not pixels but the picture file as it was.
} E_COOKED_TEXTURE;

// A texture is this and, from byte 32 on, its pixels with the mip levels behind one another.
typedef struct COOKED_TEXTURE {
    u32 format;  // E_TEXTURE_FORMAT
    u32 width;
    u32 height;
    u32 mip_levels;
    u64 size;  // Of what follows. 0 for ASSET_TARGET_HEADLESS.
    u32 flags;
    u32 reserved;
} COOKED_TEXTURE;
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
/**
 * @brief The texture in a file.
 * @param out_bytes What follows it, inside the file.
 * @returns 0 if there is none or it is broken.
 */
YAPI const COOKED_TEXTURE* asset_cooked_texture(const COOKED_FILE* file, const u8** out_bytes);
//END Reading
