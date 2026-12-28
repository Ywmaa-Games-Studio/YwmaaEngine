#pragma once

#include "assets/asset_handle.h"
#include "core/uuid.h"
#include "math/math_types.h"
#include "resources/texture_compress.h"

// Pre-defined resource types.
typedef enum E_RESOURCE_TYPE {
    RESOURCE_TYPE_TEXT,
    RESOURCE_TYPE_BINARY,
    RESOURCE_TYPE_IMAGE,
    RESOURCE_TYPE_MATERIAL,
    RESOURCE_TYPE_SHADER,
    RESOURCE_TYPE_MESH,
    RESOURCE_TYPE_SYSTEM_FONT,
    RESOURCE_TYPE_SKY,
    RESOURCE_TYPE_CUSTOM
} E_RESOURCE_TYPE;

/** @brief A magic number indicating the file as a ywmaa engine binary file. */
#define RESOURCE_MAGIC 0xcafef00d

/**
 * @brief The header data for binary resource types.
 */
typedef struct RESOURCE_HEADER {
    /** @brief A magic number indicating the file as a ywmaa engine binary file. */
    u32 magic_number;
    /** @brief The resource type. Maps to the enum resource_type. */
    u8 resource_type;
    /** @brief The format version this resource uses. */
    u8 version;
    /** @brief Reserved for future header data.. */
    u16 reserved;
} RESOURCE_HEADER;

typedef struct RESOURCE {
    u32 loader_id;
    const char* name;
    char* full_path;
    u64 data_size;
    void* data;
} RESOURCE;

typedef struct IMAGE_RESOURCE_DATA {
    u8 channel_count;
    u32 width;
    u32 height;
    /** @brief How many mip levels are in pixels, one after another (see image_mips.h). */
    u32 mip_levels;
    /** @brief How pixels are stored. Compressed ones are for the GPU only. */
    E_TEXTURE_FORMAT format;
    /** @brief Whether a pixel is less than fully opaque. */
    b8 has_transparency;
    u8* pixels;
    /** @brief The cooked file that pixels are in, or 0 if they are from malloc(). */
    void* file;
} IMAGE_RESOURCE_DATA;

/** @brief Parameters used when loading an image. */
typedef struct IMAGE_RESOURCE_PARAMS {
    /** @brief Indicates if the image should be flipped on the y-axis when loaded. */
    b8 flip_y;
    /** @brief Indicates if smaller versions of the image should be made too. */
    b8 generate_mips;
    /**
     * @brief The format to get, if the image can have it: sizes that aren't made of whole blocks, and pictures for
     * the UI (assets/asset_cooker.h), stay RGBA8.
     */
    E_TEXTURE_FORMAT format;
} IMAGE_RESOURCE_PARAMS;

/** @brief Determines face culling mode during rendering. */
typedef enum E_FACE_CULL_MODE {
    /** @brief No faces are culled. */
    FACE_CULL_MODE_NONE = 0x0,
    /** @brief Only front faces are culled. */
    FACE_CULL_MODE_FRONT = 0x1,
    /** @brief Only back faces are culled. */
    FACE_CULL_MODE_BACK = 0x2,
    /** @brief Both front and back faces are culled. */
    FACE_CULL_MODE_FRONT_AND_BACK = 0x3
} E_FACE_CULL_MODE;

#define TEXTURE_NAME_MAX_LENGTH 512

typedef enum E_TEXTURE_FLAG {
    /** @brief Indicates if the texture has transparency. */
    TEXTURE_FLAG_HAS_TRANSPARENCY = 0x1,
    /** @brief Indicates if the texture can be written (rendered) to. */
    TEXTURE_FLAG_IS_WRITEABLE = 0x2,
    /** @brief Indicates if the texture was created via wrapping vs traditional creation. */
    TEXTURE_FLAG_IS_WRAPPED = 0x4,
    /** @brief Indicates the texture is a depth texture. */
    TEXTURE_FLAG_DEPTH = 0x8,
    /** @brief Indicates the texture uses a floating-point HDR format (RGBA16F). */
    TEXTURE_FLAG_HDR = 0x10,
    /** @brief Indicates a texture to draw to in the format of the window, so that what draws to the window can draw to it too. */
    TEXTURE_FLAG_WINDOW_FORMAT = 0x20
} E_TEXTURE_FLAG;

/** @brief Holds bit flags for textures.. */
typedef u8 texture_flag_bits;

/**
 * @brief Represents various types of textures.
 */
typedef enum E_TEXTURE_TYPE {
    /** @brief A standard two-dimensional texture. */
    TEXTURE_TYPE_2D,
    /** @brief A cube texture, used for cubemaps. */
    TEXTURE_TYPE_CUBE,
    /** @brief Several two-dimensional layers of the same size. Only for writeable textures: each layer can be a render target. */
    TEXTURE_TYPE_2D_ARRAY
} E_TEXTURE_TYPE;

#define TEXTURE_MAX_LAYERS 4u

typedef struct TEXTURE {
    u32 id;
    E_TEXTURE_TYPE type;
    u32 width;
    u32 height;
    u8 channel_count;
    /** @brief Holds various flags for this texture. */
    texture_flag_bits flags;
    /** @brief How many mip levels the texture is created with. 0 means the same as 1: only the full size. */
    u8 mip_levels;
    /** @brief How many layers a TEXTURE_TYPE_2D_ARRAY has, at most TEXTURE_MAX_LAYERS. Other types ignore it. */
    u8 layer_count;
    /** @brief How the pixels are stored that it is created with. */
    E_TEXTURE_FORMAT format;
    u32 generation;
    char name[TEXTURE_NAME_MAX_LENGTH];
    void* internal_data;
} TEXTURE;

typedef enum E_TEXTURE_USE {
    TEXTURE_USE_UNKNOWN = 0x00,
    TEXTURE_USE_MAP_DIFFUSE = 0x01,
    TEXTURE_USE_MAP_METALLIC_ROUGHNESS = 0x02,
    TEXTURE_USE_MAP_NORMAL = 0x03,
    TEXTURE_USE_MAP_CUBEMAP = 0x04,
    TEXTURE_USE_MAP_OCCLUSION = 0x05,
    TEXTURE_USE_MAP_EMISSIVE = 0x06,
} E_TEXTURE_USE;

/** @brief Represents supported texture filtering modes. */
typedef enum E_TEXTURE_FILTER {
    /** @brief Nearest-neighbor filtering. */
    TEXTURE_FILTER_MODE_NEAREST = 0x0,
    /** @brief Linear (i.e. bilinear) filtering.*/
    TEXTURE_FILTER_MODE_LINEAR = 0x1
} E_TEXTURE_FILTER;

typedef enum E_TEXTURE_REPEAT {
    TEXTURE_REPEAT_REPEAT = 0x1,
    TEXTURE_REPEAT_MIRRORED_REPEAT = 0x2,
    TEXTURE_REPEAT_CLAMP_TO_EDGE = 0x3,
    TEXTURE_REPEAT_CLAMP_TO_BORDER = 0x4
} E_TEXTURE_REPEAT;

typedef struct TEXTURE_MAP {
    TEXTURE* texture;
    E_TEXTURE_USE use;
    /** @brief Texture filtering mode for minification. */
    E_TEXTURE_FILTER filter_minify;
    /** @brief Texture filtering mode for magnification. */
    E_TEXTURE_FILTER filter_magnify;
    /** @brief The repeat mode on the U axis (or X, or S) */
    E_TEXTURE_REPEAT repeat_u;
    /** @brief The repeat mode on the V axis (or Y, or T) */
    E_TEXTURE_REPEAT repeat_v;
    /** @brief The repeat mode on the W axis (or Z, or U) */
    E_TEXTURE_REPEAT repeat_w;
    /** @brief A pointer to internal, render API-specific data. Typically the internal sampler. */
    void* internal_data;
} TEXTURE_MAP;

typedef struct SYSTEM_FONT_FACE {
    char name[256];
} SYSTEM_FONT_FACE;

typedef struct SYSTEM_FONT_RESOURCE_DATA {
    // darray
    SYSTEM_FONT_FACE* fonts;
    u64 binary_size;
    void* font_binary;
} SYSTEM_FONT_RESOURCE_DATA;

#define MATERIAL_NAME_MAX_LENGTH 256

/** @brief How a material treats the alpha of its color: `alpha` in a .y_material file. */
typedef enum E_MATERIAL_ALPHA {
    /** @brief Alpha is ignored. */
    MATERIAL_ALPHA_OPAQUE,
    /** @brief Nothing is drawn where alpha is below alpha_cutoff, for leaves and fences. Shadows have the same holes. */
    MATERIAL_ALPHA_CUTOUT,
    /** @brief See-through. Such objects are sorted and drawn one by one after the others. */
    MATERIAL_ALPHA_BLEND
} E_MATERIAL_ALPHA;

/** @brief How light falls on a material: `light` in a .y_material file. The ready-made ones are assets/shaders/light_*.wgsl. */
typedef enum E_MATERIAL_LOOK {
    /** @brief What its shader says, which is realistic light without anything else. */
    MATERIAL_LOOK_OF_SHADER,
    /** @brief Realistic. */
    MATERIAL_LOOK_PBR,
    /** @brief In steps with hard edges, like a cartoon. */
    MATERIAL_LOOK_TOON,
    MATERIAL_LOOK_BLINN_PHONG,
    /** @brief Its own color, whatever shines on it. It still throws a shadow. */
    MATERIAL_LOOK_UNLIT,
    MATERIAL_LOOK_COUNT
} E_MATERIAL_LOOK;

/** @brief The textures of the built-in material, in the order in which shaders find them. */
typedef enum E_MATERIAL_MAP {
    MATERIAL_MAP_ALBEDO,
    /** @brief As in glTF: roughness is in green, metallic in blue. */
    MATERIAL_MAP_METALLIC_ROUGHNESS,
    MATERIAL_MAP_NORMAL,
    /** @brief How much light from all around reaches a place, in red. */
    MATERIAL_MAP_OCCLUSION,
    MATERIAL_MAP_EMISSIVE,
    MATERIAL_MAP_COUNT
} E_MATERIAL_MAP;

/** @brief How many textures a material can have. WebGPU has 16 per shader, and the engine needs some of them. */
#define MATERIAL_MAX_TEXTURES 8
/** @brief How many materials can change the whole picture, one after the other. See renderer/picture_effects.h. */
#define PICTURE_EFFECTS_MAX 8
#define MATERIAL_VALUE_NAME_MAX_LENGTH 64

/** @brief A value or texture of a .y_material file that only the material's own shader knows. */
typedef struct MATERIAL_CUSTOM_VALUE {
    char name[MATERIAL_VALUE_NAME_MAX_LENGTH];
    /** @brief 0 for a texture. */
    u32 number_count;
    f64* numbers;
    char texture_name[TEXTURE_NAME_MAX_LENGTH];
} MATERIAL_CUSTOM_VALUE;

/** @brief What is in a .y_material file. material_config_default() has the values of what a file leaves out. */
typedef struct MATERIAL_CONFIG {
    char name[MATERIAL_NAME_MAX_LENGTH];
    char* shader_name;
    /** @brief Colors are as on the screen (sRGB). All values are multiplied with their texture. */
    Vector4 albedo;
    f32 metallic;
    f32 roughness;
    /**
     * @brief What black and white in the texture mean for roughness, usually 0 and 1. {1, 0.25} reads a specular map, whose
     * bright places are smooth.
     */
    Vector2 roughness_range;
    Vector3 emissive;
    /** @brief Makes emissive brighter than the screen can show, so that it blooms. */
    f32 emissive_strength;
    f32 normal_scale;
    /** @brief How much of the occlusion texture is applied, 0 to 1. */
    f32 occlusion;
    /** @brief Takes the place of what its shader chose. light() and ambient() of the shader's own stay. */
    E_MATERIAL_LOOK look;
    E_MATERIAL_ALPHA alpha;
    f32 alpha_cutoff;
    b8 double_sided;
    /** @brief How wide its outline is, in meters. Below 0: what its shader says, or none. */
    f32 outline;
    /** @brief As on the screen. Only if has_outline_color, otherwise the shader chooses, or it is black. */
    Vector3 outline_color;
    b8 has_outline_color;
    /** @brief By E_MATERIAL_MAP, empty where the material has no texture. */
    char map_names[MATERIAL_MAP_COUNT][TEXTURE_NAME_MAX_LENGTH];

    /** @brief Only for materials with a shader of their own, which use none of the values and textures above. */
    MATERIAL_CUSTOM_VALUE* custom_values;
    u32 custom_value_count;
} MATERIAL_CONFIG;

/** @brief What is compiled into a shader's pipeline for some of its materials only, so that others don't pay for it. */
typedef enum E_SHADER_VARIANT {
    /** @brief Throws pixels away. Defines CUTOUT. */
    SHADER_VARIANT_CUTOUT = 0x1,
    /** @brief Draws back faces too. Defines DOUBLE_SIDED. */
    SHADER_VARIANT_DOUBLE_SIDED = 0x2,
    /** @brief Draws the outline and not the object itself. Defines OUTLINE. */
    SHADER_VARIANT_OUTLINE = 0x4,
    SHADER_VARIANT_COUNT = 8
} E_SHADER_VARIANT;

/** @brief Which faces a variant leaves out. An outline is the inner side of a larger object, except where that can be seen through. */
YINLINE E_FACE_CULL_MODE shader_variant_cull_mode(u32 variant, E_FACE_CULL_MODE usual) {
    if (variant & SHADER_VARIANT_DOUBLE_SIDED) return FACE_CULL_MODE_NONE;
    return (variant & SHADER_VARIANT_OUTLINE) && !(variant & SHADER_VARIANT_CUTOUT) ? FACE_CULL_MODE_FRONT : usual;
}

typedef struct MATERIAL {
    u32 id;
    u32 generation;
    u32 internal_id;
    char name[MATERIAL_NAME_MAX_LENGTH];
    /** @brief Where its values are in the material buffer. See material_system_value_set(). */
    u32 place;
    /** @brief In the order of its shader: E_MATERIAL_MAP for the built-in one. */
    TEXTURE_MAP maps[MATERIAL_MAX_TEXTURES];
    /** @brief What the maps show. Unset where there is no picture. */
    TEXTURE_HANDLE textures[MATERIAL_MAX_TEXTURES];
    u32 map_count;
    E_MATERIAL_ALPHA alpha;
    /** @brief E_SHADER_VARIANT bits. */
    u32 variant;
    /** @brief How far outside of its geometry something can be drawn, in meters: by the vertex() of its shader, and the outline. */
    f32 move_max;
    /** @brief How wide its outline is, in meters. 0 without one. */
    f32 outline_width;
    /** @brief The material says how wide it is, not the shader. */
    b8 is_outline_own;
    /** @brief The variant of its shader for the outline was asked for, and has to be released with the material. */
    b8 has_outline_variant;
    /** @brief The outline is drawn: it is wider than 0, and its shader is ready. */
    b8 has_outline;
    /** @brief Its shader is still being made. */
    b8 is_outline_pending;
    /** @brief Its shader has a vertex(). */
    b8 has_vertex;
    /** @brief Its shader has a picture(): it is for the whole picture, and nothing in the world can be drawn with it. */
    b8 is_picture;
    /** @brief The shape of its shadows can change with the time. */
    b8 has_animated_shadow;

    /** @brief Its shader in the material shader system, or INVALID_ID for UI. */
    u32 material_shader;
    /** @brief It has values, textures and pipelines. Until then, material_system_drawn_get() has another one to draw with. */
    b8 is_ready;
    /** @brief It has values and textures, for the version of the shader that is in use. */
    b8 is_bound;
    /** @brief What to bind it from again when the shader changes. Only if that isn't the built-in one with its usual look. */
    MATERIAL_CONFIG* config;

    /** @brief Its shader in the shader system. */
    u32 shader_id;
    /** @brief Its instance of the shader that draws its shadows one by one, or INVALID_ID. Only for material_has_own_shadow(). */
    u32 shadow_internal_id;
    /** @brief Its instance of the shader for picking, or INVALID_ID. Only with a vertex(). */
    u32 pick_internal_id;

    /** @brief Synced to the renderer's current frame number when the material has been applied that frame. */
    u32 render_frame_number;
    /** @brief The same for its shadows. */
    u32 shadow_frame_number;
    /** @brief The same for picking. */
    u32 pick_frame_number;
} MATERIAL;

/** @brief Its shadow needs its shader, because it has holes or a vertex(). All others are drawn with the same one. */
YINLINE b8 material_has_own_shadow(const MATERIAL* m) {
    return m->has_vertex || m->alpha == MATERIAL_ALPHA_CUTOUT;
}


/** @brief How many joints can move one vertex. */
#define SKIN_JOINTS_PER_VERTEX 4
#define SKELETON_NAME_MAX_LENGTH 64

/**
 * @brief Which joints move a vertex, and how much. Kept in its own array next to the vertices, so
 * meshes without a skeleton don't grow.
 */
typedef struct SKIN_VERTEX {
    /** @brief Indices into SKELETON.joints. */
    u16 joints[SKIN_JOINTS_PER_VERTEX];
    /** @brief One per joint, together they are 1. */
    f32 weights[SKIN_JOINTS_PER_VERTEX];
} SKIN_VERTEX;

typedef struct SKELETON_JOINT {
    char name[SKELETON_NAME_MAX_LENGTH];
    /** @brief Index of the parent joint, or -1. Parents always come before their children. */
    i32 parent;
    /** @brief What lies between this joint and its parent (nodes that aren't joints). Never animated. */
    Matrice4 parent_offset;
    /** @brief From the mesh's space to the joint's space, as the mesh was bound. */
    Matrice4 inverse_bind;
    // The rest pose, relative to the parent.
    Vector3 translation;
    Quaternion rotation;
    Vector3 scale;
} SKELETON_JOINT;

typedef enum E_ANIMATION_PATH {
    ANIMATION_PATH_TRANSLATION,
    ANIMATION_PATH_ROTATION,
    ANIMATION_PATH_SCALE,
} E_ANIMATION_PATH;

typedef enum E_ANIMATION_INTERPOLATION {
    ANIMATION_INTERPOLATION_LINEAR,
    ANIMATION_INTERPOLATION_STEP,
    ANIMATION_INTERPOLATION_CUBIC,
} E_ANIMATION_INTERPOLATION;

/** @brief The keys of one value (translation, rotation or scale) of one joint. */
typedef struct ANIMATION_CHANNEL {
    u32 joint;
    u32 path;           // E_ANIMATION_PATH
    u32 interpolation;  // E_ANIMATION_INTERPOLATION
    u32 key_count;
    /** @brief Seconds, rising, one per key. */
    f32* times;
    /**
     * @brief Per key: 3 numbers, or 4 for rotations (x, y, z, w). Cubic keys hold three such groups:
     * the tangent coming in, the value and the tangent going out.
     */
    f32* values;
} ANIMATION_CHANNEL;

/** @brief Something that happens at a time in a clip, such as a foot that touches the ground. */
typedef struct ANIMATION_EVENT {
    /** @brief In seconds, not after the clip's duration. */
    f32 time;
    /** @brief Of the sound. 1: as in the file. */
    f32 volume;
    /** @brief Heard then, without code. ASSET_ID_NONE: nothing. */
    ASSET_ID sound;
    /** @brief What code knows it by. Several can have the same one. */
    char name[SKELETON_NAME_MAX_LENGTH];
} ANIMATION_EVENT;

typedef struct ANIMATION_CLIP {
    char name[SKELETON_NAME_MAX_LENGTH];
    /** @brief In seconds: the time of the last key, or longer. */
    f32 duration;
    u32 channel_count;
    ANIMATION_CHANNEL* channels;
    u32 event_count;
    /** @brief By their times. */
    ANIMATION_EVENT* events;
} ANIMATION_CLIP;

/** @brief A named attachment socket authored relative to a skeleton joint. */
typedef struct SKELETON_SOCKET {
    char name[SKELETON_NAME_MAX_LENGTH];
    u32 joint;
    Vector3 position;
    Quaternion rotation;
    Vector3 scale;
} SKELETON_SOCKET;

/** @brief The joints of a skinned mesh and the animations that move them. See animation_system.h. */
typedef struct SKELETON {
    u32 joint_count;
    SKELETON_JOINT* joints;
    u32 clip_count;
    ANIMATION_CLIP* clips;
    u32 socket_count;
    SKELETON_SOCKET* sockets;
} SKELETON;

/** @brief Optional parameters used when loading a mesh. */
typedef struct MESH_RESOURCE_PARAMS {
    /**
     * @brief Set by the loader: the mesh's skeleton, or 0 if it has none. The caller owns it and
     * frees it with skeleton_destroy().
     */
    SKELETON* out_skeleton;
} MESH_RESOURCE_PARAMS;

#define GEOMETRY_NAME_MAX_LENGTH 256

/**
 * @brief Facts about a geometry, gathered once when it is loaded (see geometry_config_analyze()).
 * Automatic systems read these to pick a rendering path: culling today, meshlets later.
 */
typedef struct GEOMETRY_ANALYSIS {
    u32 vertex_count;
    u32 triangle_count;
} GEOMETRY_ANALYSIS;

/** @brief Sum of the GEOMETRY_ANALYSIS of everything visible in a scene, before frustum culling. */
typedef struct SCENE_ANALYSIS {
    u32 mesh_count;
    u32 geometry_count;  // One mesh can hold many geometries. Each is culled and drawn on its own.
    u32 max_geometry_triangles;
    u64 triangle_count;
} SCENE_ANALYSIS;

/** @brief Triangles on the GPU. What they are drawn with is said for each draw. */
typedef struct GEOMETRY {
    u32 id;
    u32 internal_id;
    u16 generation;
    /** @brief The center of the geometry in local coordinates. */
    Vector3 center;
    /** @brief The extents of the geometry in local coordinates. */
    Extents3D extents;
    GEOMETRY_ANALYSIS analysis;
    /** @brief Set for geometry that a skeleton can pose, see renderer/skinning.h. Its extents follow the pose. */
    struct SKIN_SOURCE* skin;
} GEOMETRY;

/** @brief Shader stages available in the system. */
typedef enum E_SHADER_STAGE {
    SHADER_STAGE_VERTEX = 0x00000001,
    SHADER_STAGE_GEOMETRY = 0x00000008,
    SHADER_STAGE_FRAGMENT = 0x00000010,
    SHADER_STAGE_COMPUTE = 0x00000020
} E_SHADER_STAGE;

/** @brief Available attribute types. */
typedef enum E_SHADER_ATTRIBUTE_TYPE {
    SHADER_ATTRIB_TYPE_FLOAT32 = 0U,
    SHADER_ATTRIB_TYPE_FLOAT32_2 = 1U,
    SHADER_ATTRIB_TYPE_FLOAT32_3 = 2U,
    SHADER_ATTRIB_TYPE_FLOAT32_4 = 3U,
    SHADER_ATTRIB_TYPE_MATRIX_4 = 4U,
    SHADER_ATTRIB_TYPE_INT8 = 5U,
    SHADER_ATTRIB_TYPE_UINT8 = 6U,
    SHADER_ATTRIB_TYPE_INT16 = 7U,
    SHADER_ATTRIB_TYPE_UINT16 = 8U,
    SHADER_ATTRIB_TYPE_INT32 = 9U,
    SHADER_ATTRIB_TYPE_UINT32 = 10U,
} E_SHADER_ATTRIBUTE_TYPE;

/** @brief Available uniform types. */
typedef enum E_SHADER_UNIFORM_TYPE {
    SHADER_UNIFORM_TYPE_FLOAT32 = 0U,
    SHADER_UNIFORM_TYPE_FLOAT32_2 = 1U,
    SHADER_UNIFORM_TYPE_FLOAT32_3 = 2U,
    SHADER_UNIFORM_TYPE_FLOAT32_4 = 3U,
    SHADER_UNIFORM_TYPE_INT8 = 4U,
    SHADER_UNIFORM_TYPE_UINT8 = 5U,
    SHADER_UNIFORM_TYPE_INT16 = 6U,
    SHADER_UNIFORM_TYPE_UINT16 = 7U,
    SHADER_UNIFORM_TYPE_INT32 = 8U,
    SHADER_UNIFORM_TYPE_UINT32 = 9U,
    SHADER_UNIFORM_TYPE_MATRIX_4 = 10U,
    SHADER_UNIFORM_TYPE_SAMPLER = 11U,
    SHADER_UNIFORM_TYPE_CUBE_SAMPLER = 12U,
    SHADER_UNIFORM_TYPE_DEPTH_SAMPLER = 13U,
    SHADER_UNIFORM_TYPE_DEPTH_ARRAY_SAMPLER = 14U,
    SHADER_UNIFORM_TYPE_CUSTOM = 255U
} E_SHADER_UNIFORM_TYPE;

YINLINE b8 shader_uniform_type_is_sampler(E_SHADER_UNIFORM_TYPE type) {
    return type >= SHADER_UNIFORM_TYPE_SAMPLER && type <= SHADER_UNIFORM_TYPE_DEPTH_ARRAY_SAMPLER;
}

YINLINE b8 shader_uniform_type_is_depth_sampler(E_SHADER_UNIFORM_TYPE type) {
    return type == SHADER_UNIFORM_TYPE_DEPTH_SAMPLER || type == SHADER_UNIFORM_TYPE_DEPTH_ARRAY_SAMPLER;
}

/**
 * @brief Defines shader scope, which indicates how
 * often it gets updated.
 */
typedef enum E_SHADER_SCOPE {
    /** @brief Global shader scope, generally updated once per frame. */
    SHADER_SCOPE_GLOBAL = 0,
    /** @brief Instance shader scope, generally updated "per-instance" of the shader. */
    SHADER_SCOPE_INSTANCE = 1,
    /** @brief Local shader scope, generally updated per-object */
    SHADER_SCOPE_LOCAL = 2
} E_SHADER_SCOPE;

/** @brief Configuration for an attribute. */
typedef struct SHADER_ATTRIBUTE_CONFIG {
    /** @brief The length of the name. */
    u8 name_length;
    /** @brief The name of the attribute. */
    char* name;
    /** @brief The size of the attribute. */
    u8 size;
    /** @brief The type of the attribute. */
    E_SHADER_ATTRIBUTE_TYPE type;
} SHADER_ATTRIBUTE_CONFIG;

/** @brief Configuration for a uniform. */
typedef struct SHADER_UNIFORM_CONFIG {
    /** @brief The length of the name. */
    u8 name_length;
    /** @brief The name of the uniform. */
    char* name;
    /** @brief The size of the uniform. */
    u16 size;
    /** @brief The location of the uniform. */
    u32 location;
    /** @brief The type of the uniform. */
    E_SHADER_UNIFORM_TYPE type;
    /** @brief The scope of the uniform. */
    E_SHADER_SCOPE scope;
    /**
     * @brief Each XR eye has its own value. In passes that draw for both eyes the uniform is an array of two, as WGSL lays
     * it out (16 bytes for a vec3), which the shader indexes by view_index. Elsewhere it is a single value.
     */
    b8 per_eye;
} SHADER_UNIFORM_CONFIG;

/**
 * @brief Configuration for a shader. Typically created and
 * destroyed by the shader resource loader, and set to the
 * properties found in a .shadercfg resource file.
 */
typedef struct SHADER_CONFIG {
    /** @brief The name of the shader to be created. */
    char* name;

    /** @brief Names that are defined in its WGSL files, separated by spaces. */
    char defines[64];

    /** @brief The face cull mode to be used. Default is BACK if not supplied. */
    E_FACE_CULL_MODE cull_mode;

    /** @brief The count of attributes. */
    u8 attribute_count;
    /** @brief The collection of attributes. Darray. */
    SHADER_ATTRIBUTE_CONFIG* attributes;

    /** @brief The count of uniforms. */
    u8 uniform_count;
    /** @brief The collection of uniforms. Darray. */
    SHADER_UNIFORM_CONFIG* uniforms;

    /** @brief The number of stages present in the shader. */
    u8 stage_count;
    /** @brief The collection of stages. Darray. */
    E_SHADER_STAGE* stages;
    /** @brief The collection of stage names. Must align with stages array. Darray. */
    char** stage_names;
    /** @brief The collection of stage file names to be loaded (one per stage). Must align with stages array. Darray. */
    char** vulkan_stage_filenames;
    char** webgpu_stage_filenames;

    // TODO: Convert these bools to flags.
    /** @brief Indicates if depth testing should be done. */
    b8 depth_test;
    /**
     * @brief Indicates if the results of depth testing should be written to the depth buffer.
     * NOTE: This is ignored if depth_test is false.
     */
    b8 depth_write;
    /** @brief Indicates if the shader reads the point lights: light_grid, in the globals' group after the uniforms. */
    b8 light_grid;
    /**
     * @brief Nobody waits for it: a backend that can makes its pipelines without stopping the frame. It can only be drawn with
     * once renderer_shader_variant_prepare() says so.
     */
    b8 is_async;
} SHADER_CONFIG;

/** @brief A sky (resources/loaders/sky_loader.h). */
typedef struct SKY_CONFIG {
    /** @brief The names of its pictures: right, left, up, down, front and back, which is the order of a cubemap. */
    char faces[6][TEXTURE_NAME_MAX_LENGTH];
} SKY_CONFIG;
