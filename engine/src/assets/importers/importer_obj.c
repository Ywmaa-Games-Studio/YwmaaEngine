#include "assets/asset_model.h"
#include "assets/asset_plugin.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "data_structures/darray.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "math/ymath.h"
#include "resources/image_decode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct OBJ_CORNER {
    u32 position, uv, normal;  // From 0. ASSET_DOC_NONE: the file has none.
} OBJ_CORNER;

typedef struct OBJ_PRIMITIVE {
    u32 mesh;
    u32 material;
    u32 first_corner;
    u32 corner_count;
} OBJ_PRIMITIVE;

typedef struct OBJ {
    const ASSET_IMPORT_REQUEST* request;
    ASSET_DOC* doc;
    // darrays
    Vector3* positions;
    Vector3* normals;
    Vector2* uvs;
    OBJ_CORNER* corners;
    OBJ_PRIMITIVE* primitives;
    const char** meshes;  // Names.
    ASSET_DOC_MATERIAL* materials;
    ASSET_DOC_TEXTURE* textures;
    u32 mesh;  // Where faces go.
    u32 material;
    u32 broken_count;
} OBJ;

//START Lines
static char* spaces_skip(char* c) {
    while (*c == ' ' || *c == '\t') ++c;
    return c;
}

// Ends the line at `text`, without spaces around it. Returns the next one, or 0.
static char* line_cut(char** text) {
    char* end = strchr(*text, '\n');
    char* next = end ? end + 1 : 0;
    if (!end) end = *text + strlen(*text);
    *text = spaces_skip(*text);
    while (end > *text && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) --end;
    *end = 0;
    return next;
}

// What comes after a command: "Body" for "g Body". 0 if the line has another command.
static char* line_value(char* line, const char* command) {
    const u64 length = strlen(command);
    if (strncmp(line, command, length) != 0) return 0;
    return line[length] == ' ' || line[length] == '\t' ? spaces_skip(line + length) : line[length] ? 0 : line + length;
}

// Names end at the first space, as in asset_model.c.
static const char* word_keep(ASSET_DOC* doc, char* word) {
    word[strcspn(word, " \t")] = 0;
    return asset_doc_text(doc, word);
}

static u32 floats_read(char* text, f32* out_values, u32 count) {
    for (u32 i = 0; i < count; ++i) {
        char* end = text;
        const f32 value = strtof(text, &end);
        if (end == text) return i;
        out_values[i] = value;
        text = end;
    }
    return count;
}
//END Lines

//START .mtl files
typedef struct MTL {
    ASSET_DOC_MATERIAL material;
    f32 shininess;     // Ns, or 0 without one
    b8 has_roughness;  // Pr
} MTL;

static u32 texture_add(OBJ* obj, char* name) {
    // "map_bump -bm 0.5 bark.png"
    if (name[0] == '-') {
        for (char* space; (space = strpbrk(name, " \t")) != 0;) name = spaces_skip(space);
    }
    if (!name[0]) return ASSET_DOC_NONE;
    char path[VFS_PATH_MAX];
    asset_import_texture_find(obj->request, name, path);
    const u32 count = (u32)darray_length(obj->textures);
    for (u32 i = 0; i < count; ++i) {
        if (strcmp(obj->textures[i].path, path) == 0) return i;
    }
    const ASSET_DOC_TEXTURE texture = {.name = "", .path = asset_doc_text(obj->doc, path)};
    darray_push(obj->textures, texture);
    return count;
}

// These files describe highlights, not how rough a surface is, so that is worked out from them.
static void material_end(OBJ* obj, MTL* mtl) {
    ASSET_DOC_MATERIAL* material = &mtl->material;
    if (material->textures[MATERIAL_MAP_METALLIC_ROUGHNESS] != ASSET_DOC_NONE) {
        // A specular map: its bright places are smooth.
        if (!mtl->has_roughness) material->roughness = 1.0f;
        material->roughness_range = (Vector2){{{1.0f, 0.25f}}};
    } else if (!mtl->has_roughness) {
        const f32 shininess = mtl->shininess > 0.0f ? mtl->shininess : 8.0f;
        material->roughness = YCLAMP(ysqrt(2.0f / (shininess + 2.0f)), 0.15f, 0.92f);
        if (shininess <= 1.0f) material->roughness = YCLAMP(1.0f - shininess, 0.08f, 0.95f);
    }
    if (material->textures[MATERIAL_MAP_EMISSIVE] != ASSET_DOC_NONE && material->emissive.r + material->emissive.g + material->emissive.b == 0.0f) {
        material->emissive = (Vector3){{{1.0f, 1.0f, 1.0f}}};
    }
    const u32 albedo = material->textures[MATERIAL_MAP_ALBEDO];
    const char* path = albedo != ASSET_DOC_NONE ? obj->textures[albedo].path : "";
    if (vfs_path_is(path)) obj->request->source_add(obj->request->user, path, true);
    if (material->albedo.a < 1.0f || (vfs_path_is(path) && image_file_has_transparency(path))) material->alpha = MATERIAL_ALPHA_BLEND;
    darray_push(obj->materials, *material);
}

static void materials_read(OBJ* obj, const char* library) {
    char path[VFS_PATH_MAX], joined[VFS_PATH_MAX];
    const char* slash = strrchr(obj->request->path, '/');
    const i32 folder_length = slash ? (i32)(slash - obj->request->path) + 1 : 0;
    if (snprintf(joined, sizeof(joined), "%.*s%s", folder_length, obj->request->path, library) >= (i32)sizeof(joined) ||
        !vfs_path_normalize(joined, path, sizeof(path))) return;
    obj->request->source_add(obj->request->user, path, true);
    u64 size = 0;
    char* text = filesystem_exists(path) ? filesystem_read_file(path, &size) : 0;
    if (!text) {
        PRINT_WARNING("'%s' needs '%s', which is missing.", obj->request->path, path);
        return;
    }

    MTL mtl;
    b8 has_material = false;
    for (char *line = text, *next; line; line = next) {
        next = line_cut(&line);
        char* value;
        ASSET_DOC_MATERIAL* material = &mtl.material;
        if ((value = line_value(line, "newmtl"))) {
            if (has_material) material_end(obj, &mtl);
            has_material = true;
            mtl = (MTL){.material = asset_doc_material_default()};
            material->name = word_keep(obj->doc, value);
        } else if (!has_material) {
            continue;
        } else if ((value = line_value(line, "Kd")) || (value = line_value(line, "Ka"))) {
            floats_read(value, material->albedo.elements, 3);  // The last one counts.
        } else if ((value = line_value(line, "Ke"))) {
            floats_read(value, material->emissive.elements, 3);
        } else if ((value = line_value(line, "Ns"))) {
            floats_read(value, &mtl.shininess, 1);
        } else if ((value = line_value(line, "Pr"))) {
            // Physically based values, which some programs add.
            mtl.has_roughness = floats_read(value, &material->roughness, 1) == 1;
        } else if ((value = line_value(line, "Pm"))) {
            floats_read(value, &material->metallic, 1);
        } else if ((value = line_value(line, "d"))) {
            floats_read(value, &material->albedo.a, 1);
        } else if ((value = line_value(line, "map_Kd"))) {
            material->textures[MATERIAL_MAP_ALBEDO] = texture_add(obj, value);
        } else if ((value = line_value(line, "map_Ks"))) {
            material->textures[MATERIAL_MAP_METALLIC_ROUGHNESS] = texture_add(obj, value);
        } else if ((value = line_value(line, "map_Ke"))) {
            material->textures[MATERIAL_MAP_EMISSIVE] = texture_add(obj, value);
        } else if ((value = line_value(line, "map_bump")) || (value = line_value(line, "map_Bump")) || (value = line_value(line, "bump"))) {
            material->textures[MATERIAL_MAP_NORMAL] = texture_add(obj, value);
        }
    }
    if (has_material) material_end(obj, &mtl);
    yfree(text);
}

static u32 material_find(OBJ* obj, const char* name) {
    const u32 count = (u32)darray_length(obj->materials);
    for (u32 i = 0; i < count; ++i) {
        if (strcmp(obj->materials[i].name, name) == 0) return i;
    }
    PRINT_WARNING("'%s': there is no material '%s'.", obj->request->path, name);
    return ASSET_DOC_NONE;
}
//END .mtl files

//START Faces
// Numbers from 1, or from the end if they are below 0.
static b8 corner_index(char** text, u64 count, u32* out_index) {
    char* end = *text;
    const long number = strtol(*text, &end, 10);
    *out_index = ASSET_DOC_NONE;
    if (end == *text) return true;  // "1//3"
    *text = end;
    const i64 index = number < 0 ? (i64)count + number : (i64)number - 1;
    if (index < 0 || index >= (i64)count) return false;
    *out_index = (u32)index;
    return true;
}

static void primitive_begin(OBJ* obj) {
    const OBJ_PRIMITIVE primitive = {.mesh = obj->mesh, .material = obj->material, .first_corner = (u32)darray_length(obj->corners)};
    darray_push(obj->primitives, primitive);
}

// "1/1/1 2/2/2 3/3/3", with any number of corners.
static void face_read(OBJ* obj, char* text) {
    if (!darray_length(obj->meshes)) {
        // Before any name.
        const char* name = "";
        darray_push(obj->meshes, name);
    }
    const u64 primitive_count = darray_length(obj->primitives);
    if (!primitive_count || obj->primitives[primitive_count - 1].mesh != obj->mesh || obj->primitives[primitive_count - 1].material != obj->material) primitive_begin(obj);
    OBJ_CORNER first = {0}, last = {0};
    u32 count = 0;
    for (text = spaces_skip(text); *text; text = spaces_skip(text)) {
        OBJ_CORNER corner = {ASSET_DOC_NONE, ASSET_DOC_NONE, ASSET_DOC_NONE};
        b8 is_right = corner_index(&text, darray_length(obj->positions), &corner.position) && corner.position != ASSET_DOC_NONE;
        if (is_right && *text == '/') is_right = (++text, corner_index(&text, darray_length(obj->uvs), &corner.uv));
        if (is_right && *text == '/') is_right = (++text, corner_index(&text, darray_length(obj->normals), &corner.normal));
        if (!is_right || (*text && *text != ' ' && *text != '\t')) {
            ++obj->broken_count;
            return;
        }
        if (count >= 2) {
            darray_push(obj->corners, first);
            darray_push(obj->corners, last);
            darray_push(obj->corners, corner);
        }
        if (count == 0) first = corner;
        last = corner;
        ++count;
    }
}
//END Faces

static void text_read(OBJ* obj, char* text) {
    // Each group ("g") is a mesh. Files without groups may still have named objects ("o").
    const b8 has_groups = strncmp(text, "g ", 2) == 0 || strstr(text, "\ng ") != 0;
    f32 numbers[3];
    for (char *line = text, *next; line; line = next) {
        next = line_cut(&line);
        char* value;
        if (line[0] == 'v') {
            if ((value = line_value(line, "v"))) {
                if (floats_read(value, numbers, 3) != 3) ++obj->broken_count, memset(numbers, 0, sizeof(numbers));
                const Vector3 position = {{{numbers[0], numbers[1], numbers[2]}}};
                darray_push(obj->positions, position);
            } else if ((value = line_value(line, "vn"))) {
                if (floats_read(value, numbers, 3) != 3) ++obj->broken_count, memset(numbers, 0, sizeof(numbers));
                const Vector3 normal = {{{numbers[0], numbers[1], numbers[2]}}};
                darray_push(obj->normals, normal);
            } else if ((value = line_value(line, "vt"))) {
                numbers[1] = 0.0f;
                if (!floats_read(value, numbers, 2)) ++obj->broken_count, numbers[0] = 0.0f;
                const Vector2 uv = {{{numbers[0], numbers[1]}}};
                darray_push(obj->uvs, uv);
            }
        } else if ((value = line_value(line, "f"))) {
            face_read(obj, value);
        } else if ((value = line_value(line, "usemtl"))) {
            obj->material = material_find(obj, word_keep(obj->doc, value));
        } else if ((value = line_value(line, has_groups ? "g" : "o"))) {
            obj->mesh = (u32)darray_length(obj->meshes);
            const char* name = word_keep(obj->doc, value);
            darray_push(obj->meshes, name);
        } else if ((value = line_value(line, "mtllib"))) {
            materials_read(obj, word_keep(obj->doc, value));
        }
    }
}

// Every corner is a vertex of its own. The cooker puts the same ones together.
static void primitive_make(const OBJ* obj, const OBJ_PRIMITIVE* source, ASSET_DOC_PRIMITIVE* out) {
    ASSET_DOC* doc = obj->doc;
    const OBJ_CORNER* corners = obj->corners + source->first_corner;
    b8 has_normals = true, has_uvs = false;
    for (u32 i = 0; i < source->corner_count; ++i) {
        has_normals = has_normals && corners[i].normal != ASSET_DOC_NONE;
        has_uvs = has_uvs || corners[i].uv != ASSET_DOC_NONE;
    }
    out->material = source->material;
    out->vertex_count = source->corner_count;
    out->positions = asset_doc_allocate(doc, sizeof(Vector3) * source->corner_count);
    if (has_normals) out->normals = asset_doc_allocate(doc, sizeof(Vector3) * source->corner_count);
    if (has_uvs) out->uvs[0] = asset_doc_allocate(doc, sizeof(Vector2) * source->corner_count);
    for (u32 i = 0; i < source->corner_count; ++i) {
        out->positions[i] = obj->positions[corners[i].position];
        if (has_normals) out->normals[i] = obj->normals[corners[i].normal];
        if (corners[i].uv != ASSET_DOC_NONE) out->uvs[0][i] = obj->uvs[corners[i].uv];
    }
}

static void doc_fill(OBJ* obj) {
    ASSET_DOC* doc = obj->doc;
    const u32 primitive_count = (u32)darray_length(obj->primitives), corner_count = (u32)darray_length(obj->corners);
    doc->texture_count = (u32)darray_length(obj->textures);
    doc->textures = asset_doc_allocate(doc, sizeof(ASSET_DOC_TEXTURE) * doc->texture_count);
    if (doc->texture_count) memcpy(doc->textures, obj->textures, sizeof(ASSET_DOC_TEXTURE) * doc->texture_count);
    doc->material_count = (u32)darray_length(obj->materials);
    doc->materials = asset_doc_allocate(doc, sizeof(ASSET_DOC_MATERIAL) * doc->material_count);
    if (doc->material_count) memcpy(doc->materials, obj->materials, sizeof(ASSET_DOC_MATERIAL) * doc->material_count);

    // Each mesh has a node, which has no name of its own.
    doc->mesh_count = doc->node_count = (u32)darray_length(obj->meshes);
    doc->meshes = asset_doc_allocate(doc, sizeof(ASSET_DOC_MESH) * doc->mesh_count);
    doc->nodes = asset_doc_allocate(doc, sizeof(ASSET_DOC_NODE) * doc->node_count);
    for (u32 i = 0; i < doc->mesh_count; ++i) {
        doc->meshes[i].name = obj->meshes[i];
        doc->nodes[i] = asset_doc_node_default();
        doc->nodes[i].mesh = i;
    }
    for (u32 i = 0; i < primitive_count; ++i) {
        obj->primitives[i].corner_count = (i + 1 < primitive_count ? obj->primitives[i + 1].first_corner : corner_count) - obj->primitives[i].first_corner;
        if (obj->primitives[i].corner_count) ++doc->meshes[obj->primitives[i].mesh].primitive_count;
    }
    for (u32 i = 0; i < doc->mesh_count; ++i) {
        doc->meshes[i].primitives = asset_doc_allocate(doc, sizeof(ASSET_DOC_PRIMITIVE) * doc->meshes[i].primitive_count);
        doc->meshes[i].primitive_count = 0;
    }
    for (u32 i = 0; i < primitive_count; ++i) {
        ASSET_DOC_MESH* mesh = &doc->meshes[obj->primitives[i].mesh];
        if (obj->primitives[i].corner_count) primitive_make(obj, &obj->primitives[i], &mesh->primitives[mesh->primitive_count++]);
    }
}

static b8 import_obj(const ASSET_IMPORT_REQUEST* request, ASSET_DOC* doc) {
    u64 size = 0;
    char* text = filesystem_read_file(request->path, &size);
    if (!text) return false;
    OBJ obj = {.request = request, .doc = doc, .mesh = 0, .material = ASSET_DOC_NONE};
    obj.positions = darray_reserve(Vector3, 16384);
    obj.normals = darray_reserve(Vector3, 16384);
    obj.uvs = darray_reserve(Vector2, 16384);
    obj.corners = darray_reserve(OBJ_CORNER, 16384);
    obj.primitives = darray_create(OBJ_PRIMITIVE);
    obj.meshes = darray_create(const char*);
    obj.materials = darray_create(ASSET_DOC_MATERIAL);
    obj.textures = darray_create(ASSET_DOC_TEXTURE);

    text_read(&obj, text);
    doc_fill(&obj);
    if (obj.broken_count) PRINT_WARNING("'%s': %u lines have a mistake and are left out.", request->path, obj.broken_count);
    const b8 is_broken = obj.broken_count && !darray_length(obj.corners);
    if (is_broken) PRINT_ERROR("'%s' has no faces without a mistake.", request->path);

    darray_destroy(obj.positions);
    darray_destroy(obj.normals);
    darray_destroy(obj.uvs);
    darray_destroy(obj.corners);
    darray_destroy(obj.primitives);
    darray_destroy(obj.meshes);
    darray_destroy(obj.materials);
    darray_destroy(obj.textures);
    yfree(text);
    return !is_broken && asset_doc_finish(doc, request->path);
}

const ASSET_IMPORTER_PLUGIN* asset_importer_obj(void) {
    static const ASSET_IMPORTER_PLUGIN plugin = {.api_version = ASSET_PLUGIN_API_VERSION, .name = "obj", .version = 1, .import = import_obj};
    return &plugin;
}
