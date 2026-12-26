#include "assets/asset_model.h"
#include "assets/asset_plugin.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "vendor/cgltf.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// More keys than any real channel has, to refuse broken files before allocating for them.
#define KEYS_MAX (1u << 24)

typedef struct GLTF {
    const ASSET_IMPORT_REQUEST* request;
    const cgltf_data* data;
    ASSET_DOC* doc;
    u32* node_places;  // Where each node of the file is in the document.
} GLTF;

//START Files
// Reads the .bin files beside a .gltf file, whose paths have a mount.
static cgltf_result buffer_read(const cgltf_memory_options* memory_options, const cgltf_file_options* file_options, const char* path, cgltf_size* size, void** data) {
    (void)memory_options;
    const ASSET_IMPORT_REQUEST* request = file_options->user_data;
    char normal_path[VFS_PATH_MAX];
    if (!vfs_path_normalize(path, normal_path, sizeof(normal_path))) return cgltf_result_file_not_found;
    request->source_add(request->user, normal_path, true);
    if (!filesystem_exists(normal_path)) return cgltf_result_file_not_found;
    u64 read_size = 0;
    void* bytes = filesystem_read_file(normal_path, &read_size);
    if (!bytes) return cgltf_result_io_error;
    // cgltf asks for as much as the .gltf file says, or for the whole file with 0.
    if (*size > read_size) {
        yfree(bytes);
        return cgltf_result_data_too_short;
    }
    if (*size == 0) *size = read_size;
    *data = bytes;
    return cgltf_result_success;
}

static void buffer_release(const cgltf_memory_options* memory_options, const cgltf_file_options* file_options, void* data) {
    (void)memory_options;
    (void)file_options;
    if (data) yfree(data);
}

static const char* result_text(cgltf_result result) {
    switch (result) {
        case cgltf_result_data_too_short: return "a file ends too early";
        case cgltf_result_unknown_format: return "it isn't a glTF file";
        case cgltf_result_invalid_json: return "its JSON is broken";
        case cgltf_result_invalid_gltf: return "it breaks the rules of glTF";
        case cgltf_result_file_not_found: return "a file that it needs is missing";
        case cgltf_result_io_error: return "a file can't be read";
        case cgltf_result_out_of_memory: return "there is no memory";
        case cgltf_result_legacy_gltf: return "it is glTF 1, and only 2 can be read";
        default: return "unknown error";
    }
}
//END Files

//START Materials
// glTF has linear color factors, materials have colors as on the screen.
static void color_set(const f32 factors[3], f32 out_color[3]) {
    for (u32 i = 0; i < 3; ++i) out_color[i] = powf(factors[i], 1.0f / 2.2f);
}

static u32 texture_index(const GLTF* gltf, const cgltf_texture_view* view) {
    const cgltf_image* image = view->texture ? view->texture->image : 0;
    return image ? (u32)(image - gltf->data->images) : ASSET_DOC_NONE;
}

static void texture_read(GLTF* gltf, const cgltf_image* image, ASSET_DOC_TEXTURE* out_texture) {
    ASSET_DOC* doc = gltf->doc;
    out_texture->name = asset_doc_text(doc, image->name);
    out_texture->path = "";
    const char* mime_type = image->mime_type ? image->mime_type : "";
    if (image->buffer_view) {
        out_texture->size = image->buffer_view->size;
        const u8* bytes = cgltf_buffer_view_data(image->buffer_view);
        u8* copy = bytes ? asset_doc_allocate(doc, out_texture->size) : 0;
        if (copy) memcpy(copy, bytes, out_texture->size);
        out_texture->bytes = copy;
    } else if (image->uri && strncmp(image->uri, "data:", 5) == 0) {
        // "data:image/png;base64,..."
        mime_type = image->uri + 5;
        const char* text = strstr(image->uri, ";base64,");
        u64 length = text ? strlen(text += 8) : 0;
        while (length && text[length - 1] == '=') --length;
        out_texture->size = length * 3 / 4;
        void* decoded = 0;
        const cgltf_options options = {0};
        if (out_texture->size && cgltf_load_buffer_base64(&options, out_texture->size, text, &decoded) == cgltf_result_success) {
            u8* copy = asset_doc_allocate(doc, out_texture->size);
            memcpy(copy, decoded, out_texture->size);
            out_texture->bytes = copy;
        }
        free(decoded);  // cgltf uses malloc here.
    } else if (image->uri) {
        char uri[VFS_PATH_MAX], path[VFS_PATH_MAX];
        if (snprintf(uri, sizeof(uri), "%s", image->uri) >= (i32)sizeof(uri)) return;
        cgltf_decode_uri(uri);
        if (!asset_import_texture_find(gltf->request, uri, path)) PRINT_WARNING("'%s' needs the texture '%s', which is missing.", gltf->request->path, uri);
        out_texture->path = asset_doc_text(doc, path);
        return;
    }
    out_texture->extension = strncmp(mime_type, "image/jpeg", 10) == 0 ? ".jpg" : strncmp(mime_type, "image/webp", 10) == 0 ? ".webp" : ".png";
    if (!out_texture->bytes) PRINT_ERROR("A texture inside '%s' can't be read.", gltf->request->path);
}

static ASSET_DOC_MATERIAL material_read(const GLTF* gltf, const cgltf_material* source) {
    ASSET_DOC_MATERIAL material = asset_doc_material_default();
    material.name = asset_doc_text(gltf->doc, source->name);
    // What a glTF material leaves out makes it white, rough metal.
    material.metallic = 1.0f;
    if (source->has_pbr_metallic_roughness) {
        const cgltf_pbr_metallic_roughness* pbr = &source->pbr_metallic_roughness;
        color_set(pbr->base_color_factor, material.albedo.elements);
        material.albedo.a = pbr->base_color_factor[3];
        material.metallic = pbr->metallic_factor;
        material.roughness = pbr->roughness_factor;
        material.textures[MATERIAL_MAP_ALBEDO] = texture_index(gltf, &pbr->base_color_texture);
        material.textures[MATERIAL_MAP_METALLIC_ROUGHNESS] = texture_index(gltf, &pbr->metallic_roughness_texture);
    }
    material.textures[MATERIAL_MAP_NORMAL] = texture_index(gltf, &source->normal_texture);
    if (source->normal_texture.texture) material.normal_scale = source->normal_texture.scale;
    material.textures[MATERIAL_MAP_OCCLUSION] = texture_index(gltf, &source->occlusion_texture);
    if (source->occlusion_texture.texture) material.occlusion = source->occlusion_texture.scale;
    material.textures[MATERIAL_MAP_EMISSIVE] = texture_index(gltf, &source->emissive_texture);
    color_set(source->emissive_factor, material.emissive.elements);
    if (source->has_emissive_strength) material.emissive_strength = source->emissive_strength.emissive_strength;
    if (source->alpha_mode == cgltf_alpha_mode_mask) {
        material.alpha = MATERIAL_ALPHA_CUTOUT;
        material.alpha_cutoff = source->alpha_cutoff;
    } else if (source->alpha_mode == cgltf_alpha_mode_blend) {
        material.alpha = MATERIAL_ALPHA_BLEND;
    }
    material.double_sided = source->double_sided;
    return material;
}
//END Materials

//START Meshes
// One item of `components` numbers per vertex. 0 if the file has another number of them.
static f32* floats_read(ASSET_DOC* doc, const cgltf_accessor* accessor, u32 vertex_count, u32 components) {
    if (accessor->count != vertex_count) return 0;
    f32* values = asset_doc_allocate(doc, sizeof(f32) * components * (u64)vertex_count);
    for (u32 v = 0; values && v < vertex_count; ++v) {
        if (!cgltf_accessor_read_float(accessor, v, values + (u64)v * components, components)) return 0;
    }
    return values;
}

static void colors_read(ASSET_DOC* doc, const cgltf_accessor* accessor, ASSET_DOC_PRIMITIVE* out) {
    f32* values = floats_read(doc, accessor, out->vertex_count, 4);
    // Three numbers have no alpha.
    for (u32 v = 0; values && accessor->type == cgltf_type_vec3 && v < out->vertex_count; ++v) values[v * 4 + 3] = 1.0f;
    out->colors = (Vector4*)values;
}

static u16* joints_read(ASSET_DOC* doc, const cgltf_accessor* accessor, u32 vertex_count) {
    if (accessor->count != vertex_count) return 0;
    u16* joints = asset_doc_allocate(doc, sizeof(u16) * SKIN_JOINTS_PER_VERTEX * (u64)vertex_count);
    for (u32 v = 0; joints && v < vertex_count; ++v) {
        cgltf_uint joint[SKIN_JOINTS_PER_VERTEX] = {0};
        if (!cgltf_accessor_read_uint(accessor, v, joint, SKIN_JOINTS_PER_VERTEX)) return 0;
        for (u32 i = 0; i < SKIN_JOINTS_PER_VERTEX; ++i) joints[v * SKIN_JOINTS_PER_VERTEX + i] = joint[i] > 0xFFFF ? 0xFFFF : (u16)joint[i];
    }
    return joints;
}

static b8 primitive_read(const GLTF* gltf, const cgltf_primitive* source, const char* mesh_name, ASSET_DOC_PRIMITIVE* out) {
    ASSET_DOC* doc = gltf->doc;
    const cgltf_accessor* positions = 0;
    for (u32 i = 0; i < source->attributes_count; ++i) {
        if (source->attributes[i].type == cgltf_attribute_type_position) positions = source->attributes[i].data;
    }
    if (source->type != cgltf_primitive_type_triangles || source->has_draco_mesh_compression || !positions || !positions->count) {
        PRINT_WARNING("'%s': a part of mesh '%s' is left out. Only triangles without Draco compression can be read.", gltf->request->path, mesh_name);
        return false;
    }

    *out = (ASSET_DOC_PRIMITIVE){.vertex_count = (u32)positions->count};
    out->material = source->material ? (u32)(source->material - gltf->data->materials) : ASSET_DOC_NONE;
    out->positions = (Vector3*)floats_read(doc, positions, out->vertex_count, 3);
    b8 has_more_joints = false;
    for (u32 i = 0; i < source->attributes_count; ++i) {
        const cgltf_attribute* attribute = &source->attributes[i];
        if (attribute->type == cgltf_attribute_type_normal) {
            out->normals = (Vector3*)floats_read(doc, attribute->data, out->vertex_count, 3);
        } else if (attribute->type == cgltf_attribute_type_tangent) {
            out->tangents = (Vector4*)floats_read(doc, attribute->data, out->vertex_count, 4);
        } else if (attribute->type == cgltf_attribute_type_texcoord && attribute->index < ASSET_DOC_UV_SETS) {
            Vector2* uvs = (Vector2*)floats_read(doc, attribute->data, out->vertex_count, 2);
            // glTF counts v from the top.
            for (u32 v = 0; uvs && v < out->vertex_count; ++v) uvs[v].y = 1.0f - uvs[v].y;
            out->uvs[attribute->index] = uvs;
        } else if (attribute->type == cgltf_attribute_type_color && attribute->index == 0) {
            colors_read(doc, attribute->data, out);
        } else if (attribute->type == cgltf_attribute_type_joints) {
            if (attribute->index == 0) out->joints = joints_read(doc, attribute->data, out->vertex_count);
            has_more_joints |= attribute->index > 0;
        } else if (attribute->type == cgltf_attribute_type_weights && attribute->index == 0) {
            out->weights = floats_read(doc, attribute->data, out->vertex_count, SKIN_JOINTS_PER_VERTEX);
        }
    }
    if (has_more_joints) PRINT_WARNING("'%s': only %d joints per vertex can be used, the others of mesh '%s' are left out.", gltf->request->path, SKIN_JOINTS_PER_VERTEX, mesh_name);
    if (!out->joints || !out->weights) {
        out->joints = 0;
        out->weights = 0;
    }

    if (source->indices) {
        // Broken files can have one or two too many.
        out->index_count = (u32)(source->indices->count / 3 * 3);
        out->indices = asset_doc_allocate(doc, sizeof(u32) * (u64)out->index_count);
        for (u32 i = 0; i < out->index_count; ++i) out->indices[i] = (u32)cgltf_accessor_read_index(source->indices, i);
        return out->index_count != 0;
    }
    out->vertex_count = out->vertex_count / 3 * 3;
    return out->vertex_count != 0;
}

static void mesh_read(const GLTF* gltf, const cgltf_mesh* source, ASSET_DOC_MESH* out_mesh) {
    out_mesh->name = asset_doc_text(gltf->doc, source->name);
    out_mesh->primitives = asset_doc_allocate(gltf->doc, sizeof(ASSET_DOC_PRIMITIVE) * source->primitives_count);
    for (u32 i = 0; i < source->primitives_count; ++i) {
        if (primitive_read(gltf, &source->primitives[i], out_mesh->name, &out_mesh->primitives[out_mesh->primitive_count])) ++out_mesh->primitive_count;
    }
}
//END Meshes

//START Nodes
static b8 is_in_scene(const cgltf_scene* scene, const cgltf_node* node) {
    while (node->parent) node = node->parent;
    for (u32 i = 0; i < scene->nodes_count; ++i) {
        if (scene->nodes[i] == node) return true;
    }
    return false;
}

static void node_read(GLTF* gltf, const cgltf_node* source, u32 place) {
    const cgltf_data* data = gltf->data;
    ASSET_DOC_NODE* node = &gltf->doc->nodes[place];
    *node = asset_doc_node_default();
    node->name = asset_doc_text(gltf->doc, source->name);
    if (source->parent) node->parent = gltf->node_places[source->parent - data->nodes];
    node->has_matrix = source->has_matrix;
    if (source->has_matrix) memcpy(node->matrix.data, source->matrix, sizeof(source->matrix));
    if (source->has_translation) node->translation = (Vector3){{{source->translation[0], source->translation[1], source->translation[2]}}};
    if (source->has_rotation) node->rotation = (Quaternion){{{source->rotation[0], source->rotation[1], source->rotation[2], source->rotation[3]}}};
    if (source->has_scale) node->scale = (Vector3){{{source->scale[0], source->scale[1], source->scale[2]}}};
    if (source->mesh) node->mesh = (u32)(source->mesh - data->meshes);
    if (source->skin) node->skeleton = (u32)(source->skin - data->skins);
    if (source->camera) node->camera = (u32)(source->camera - data->cameras);
    if (source->light) node->light = (u32)(source->light - data->lights);
    const cgltf_scene* scene = data->scene ? data->scene : data->scenes_count ? data->scenes : 0;
    node->is_outside = scene && !is_in_scene(scene, source);
    if (source->extras.data) node->extras = asset_doc_text(gltf->doc, source->extras.data);
}

// Parents first. cgltf_validate has made sure that there are no circles.
static void nodes_read(GLTF* gltf) {
    const u32 count = (u32)gltf->data->nodes_count;
    gltf->doc->nodes = asset_doc_allocate(gltf->doc, sizeof(ASSET_DOC_NODE) * count);
    gltf->node_places = asset_doc_allocate(gltf->doc, sizeof(u32) * count);
    for (u32 i = 0; i < count; ++i) gltf->node_places[i] = ASSET_DOC_NONE;
    for (u32 i = 0; i < count; ++i) {
        // Down from the topmost one of its parents that isn't there yet.
        while (gltf->node_places[i] == ASSET_DOC_NONE) {
            const cgltf_node* node = &gltf->data->nodes[i];
            while (node->parent && gltf->node_places[node->parent - gltf->data->nodes] == ASSET_DOC_NONE) node = node->parent;
            const u32 place = gltf->doc->node_count++;
            gltf->node_places[node - gltf->data->nodes] = place;
            node_read(gltf, node, place);
        }
    }
}

// A file without nodes is only a collection of meshes. All of them are shown.
static void nodes_make(ASSET_DOC* doc) {
    doc->nodes = asset_doc_allocate(doc, sizeof(ASSET_DOC_NODE) * doc->mesh_count);
    doc->node_count = doc->mesh_count;
    for (u32 i = 0; i < doc->node_count; ++i) {
        doc->nodes[i] = asset_doc_node_default();
        doc->nodes[i].mesh = i;
    }
}

static void skeleton_read(const GLTF* gltf, const cgltf_skin* source, ASSET_DOC_SKELETON* out) {
    out->name = asset_doc_text(gltf->doc, source->name);
    out->joint_count = (u32)source->joints_count;
    out->joints = asset_doc_allocate(gltf->doc, sizeof(u32) * out->joint_count);
    out->inverse_binds = asset_doc_allocate(gltf->doc, sizeof(Matrice4) * out->joint_count);
    for (u32 i = 0; i < out->joint_count; ++i) {
        out->joints[i] = gltf->node_places[source->joints[i] - gltf->data->nodes];
        out->inverse_binds[i] = asset_doc_node_default().matrix;
        if (source->inverse_bind_matrices) cgltf_accessor_read_float(source->inverse_bind_matrices, i, out->inverse_binds[i].data, 16);
    }
}

static void camera_read(const GLTF* gltf, const cgltf_camera* source, ASSET_DOC_CAMERA* out) {
    out->name = asset_doc_text(gltf->doc, source->name);
    if (source->type == cgltf_camera_type_orthographic) {
        const cgltf_camera_orthographic* camera = &source->data.orthographic;
        out->is_orthographic = true;
        out->fov_y = camera->ymag;
        out->aspect = camera->ymag != 0.0f ? camera->xmag / camera->ymag : 0.0f;
        out->near_clip = camera->znear;
        out->far_clip = camera->zfar;
    } else {
        const cgltf_camera_perspective* camera = &source->data.perspective;
        out->fov_y = camera->yfov;
        out->aspect = camera->has_aspect_ratio ? camera->aspect_ratio : 0.0f;
        out->near_clip = camera->znear;
        out->far_clip = camera->has_zfar ? camera->zfar : 0.0f;
    }
}

static void light_read(const GLTF* gltf, const cgltf_light* source, ASSET_DOC_LIGHT* out) {
    out->name = asset_doc_text(gltf->doc, source->name);
    out->type = source->type == cgltf_light_type_directional ? ASSET_DOC_LIGHT_DIRECTIONAL : source->type == cgltf_light_type_spot ? ASSET_DOC_LIGHT_SPOT : ASSET_DOC_LIGHT_POINT;
    out->color = (Vector3){{{source->color[0], source->color[1], source->color[2]}}};
    out->intensity = source->intensity;
    out->range = source->range;
    out->inner_angle = source->spot_inner_cone_angle;
    out->outer_angle = source->spot_outer_cone_angle;
}
//END Nodes

//START Animations
static b8 channel_read(const GLTF* gltf, const cgltf_animation_channel* source, const char* animation_name, ASSET_DOC_CHANNEL* out) {
    const cgltf_animation_sampler* sampler = source->sampler;
    if (!source->target_node) return false;  // For an extension.
    *out = (ASSET_DOC_CHANNEL){.node = gltf->node_places[source->target_node - gltf->data->nodes]};
    if (source->target_path == cgltf_animation_path_type_translation) {
        out->path = ANIMATION_PATH_TRANSLATION;
    } else if (source->target_path == cgltf_animation_path_type_rotation) {
        out->path = ANIMATION_PATH_ROTATION;
    } else if (source->target_path == cgltf_animation_path_type_scale) {
        out->path = ANIMATION_PATH_SCALE;
    } else {
        PRINT_WARNING("'%s': animation '%s' changes a shape, which isn't possible yet.", gltf->request->path, animation_name);
        return false;
    }
    out->interpolation = sampler->interpolation == cgltf_interpolation_type_step           ? ANIMATION_INTERPOLATION_STEP
                         : sampler->interpolation == cgltf_interpolation_type_cubic_spline ? ANIMATION_INTERPOLATION_CUBIC
                                                                                          : ANIMATION_INTERPOLATION_LINEAR;
    const u64 key_count = sampler->input->count;
    out->key_count = key_count > KEYS_MAX ? 0 : (u32)key_count;
    const u64 value_count = asset_doc_channel_value_count(out);
    if (!out->key_count || sampler->output->count * (out->path == ANIMATION_PATH_ROTATION ? 4 : 3) != value_count) {
        PRINT_WARNING("'%s': animation '%s' has a channel with a wrong number of keys, which is left out.", gltf->request->path, animation_name);
        return false;
    }
    out->times = asset_doc_allocate(gltf->doc, sizeof(f32) * out->key_count);
    out->values = asset_doc_allocate(gltf->doc, sizeof(f32) * value_count);
    if (cgltf_accessor_unpack_floats(sampler->input, out->times, out->key_count) == out->key_count &&
        cgltf_accessor_unpack_floats(sampler->output, out->values, value_count) == value_count) return true;
    PRINT_WARNING("'%s': animation '%s' has a channel that can't be read, which is left out.", gltf->request->path, animation_name);
    return false;
}

static void animation_read(const GLTF* gltf, const cgltf_animation* source, ASSET_DOC_ANIMATION* out) {
    out->name = asset_doc_text(gltf->doc, source->name);
    out->channels = asset_doc_allocate(gltf->doc, sizeof(ASSET_DOC_CHANNEL) * source->channels_count);
    for (u32 i = 0; i < source->channels_count; ++i) {
        if (channel_read(gltf, &source->channels[i], out->name, &out->channels[out->channel_count])) ++out->channel_count;
    }
}
//END Animations

#define READ_ALL(list, list_count, type, source, source_count, function)    \
    doc->list = asset_doc_allocate(doc, sizeof(type) * (source_count));     \
    doc->list_count = (u32)(source_count);                                  \
    for (u32 i = 0; i < doc->list_count; ++i) function(&gltf, &(source)[i], &doc->list[i]);

static b8 import_gltf(const ASSET_IMPORT_REQUEST* request, ASSET_DOC* doc) {
    u64 size = 0;
    u8* bytes = filesystem_read_file(request->path, &size);
    if (!bytes) return false;

    const cgltf_options options = {.file = {.read = buffer_read, .release = buffer_release, .user_data = (void*)request}};
    cgltf_data* data = 0;
    cgltf_result result = cgltf_parse(&options, bytes, size, &data);
    if (result == cgltf_result_success) result = cgltf_load_buffers(&options, data, request->path);
    if (result == cgltf_result_success) result = cgltf_validate(data);
    b8 is_read = result == cgltf_result_success;
    if (is_read) {
        GLTF gltf = {.request = request, .data = data, .doc = doc};
        READ_ALL(textures, texture_count, ASSET_DOC_TEXTURE, data->images, data->images_count, texture_read)
        doc->materials = asset_doc_allocate(doc, sizeof(ASSET_DOC_MATERIAL) * data->materials_count);
        doc->material_count = (u32)data->materials_count;
        for (u32 i = 0; i < doc->material_count; ++i) doc->materials[i] = material_read(&gltf, &data->materials[i]);
        READ_ALL(meshes, mesh_count, ASSET_DOC_MESH, data->meshes, data->meshes_count, mesh_read)
        nodes_read(&gltf);
        if (!doc->node_count) nodes_make(doc);
        READ_ALL(skeletons, skeleton_count, ASSET_DOC_SKELETON, data->skins, data->skins_count, skeleton_read)
        READ_ALL(cameras, camera_count, ASSET_DOC_CAMERA, data->cameras, data->cameras_count, camera_read)
        READ_ALL(lights, light_count, ASSET_DOC_LIGHT, data->lights, data->lights_count, light_read)
        if (ytext_get_b8(request->settings, "import_animations", true)) {
            READ_ALL(animations, animation_count, ASSET_DOC_ANIMATION, data->animations, data->animations_count, animation_read)
        }
        is_read = asset_doc_finish(doc, request->path);
    } else {
        PRINT_ERROR("'%s' can't be imported: %s.", request->path, result_text(result));
    }
    if (data) cgltf_free(data);
    yfree(bytes);
    return is_read;
}

const ASSET_IMPORTER_PLUGIN* asset_importer_gltf(void) {
    static const ASSET_IMPORTER_PLUGIN plugin = {.api_version = ASSET_PLUGIN_API_VERSION, .name = "gltf", .version = 1, .import = import_gltf};
    return &plugin;
}
