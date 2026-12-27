#include "asset_cooker_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <assets/asset_cooker.h>
#include <assets/asset_import.h>
#include <assets/asset_doc.h>
#include <core/ymemory.h>
#include <data_structures/darray.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <math/ymath.h>
#include <renderer/skinning.h>
#include <stdio.h>
#include <string.h>
#include <systems/animation_system.h>
#include <systems/geometry_system.h>

#define TEST_FOLDER ".zig-cache/cooker_test"

// A triangle with the corners 0 0 0, 1 0 0 and 0 1 0.
#define TRIANGLE "\"buffers\":[{\"byteLength\":36,\"uri\":\"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA\"}]," \
                 "\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}],"
#define MESH(name) "{\"name\":\"" name "\",\"primitives\":[{\"attributes\":{\"POSITION\":0},\"material\":0}]}"

static const char* const model = "{\"asset\":{\"version\":\"2.0\"}," TRIANGLE "\"meshes\":[" MESH("A") "," MESH("B") "],\"materials\":[{\"name\":\"Red\"}],\"nodes\":[{\"mesh\":0},{\"mesh\":1}]}";
// A is shown twice, once mirrored and below another node. B is only in another scene.
static const char* const placed = "{\"asset\":{\"version\":\"2.0\"}," TRIANGLE "\"meshes\":[" MESH("A") "," MESH("B") "],\"materials\":[{\"name\":\"Red\"}],"
                                  "\"scene\":0,\"scenes\":[{\"nodes\":[1,2]},{\"nodes\":[3]}],\"nodes\":[{\"mesh\":0,\"scale\":[-2,2,2]},{\"mesh\":0,\"translation\":[5,0,0]},"
                                  "{\"matrix\":[1,0,0,0,0,1,0,0,0,0,1,0,0,0,7,1],\"children\":[0]},{\"mesh\":1}]}";

static b8 write_file(const char* path, const char* text) {
    return filesystem_write_file(path, text, strlen(text));
}

static void remove_entry(const char* name, b8 is_folder, void* user) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", (const char*)user, name);
    if (is_folder) {
        filesystem_list(path, remove_entry, path);
    } else {
        filesystem_remove(path);
    }
}

typedef struct TEST {
    ASSET_REGISTRY* registry;
    ASSET_COOKER* cooker;
    ASSET_COOK_RESULT result;
} TEST;

static b8 test_begin(TEST* test, const char* path, const char* text) {
    *test = (TEST){0};
    filesystem_list(TEST_FOLDER, remove_entry, TEST_FOLDER);
    if (!vfs_mount("res", TEST_FOLDER "/assets", false) || !vfs_mount("cooked", TEST_FOLDER "/cooked", false) || !write_file(path, text)) return false;
    test->registry = asset_registry_create();
    test->cooker = asset_cooker_create(&(ASSET_COOKER_CONFIG){.registry = test->registry, .target = asset_target_current()});
    return asset_registry_scan(test->registry, true, 0);
}

static void test_end(TEST* test) {
    asset_cooker_destroy(test->cooker);
    asset_registry_destroy(test->registry);
    vfs_unmount("cooked");
    vfs_unmount("res");
}

// What a cook did: 'c'ooked, 'u'nchanged or 'f'ailed.
static char cook(TEST* test, const char* path) {
    test->result = (ASSET_COOK_RESULT){0};
    const b8 ok = asset_cook_path(test->cooker, path, &test->result);
    if (test->result.cooked_count + test->result.unchanged_count + test->result.failed_count != 1 || ok != !test->result.failed_count) return '?';
    return test->result.cooked_count ? 'c' : test->result.unchanged_count ? 'u' : 'f';
}

static b8 setting(const char* path, const char* section, const char* key, const char* text, b8 is_true, f32 number) {
    YTEXT* import = ytext_load(path, false);
    if (!import) return false;
    YTEXT_TABLE* values = &ytext_section_ensure(import, section)->values;
    if (text) {
        ytext_set_string(import, values, key, text);
    } else if (number != 0.0f) {
        ytext_set_f32(import, values, key, number);
    } else {
        ytext_set_b8(import, values, key, is_true);
    }
    const b8 ok = ytext_save(import, path, 0);
    ytext_destroy(import);
    return ok;
}

static void geometries_free(GEOMETRY_CONFIG* geometries) {
    for (u32 i = 0; geometries && i < darray_length(geometries); ++i) geometry_system_config_dispose(&geometries[i]);
    if (geometries) darray_destroy(geometries);
}

static GEOMETRY_CONFIG* load(const char* path) {
    GEOMETRY_CONFIG* geometries = 0;
    SKELETON* skeleton = 0;
    if (!asset_cooked_model_load(path, &geometries, &skeleton)) return 0;
    if (skeleton) skeleton_destroy(skeleton);
    return geometries;
}

static b8 corner_is(const GEOMETRY_CONFIG* geometry, u32 index, f32 x, f32 y, f32 z) {
    const Vertex3D* vertex = (const Vertex3D*)geometry->vertices + ((const u32*)geometry->indices)[index];
    const b8 ok = Vector3_compare(vertex->position, Vector3_create(x, y, z), 0.0001f);
    if (!ok) PRINT_ERROR("Corner %u is at %f %f %f.", index, vertex->position.x, vertex->position.y, vertex->position.z);
    return ok;
}

// The face looks where its normals do.
static b8 faces_outwards(const GEOMETRY_CONFIG* geometry) {
    const Vertex3D* v = geometry->vertices;
    const u32* i = geometry->indices;
    const Vector3 face = Vector3_cross(Vector3_sub(v[i[1]].position, v[i[0]].position), Vector3_sub(v[i[2]].position, v[i[0]].position));
    return Vector3_dot(face, v[i[0]].normal) > 0.0f;
}

static b8 geometries_same(const GEOMETRY_CONFIG* a, const GEOMETRY_CONFIG* b) {
    if (!a || !b || darray_length(a) != darray_length(b)) return false;
    for (u32 i = 0; i < darray_length(a); ++i) {
        if (a[i].vertex_count != b[i].vertex_count || a[i].index_count != b[i].index_count || strcmp(a[i].name, b[i].name) != 0 || strcmp(a[i].material_name, b[i].material_name) != 0 ||
            memcmp(a[i].vertices, b[i].vertices, sizeof(Vertex3D) * a[i].vertex_count) != 0 || memcmp(a[i].indices, b[i].indices, sizeof(u32) * a[i].index_count) != 0) return false;
    }
    return true;
}

static u8 only_changes_are_cooked(void) {
    TEST test;
    expect_to_be_true(test_begin(&test, "res://m.gltf", model));
    expect_should_be('c', cook(&test, "res://m.gltf"));
    expect_should_be('u', cook(&test, "res://m.gltf"));
    ASSET_INFO mesh, material;
    expect_to_be_true(asset_registry_find(test.registry, "res://m.gltf", "mesh:A", &mesh) && strcmp(mesh.cooked_path, test.result.path) == 0);
    expect_to_be_true(asset_registry_find(test.registry, "res://m.gltf", "mat:Red", &material) && strncmp(material.cooked_path, "cooked://", 9) == 0);

    // Other times alone are nothing.
    expect_to_be_true(write_file("res://m.gltf", model));
    expect_should_be('u', cook(&test, "res://m.gltf"));
    expect_should_be('u', cook(&test, "res://m.gltf"));
    // Another content in the same second, of the same size.
    char* changed = yallocate(strlen(model) + 1, MEMORY_TAG_STRING);
    strcpy(changed, model);
    strstr(changed, "\"B\"")[1] = 'C';
    expect_to_be_true(write_file("res://m.gltf", changed));
    yfree(changed);
    expect_should_be('c', cook(&test, "res://m.gltf"));
    expect_to_be_true(write_file("res://m.gltf", model));
    expect_should_be('c', cook(&test, "res://m.gltf"));
    // Something that was made is gone.
    char red[VFS_PATH_MAX];
    snprintf(red, sizeof(red), "%s", material.cooked_path);
    filesystem_remove(red);
    expect_should_be('c', cook(&test, "res://m.gltf"));
    expect_to_be_true(filesystem_exists(red));

    // The settings are a source too.
    GEOMETRY_CONFIG* together = load(test.result.path);
    expect_to_be_true(together && darray_length(together) == 2 && corner_is(&together[0], 1, 1, 0, 0));
    expect_to_be_true(setting("res://m.gltf.import", "settings", "separate_parts", 0, true, 0));
    expect_should_be('c', cook(&test, "res://m.gltf"));
    expect_should_be('u', cook(&test, "res://m.gltf"));
    expect_to_be_true(asset_registry_find(test.registry, "res://m.gltf", "mesh:A", &mesh) && strcmp(mesh.cooked_path, test.result.path) != 0);
    char part[VFS_PATH_MAX];
    snprintf(part, sizeof(part), "%s", mesh.cooked_path);
    GEOMETRY_CONFIG* separate = load(test.result.path);
    expect_to_be_true(geometries_same(together, separate));
    geometries_free(separate);
    geometries_free(together);
    // What isn't needed any more goes.
    expect_to_be_true(filesystem_exists(part) && setting("res://m.gltf.import", "settings", "separate_parts", 0, false, 0));
    expect_should_be('c', cook(&test, "res://m.gltf"));
    expect_to_be_false(filesystem_exists(part));
    expect_to_be_true(asset_registry_find(test.registry, "res://m.gltf", "mesh:A", &mesh) && strcmp(mesh.cooked_path, test.result.path) == 0);

    expect_to_be_true(setting("res://m.gltf.import", "settings", "scale", 0, false, 2.0f));
    expect_to_be_true(setting("res://m.gltf.import", "sub_asset_overrides", "mat:Red.material", "res://materials/mine.y_material", false, 0));
    expect_should_be('c', cook(&test, "res://m.gltf"));
    GEOMETRY_CONFIG* scaled = load(test.result.path);
    expect_to_be_true(scaled && corner_is(&scaled[0], 1, 2, 0, 0) && strcmp(scaled[0].material_name, "mine") == 0);
    geometries_free(scaled);

    // A model that broke is told, and what was made of it stays.
    expect_to_be_true(write_file("res://m.gltf", "{\"asset\":"));
    expect_should_be('f', cook(&test, "res://m.gltf"));
    expect_to_be_true((scaled = load(test.result.path)) != 0);
    geometries_free(scaled);
    expect_should_be('f', cook(&test, "res://gone.gltf"));

    // For an app, the same sources give the same bytes.
    expect_to_be_true(write_file("res://m.gltf", model));
    ASSET_COOKER* web = asset_cooker_create(&(ASSET_COOKER_CONFIG){.registry = test.registry, .target = ASSET_TARGET_WEB});
    ASSET_COOK_RESULT result = {0};
    expect_to_be_true(asset_cook_all(web, &result) && result.cooked_count == 1 && asset_cooked_copy(result.path, "cooked://copy"));
    u64 size[2] = {0};
    void* first = filesystem_read_file("cooked://copy", &size[0]);
    expect_to_be_true(filesystem_remove(result.path) && write_file("res://m.gltf", model) && asset_cook_all(web, &result) && result.cooked_count == 2);
    expect_to_be_true(asset_cooked_copy(result.path, "cooked://copy"));
    void* second = filesystem_read_file("cooked://copy", &size[1]);
    expect_to_be_true(first && second && size[0] == size[1] && memcmp(first, second, size[0]) == 0);
    yfree(first);
    yfree(second);
    asset_cooker_destroy(web);
    test_end(&test);
    return true;
}

static u8 nodes_place_meshes(void) {
    TEST test;
    expect_to_be_true(test_begin(&test, "res://placed.gltf", placed));
    expect_should_be('c', cook(&test, "res://placed.gltf"));
    GEOMETRY_CONFIG* geometries = load(test.result.path);
    expect_to_be_true(geometries != 0);
    expect_should_be(2, darray_length(geometries));
    u32 mirrored = geometries[0].min_extents.x < -1.0f ? 0 : 1;
    expect_to_be_true(corner_is(&geometries[1 - mirrored], 0, 5, 0, 0) && corner_is(&geometries[1 - mirrored], 1, 6, 0, 0));
    expect_to_be_true(faces_outwards(&geometries[0]) && faces_outwards(&geometries[1]));
    expect_to_be_true(Vector3_compare(geometries[mirrored].min_extents, Vector3_create(-2, 0, 7), 0.0001f));
    expect_to_be_true(Vector3_compare(geometries[mirrored].max_extents, Vector3_create(0, 2, 7), 0.0001f));
    geometries_free(geometries);
    test_end(&test);
    return true;
}

static u8 obj_files(void) {
    // A quad counted from the end, a face with five corners, and a group of its own.
    TEST test;
    expect_to_be_true(test_begin(&test, "res://o.obj",
                                 "# Text\r\nv 0 0 0\r\nv 1 0 0\r\nv 1 1 0\r\nv 0 1 0\r\nvt 0 0\r\nvn 0 0 1\r\ng quad\r\nf -4/1/1 -3/1/1 -2/1/1 -1/1/1\r\n"
                                 "g five\nv 2 0 0\nv 3 0 0\nv 3 1 0\nv 2.5 2 0\nv 2 1 0\nf 5 6 7 8 9\n"));
    expect_should_be('c', cook(&test, "res://o.obj"));
    GEOMETRY_CONFIG* geometries = load(test.result.path);
    expect_to_be_true(geometries != 0);
    expect_should_be(2, darray_length(geometries));
    expect_should_be(6, geometries[0].index_count);
    expect_should_be(4, geometries[0].vertex_count);
    expect_should_be(9, geometries[1].index_count);
    expect_should_be(5, geometries[1].vertex_count);
    expect_to_be_true(strcmp(geometries[0].name, "quad") == 0 && strcmp(geometries[1].name, "five") == 0);
    expect_to_be_true(faces_outwards(&geometries[0]) && faces_outwards(&geometries[1]));
    geometries_free(geometries);
    // Corners that aren't there.
    expect_to_be_true(write_file("res://o.obj", "v 0 0 0\nf 1 2 3\n"));
    expect_should_be('f', cook(&test, "res://o.obj"));
    test_end(&test);
    return true;
}

static b8 tower_import(const ASSET_IMPORT_REQUEST* request, ASSET_DOC* doc) {
    doc->up_axis = ASSET_AXIS_Z;
    doc->meters_per_unit = 0.01f;
    doc->mesh_count = doc->node_count = 1;
    doc->meshes = asset_doc_allocate(doc, sizeof(ASSET_DOC_MESH));
    doc->nodes = asset_doc_allocate(doc, sizeof(ASSET_DOC_NODE));
    doc->nodes[0] = asset_doc_node_default();
    doc->nodes[0].mesh = 0;
    ASSET_DOC_PRIMITIVE* primitive = asset_doc_allocate(doc, sizeof(ASSET_DOC_PRIMITIVE));
    *primitive = (ASSET_DOC_PRIMITIVE){.material = ASSET_DOC_NONE, .vertex_count = 3, .positions = asset_doc_allocate(doc, sizeof(Vector3) * 3)};
    primitive->positions[1].x = 100.0f;
    primitive->positions[2].z = 300.0f;
    doc->meshes[0] = (ASSET_DOC_MESH){.name = "tower", .primitives = primitive, .primitive_count = 1};
    return asset_doc_finish(doc, request->path);
}

static u8 importers_can_be_added(void) {
    TEST test;
    expect_to_be_true(test_begin(&test, "res://t.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n"));
    expect_should_be('c', cook(&test, "res://t.obj"));
    ASSET_IMPORTER_PLUGIN tower = {.api_version = ASSET_PLUGIN_API_VERSION + 1, .name = "obj", .version = 1000, .import = tower_import};
    expect_to_be_false(asset_cooker_importer_add(test.cooker, &tower));
    expect_should_be('u', cook(&test, "res://t.obj"));
    // Another importer, or a new version of it, makes the files again.
    tower.api_version = ASSET_PLUGIN_API_VERSION;
    expect_to_be_true(asset_cooker_importer_add(test.cooker, &tower));
    expect_should_be('c', cook(&test, "res://t.obj"));
    GEOMETRY_CONFIG* geometries = load(test.result.path);
    expect_to_be_true(geometries && corner_is(&geometries[0], 1, 1, 0, 0) && corner_is(&geometries[0], 2, 0, 3, 0) && faces_outwards(&geometries[0]));
    geometries_free(geometries);

    // A document that refers to something that isn't there is refused.
    ASSET_DOC doc;
    asset_doc_create(&doc);
    expect_to_be_true(tower_import(&(ASSET_IMPORT_REQUEST){.path = "test"}, &doc));
    doc.nodes[0].mesh = 1;
    expect_to_be_false(asset_doc_finish(&doc, "test"));
    doc.nodes[0].mesh = 0;
    doc.nodes[0].parent = 0;
    expect_to_be_false(asset_doc_finish(&doc, "test"));
    doc.nodes[0].parent = ASSET_DOC_NONE;
    doc.meshes[0].primitives[0].material = 0;
    expect_to_be_false(asset_doc_finish(&doc, "test"));
    asset_doc_destroy(&doc);
    test_end(&test);
    return true;
}

static u8 damaged_cooked_files(void) {
    TEST test;
    expect_to_be_true(test_begin(&test, "res://placed.gltf", placed));
    expect_should_be('c', cook(&test, "res://placed.gltf"));
    u64 size = 0;
    u8* bytes = filesystem_read_file(test.result.path, &size);
    for (u64 length = 0; length < size; length += 61) {
        expect_to_be_true(filesystem_write_file("cooked://damaged.y_model", bytes, length));
        expect_to_be_true(load("cooked://damaged.y_model") == 0);
    }
    // Wrong numbers anywhere: refused or not, but nothing outside of the file is read.
    for (u64 at = 0; at + 4 <= size; at += 4) {
        u8 kept[4];
        memcpy(kept, bytes + at, 4);
        memset(bytes + at, at % 8 ? 0xFF : 0x7F, 4);
        expect_to_be_true(filesystem_write_file("cooked://damaged.y_model", bytes, size));
        geometries_free(load("cooked://damaged.y_model"));
        memcpy(bytes + at, kept, 4);
    }
    yfree(bytes);
    // The cooker makes a broken one again.
    expect_to_be_true(write_file(test.result.path, "broken"));
    expect_should_be('c', cook(&test, "res://placed.gltf"));
    test_end(&test);
    return true;
}

// A picture of 8 x 4 pixels that isn't compressed. Its lowest row is first in the file, and is red. The others are blue.
static b8 write_picture(const char* path, u8 width, u8 alpha) {
    u8 bytes[18 + 8 * 4 * 4] = {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, width, 0, 4, 0, 32, 8};
    for (u32 i = 0; i < width * 4u; ++i) {
        u8* pixel = bytes + 18 + i * 4;
        pixel[0] = i < width ? 0 : 255;
        pixel[2] = i < width ? 255 : 0;
        pixel[3] = alpha;
    }
    return filesystem_write_file(path, bytes, 18 + width * 4u * 4u);
}

static const COOKED_TEXTURE* texture_open(const char* path, COOKED_FILE* file, const u8** pixels) {
    return asset_cooked_open(path, false, file) ? asset_cooked_texture(file, pixels) : 0;
}

static u8 textures_for_each_use(void) {
    TEST test;
    expect_to_be_true(test_begin(&test, "res://notes.txt", "no asset") && write_picture("res://a.tga", 8, 255));
    expect_to_be_true(asset_registry_scan(test.registry, true, 0));
    asset_cooker_destroy(test.cooker);
    test.cooker = asset_cooker_create(&(ASSET_COOKER_CONFIG){.registry = test.registry, .target = ASSET_TARGET_PC});
    asset_registry_target_set(test.registry, ASSET_TARGET_PC);
    expect_should_be('c', cook(&test, "res://a.tga"));
    expect_should_be('u', cook(&test, "res://a.tga"));
    ASSET_INFO info;
    expect_to_be_true(asset_registry_find(test.registry, "res://a.tga", "", &info) && strcmp(info.cooked_path, test.result.path) == 0);

    // For a material: compressed, with all levels.
    COOKED_FILE file;
    const u8* pixels = 0;
    const COOKED_TEXTURE* texture = texture_open(test.result.path, &file, &pixels);
    expect_to_be_true(texture && texture->format == TEXTURE_FORMAT_BC7 && texture->width == 8 && texture->height == 4 && texture->mip_levels == 4);
    expect_should_be(COOKED_TEXTURE_FLIPPED, texture->flags);
    expect_should_be((2 + 1 + 1 + 1) * 16, texture->size);
    asset_cooked_close(&file);
    ASSET_MEMORY_FOOTPRINT footprint;
    expect_to_be_true(asset_registry_footprint(test.registry, info.id, &footprint) && footprint.texture_count == 1 && footprint.gpu_texture_bytes == 80);

    // For the UI: as it is.
    expect_to_be_true(setting("res://a.tga.import", "settings", "usage", "picture", false, 0));
    expect_should_be('c', cook(&test, "res://a.tga"));
    texture = texture_open(test.result.path, &file, &pixels);
    expect_to_be_true(texture && texture->format == TEXTURE_FORMAT_RGBA8 && texture->mip_levels == 1 && texture->flags == 0 && texture->size == 8 * 4 * 4);
    expect_to_be_true(pixels[0] == 0 && pixels[2] == 255 && pixels[8 * 3 * 4] == 255);
    asset_cooked_close(&file);
    expect_to_be_true(asset_registry_footprint(test.registry, info.id, &footprint) && footprint.gpu_texture_bytes == 8 * 4 * 4);
    // Sizes that aren't whole blocks can't be compressed.
    expect_to_be_true(setting("res://a.tga.import", "settings", "usage", "material", false, 0) && write_picture("res://a.tga", 6, 100));
    expect_should_be('c', cook(&test, "res://a.tga"));
    texture = texture_open(test.result.path, &file, &pixels);
    expect_to_be_true(texture && texture->format == TEXTURE_FORMAT_RGBA8 && texture->mip_levels == 3 && texture->flags == (COOKED_TEXTURE_FLIPPED | COOKED_TEXTURE_TRANSPARENT));
    expect_to_be_true(pixels[0] == 255 && pixels[2] == 0 && pixels[3] == 100);
    asset_cooked_close(&file);

    // One that a sky uses is for the CPU, from the moment it is used.
    char id[UUID_TEXT_SIZE], sky[256], import[160];
    asset_id_to_string(info.id, id);
    snprintf(sky, sizeof(sky), "!version = 1\nup = @ext(1)\n\n[ext_resource]\n1 = { id = \"%s\", path = \"res://a.tga\" }\n", id);
    expect_to_be_true(write_picture("res://a.tga", 8, 255));
    snprintf(import, sizeof(import), "!version = 1\nid = \"%s\"\nimporter = \"image\"\ntype = \"texture\"\n", id);
    expect_to_be_true(write_file("res://a.tga.import", import));
    expect_should_be('c', cook(&test, "res://a.tga"));
    expect_to_be_true(write_file("res://s.y_sky", sky) && asset_registry_scan(test.registry, true, 0));
    expect_should_be('c', cook(&test, "res://a.tga"));
    expect_should_be('u', cook(&test, "res://a.tga"));
    texture = texture_open(test.result.path, &file, &pixels);
    expect_to_be_true(texture && texture->format == TEXTURE_FORMAT_RGBA8 && texture->flags == 0);
    asset_cooked_close(&file);

    // The web gets the picture as it is. Something that isn't one is told.
    ASSET_COOKER* web = asset_cooker_create(&(ASSET_COOKER_CONFIG){.registry = test.registry, .target = ASSET_TARGET_WEB});
    ASSET_COOK_RESULT result = {0};
    expect_to_be_true(asset_cook_path(web, "res://a.tga", &result));
    texture = texture_open(result.path, &file, &pixels);
    expect_to_be_true(texture && texture->flags == COOKED_TEXTURE_FILE && texture->size == 18 + 8 * 4 * 4);
    asset_cooked_close(&file);
    expect_to_be_true(write_file("res://a.tga", "broken"));
    expect_to_be_false(asset_cook_all(web, &result));
    expect_should_be(1, result.failed_count);
    asset_cooker_destroy(web);
    test_end(&test);
    return true;
}

static u8 models_know_their_memory(void) {
    TEST test;
    ASSET_INFO info;
    ASSET_MEMORY_FOOTPRINT whole, part;
    // A is drawn at both of its places, B isn't.
    expect_to_be_true(test_begin(&test, "res://placed.gltf", placed));
    expect_should_be('c', cook(&test, "res://placed.gltf"));
    GEOMETRY_CONFIG* geometries = load(test.result.path);
    u64 vertex_bytes = 0, index_bytes = 0;
    for (u32 i = 0; geometries && i < darray_length(geometries); ++i) {
        vertex_bytes += geometries[i].vertex_count * (u64)geometries[i].vertex_size;
        index_bytes += geometries[i].index_count * (u64)geometries[i].index_size;
    }
    expect_to_be_true(asset_registry_find(test.registry, "res://placed.gltf", "", &info) && asset_registry_footprint(test.registry, info.id, &whole));
    expect_to_be_true(whole.geometry_count == darray_length(geometries) && whole.gpu_vertex_bytes == vertex_bytes && whole.gpu_index_bytes == index_bytes);
    expect_to_be_true(whole.material_count == 1 && !whole.texture_count && !whole.gpu_skinning_bytes && !whole.skeleton_count && !whole.cpu_persistent_bytes);
    u64 size = 0;
    i64 modified = 0;
    expect_to_be_true(filesystem_file_info(test.result.path, &size, &modified) && whole.cpu_load_scratch_bytes > size + vertex_bytes + index_bytes);
    geometries_free(geometries);
    // A part is counted once.
    expect_to_be_true(asset_registry_find(test.registry, "res://placed.gltf", "mesh:A", &info) && asset_registry_footprint(test.registry, info.id, &part));
    expect_to_be_true(part.geometry_count == 1 && part.gpu_vertex_bytes == vertex_bytes / 2 && part.gpu_index_bytes == index_bytes / 2);
    // Apps have it in their index.
    ASSET_REGISTRY* app = asset_registry_create();
    ASSET_MEMORY_FOOTPRINT read;
    expect_to_be_true(asset_registry_index_write(test.registry, "cooked://index.bin", 0, 0) && asset_registry_index_read(app, "cooked://index.bin"));
    expect_to_be_true(asset_registry_footprint(app, info.id, &read) && memcmp(&read, &part, sizeof(part)) == 0);
    asset_registry_destroy(app);
    test_end(&test);
    return true;
}

static const char* event_path_get(ASSET_ID id, void* user) {
    (void)id, (void)user;
    return "res://step.wav";
}

// A fox with a skeleton, three animations, one with events, and a picture inside.
static u8 animated_models_know_their_memory(void) {
    TEST test;
    u64 size = 0;
    void* bytes = filesystem_read_file("assets/models/Fox.glb", &size);
    expect_to_be_true(bytes != 0 && test_begin(&test, "res://notes.txt", "no asset"));
    expect_to_be_true(filesystem_write_file("res://fox.glb", bytes, size) && asset_registry_scan(test.registry, true, 0));
    yfree(bytes);
    asset_cooker_destroy(test.cooker);
    test.cooker = asset_cooker_create(&(ASSET_COOKER_CONFIG){.registry = test.registry, .target = ASSET_TARGET_PC});
    asset_registry_target_set(test.registry, ASSET_TARGET_PC);
    expect_should_be('c', cook(&test, "res://fox.glb"));
    YTEXT* import = ytext_load("res://fox.glb.import", false);
    expect_to_be_true(import && asset_import_events_set(import, "anim:Walk", (ANIMATION_EVENT[]){{.time = 100.0f, .volume = 1.0f, .name = "late"}, {.time = 0.25f, .volume = 0.5f, .sound = {.hi = 1, .lo = 2}, .name = "step"}}, 2, event_path_get, 0));
    expect_to_be_true(ytext_save(import, "res://fox.glb.import", 0));
    ytext_destroy(import);
    expect_should_be('c', cook(&test, "res://fox.glb"));
    ASSET_INFO info;
    ASSET_MEMORY_FOOTPRINT footprint;
    expect_to_be_true(asset_registry_find(test.registry, "res://fox.glb", "", &info) && asset_registry_footprint(test.registry, info.id, &footprint));

    GEOMETRY_CONFIG* geometries = 0;
    SKELETON* skeleton = 0;
    expect_to_be_true(asset_cooked_model_load(test.result.path, &geometries, &skeleton) && skeleton);
    u64 kept = sizeof(SKELETON) + sizeof(SKELETON_JOINT) * skeleton->joint_count + sizeof(ANIMATION_CLIP) * skeleton->clip_count;
    for (u32 c = 0; c < skeleton->clip_count; ++c) {
        const ANIMATION_CLIP* clip = &skeleton->clips[c];
        kept += sizeof(ANIMATION_CHANNEL) * clip->channel_count + sizeof(ANIMATION_EVENT) * clip->event_count;
        const b8 is_walk = strcmp(clip->name, "Walk") == 0;
        expect_should_be(is_walk ? 2 : 0, clip->event_count);
        if (is_walk) {
            expect_to_be_true(strcmp(clip->events[0].name, "step") == 0 && clip->events[0].time == 0.25f && clip->events[0].volume == 0.5f && clip->events[0].sound.lo == 2);
            // It was after the end.
            expect_to_be_true(strcmp(clip->events[1].name, "late") == 0 && clip->events[1].time == clip->duration);
        }
        for (u32 i = 0; i < clip->channel_count; ++i) {
            const ANIMATION_CHANNEL* channel = &clip->channels[i];
            const u32 numbers = (channel->path == ANIMATION_PATH_ROTATION ? 4 : 3) * (channel->interpolation == ANIMATION_INTERPOLATION_CUBIC ? 3 : 1);
            kept += sizeof(f32) * channel->key_count * (1ULL + numbers);
        }
    }
    expect_should_be(kept, footprint.cpu_persistent_bytes);
    expect_to_be_true(footprint.skeleton_count == 1 && footprint.bone_count == skeleton->joint_count);
    expect_should_be(geometries[0].vertex_count * sizeof(SKIN_SOURCE_VERTEX), footprint.gpu_skinning_bytes);
    expect_should_be(geometries[0].vertex_count * sizeof(Vertex3D), footprint.gpu_vertex_bytes);
    skeleton_destroy(skeleton);
    geometries_free(geometries);

    // Its picture, compressed and as it was.
    expect_should_be(1, footprint.texture_count);
    ASSET_INFO part = {0};
    for (u32 i = 0; part.type != ASSET_TYPE_TEXTURE && asset_registry_at(test.registry, i, &part); ++i) {}
    expect_to_be_true(part.type == ASSET_TYPE_TEXTURE && asset_registry_footprint(test.registry, part.id, &footprint) && footprint.texture_count == 1);
    COOKED_FILE file;
    const u8* pixels = 0;
    const COOKED_TEXTURE* texture = texture_open(part.cooked_path, &file, &pixels);
    expect_to_be_true(texture && texture->format == TEXTURE_FORMAT_BC7 && texture->size == footprint.gpu_texture_bytes);
    asset_cooked_close(&file);
    char path[VFS_PATH_MAX], name[VFS_PATH_MAX];
    expect_to_be_true(asset_registry_resolve(test.registry, (YTEXT_ASSET){part.id, ""}, name));
    snprintf(path, sizeof(path), "%s.png", name);
    expect_to_be_true(filesystem_exists(path));
    test_end(&test);
    return true;
}

void asset_cooker_register_tests(void) {
    test_manager_register_test(animated_models_know_their_memory, "Cooked models know the memory of their skeletons, animations and pictures");
    test_manager_register_test(textures_for_each_use, "Textures are cooked for what uses them");
    test_manager_register_test(models_know_their_memory, "Cooked models say what they take in memory");
    test_manager_register_test(only_changes_are_cooked, "Models are cooked again only if something changed");
    test_manager_register_test(nodes_place_meshes, "Nodes of a model place its meshes, also mirrored and several times");
    test_manager_register_test(obj_files, "Faces, groups and mistakes of .obj files");
    test_manager_register_test(importers_can_be_added, "Importers can be added, and their documents are checked");
    test_manager_register_test(damaged_cooked_files, "Damaged cooked models are refused");
}
