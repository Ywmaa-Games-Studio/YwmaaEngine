#pragma once

#include "assets/asset_types.h"
#include "defines.h"
#include "math/math_types.h"
#include "memory/linear_allocator.h"
#include "resources/resource_types.h"

/**
 * A model as every file format has it, and none in particular: importers fill it, the cooker (assets/asset_cooker.h) and
 * exporters read it.
 *
 * - Everything is in the arena, and is freed in one call. Things refer to each other by their index, ASSET_DOC_NONE for none.
 * - Lists that a file doesn't have are 0, so an exporter can tell them from real ones.
 * - Right-handed. up_axis and meters_per_unit say how the file has it, asset_doc_normalize() makes it Y-up in meters.
 * - Triangles go counterclockwise. The v of texture coordinates counts from the bottom, as in USD and .obj, not as in glTF.
 * - Colors are as on the screen (sRGB), as in .y_material files. Rotations are x, y, z, w.
 */

#define ASSET_DOC_NONE 0xFFFFFFFFu
#define ASSET_DOC_UV_SETS 2

typedef enum E_ASSET_AXIS {
    ASSET_AXIS_Y,
    ASSET_AXIS_Z
} E_ASSET_AXIS;

typedef struct ASSET_DOC_NODE {
    const char* name;  // "" without one, as for everything here.
    u32 parent;        // Before this node.
    /** @brief The matrix counts, not the three values below. Such a node can't be animated. */
    b8 has_matrix;
    b8 is_hidden;
    /** @brief Not in the scene that the file shows. A mesh there isn't drawn. */
    b8 is_outside;
    Matrice4 matrix;
    Vector3 translation;
    Quaternion rotation;
    Vector3 scale;
    u32 mesh;
    u32 skeleton;  // Moves the mesh.
    u32 camera;
    u32 light;
    /** @brief The author's own properties as JSON, or 0. */
    const char* extras;
} ASSET_DOC_NODE;

/** @brief Triangles with one material. Each list has one item per vertex, or is 0. */
typedef struct ASSET_DOC_PRIMITIVE {
    u32 material;
    u32 vertex_count;
    Vector3* positions;
    Vector3* normals;
    Vector4* tangents;  // w is 1 or -1.
    Vector2* uvs[ASSET_DOC_UV_SETS];
    Vector4* colors;  // Linear, they are multiplied with the material's.
    /** @brief SKIN_JOINTS_PER_VERTEX of each per vertex. The joints are indices into ASSET_DOC_SKELETON.joints. */
    u16* joints;
    f32* weights;
    u32 index_count;
    u32* indices;  // Three per triangle. 0: the vertices are in order.
} ASSET_DOC_PRIMITIVE;

typedef struct ASSET_DOC_MESH {
    const char* name;
    const char* key;  // "mesh:Body" (assets/asset_model.h). asset_doc_finish() sets all keys.
    ASSET_DOC_PRIMITIVE* primitives;
    u32 primitive_count;
} ASSET_DOC_MESH;

/** @brief What a .y_material file has (material_loader.h). */
typedef struct ASSET_DOC_MATERIAL {
    const char* name;
    const char* key;
    Vector4 albedo;
    f32 metallic;
    f32 roughness;
    Vector2 roughness_range;
    Vector3 emissive;
    f32 emissive_strength;
    f32 normal_scale;
    f32 occlusion;
    E_MATERIAL_ALPHA alpha;
    f32 alpha_cutoff;
    b8 double_sided;
    /** @brief By E_MATERIAL_MAP. */
    u32 textures[MATERIAL_MAP_COUNT];
} ASSET_DOC_MATERIAL;

typedef struct ASSET_DOC_TEXTURE {
    const char* name;
    /** @brief Only for those inside the model: the others are assets of their own. */
    const char* key;
    /** @brief The bytes of an image file inside the model. 0: it is a file. */
    const u8* bytes;
    u64 size;
    /** @brief ".png", for those inside. */
    const char* extension;
    /** @brief "res://textures/bark.png". If the file is missing, what the model calls it. */
    const char* path;
} ASSET_DOC_TEXTURE;

typedef struct ASSET_DOC_SKELETON {
    const char* name;
    const char* key;
    u32 joint_count;
    u32* joints;             // Nodes, in the order of the file.
    Matrice4* inverse_binds;  // One per joint.
} ASSET_DOC_SKELETON;

typedef struct ASSET_DOC_CHANNEL {
    u32 node;
    E_ANIMATION_PATH path;
    E_ANIMATION_INTERPOLATION interpolation;
    u32 key_count;
    f32* times;
    f32* values;  // As in ANIMATION_CHANNEL.
} ASSET_DOC_CHANNEL;

typedef struct ASSET_DOC_ANIMATION {
    const char* name;
    const char* key;
    ASSET_DOC_CHANNEL* channels;
    u32 channel_count;
} ASSET_DOC_ANIMATION;

typedef struct ASSET_DOC_CAMERA {
    const char* name;
    b8 is_orthographic;
    f32 fov_y;        // Radians. For orthographic ones, half of the height that they see.
    f32 aspect;       // 0: that of the window.
    f32 near_clip;
    f32 far_clip;     // 0: no end.
} ASSET_DOC_CAMERA;

typedef enum E_ASSET_DOC_LIGHT {
    ASSET_DOC_LIGHT_DIRECTIONAL,
    ASSET_DOC_LIGHT_POINT,
    ASSET_DOC_LIGHT_SPOT
} E_ASSET_DOC_LIGHT;

typedef struct ASSET_DOC_LIGHT {
    const char* name;
    E_ASSET_DOC_LIGHT type;  // They shine along -Z of their node.
    Vector3 color;           // Linear.
    f32 intensity;           // Lux for directional ones, candela for the others.
    f32 range;               // 0: no end.
    f32 inner_angle;         // Radians from the middle, for spots.
    f32 outer_angle;
} ASSET_DOC_LIGHT;

typedef struct ASSET_DOC {
    LINEAR_ALLOCATOR arena;
    E_ASSET_AXIS up_axis;
    f32 meters_per_unit;

    ASSET_DOC_NODE* nodes;
    ASSET_DOC_MESH* meshes;
    ASSET_DOC_MATERIAL* materials;
    ASSET_DOC_TEXTURE* textures;
    ASSET_DOC_SKELETON* skeletons;
    ASSET_DOC_ANIMATION* animations;
    ASSET_DOC_CAMERA* cameras;
    ASSET_DOC_LIGHT* lights;
    u32 node_count;
    u32 mesh_count;
    u32 material_count;
    u32 texture_count;
    u32 skeleton_count;
    u32 animation_count;
    u32 camera_count;
    u32 light_count;
} ASSET_DOC;

/** @brief An empty one: Y-up, in meters. */
YAPI void asset_doc_create(ASSET_DOC* out_doc);
YAPI void asset_doc_destroy(ASSET_DOC* doc);

/** @brief Memory that lives as long as the document, filled with zeros. 0 for a size of 0. */
YAPI void* asset_doc_allocate(ASSET_DOC* doc, u64 size);
/** @brief A copy of a text in the document. "" for 0. */
YAPI const char* asset_doc_text(ASSET_DOC* doc, const char* text);

/** @brief What materials and nodes are like without any values. Use them for each, as zeros mean something else. */
YAPI ASSET_DOC_MATERIAL asset_doc_material_default(void);
YAPI ASSET_DOC_NODE asset_doc_node_default(void);

/**
 * @brief What importers call last: gives the parts their keys, and looks whether everything refers to something that is there.
 * Nobody has to check that again afterwards.
 * @returns False, with an error in the log.
 */
YAPI b8 asset_doc_finish(ASSET_DOC* doc, const char* source_name);

/**
 * @brief Makes a document Y-up and in meters.
 * @param scale Makes everything bigger, besides that. 1 for nothing.
 */
YAPI void asset_doc_normalize(ASSET_DOC* doc, f32 scale);

/** @brief Where a node puts things, relative to its parent. */
YAPI Matrice4 asset_doc_node_local(const ASSET_DOC_NODE* node);
/** @brief The same relative to the model. */
YAPI Matrice4 asset_doc_node_world(const ASSET_DOC* doc, u32 node);

/** @brief How many numbers a channel has. */
YAPI u64 asset_doc_channel_value_count(const ASSET_DOC_CHANNEL* channel);
