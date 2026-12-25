#include "material_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <resources/resource_types.h>
#include <string.h>
#include <systems/geometry_system.h>
#include <systems/resource_system.h>

#define TEST_FOLDER ".zig-cache/material_test"

// A triangle for each of four materials: two with the same name, one without, and one whose name looks like a path. The
// textures are inside the file (one without a name), beside it, and nowhere.
static const char* const model =
    "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"byteLength\":36,\"uri\":\"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA\"}],"
    "\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}],"
    "\"meshes\":[{\"name\":\"M\",\"primitives\":[{\"attributes\":{\"POSITION\":0},\"material\":0},{\"attributes\":{\"POSITION\":0},\"material\":1},"
    "{\"attributes\":{\"POSITION\":0},\"material\":2},{\"attributes\":{\"POSITION\":0},\"material\":3}]}],"
    "\"images\":[{\"uri\":\"data:image/jpeg;base64,YWJj\"},{\"uri\":\"pictures/my%20bark.png\"},{\"uri\":\"gone.png\"},{\"name\":\"in/side\",\"uri\":\"data:image/png;base64,YWI=\"}],"
    "\"textures\":[{\"source\":0},{\"source\":1},{\"source\":2},{\"source\":3}],"
    "\"materials\":[{\"name\":\"Skin\",\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0},\"baseColorFactor\":[0.5,1,1,1]}},"
    "{\"name\":\"Skin\",\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":1}}},{\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":2}}},"
    "{\"name\":\"a/b\",\"normalTexture\":{\"index\":3}}]}";

static b8 write_file(const char* path, const char* text) {
    return filesystem_write_file(path, text, strlen(text));
}

static b8 file_is(const char* path, const char* expected) {
    u64 size = 0;
    char* bytes = filesystem_exists(path) ? filesystem_read_file(path, &size) : 0;
    const b8 result = bytes && strcmp(bytes, expected) == 0;
    if (bytes) yfree(bytes);
    if (!result) PRINT_ERROR("'%s' is missing or wrong.", path);
    return result;
}

// Loads a material and compares it.
static b8 material_is(const char* name, f32 red, f32 shininess, const char* diffuse, const char* normal, const char* shader) {
    RESOURCE resource;
    if (!resource_system_load(name, RESOURCE_TYPE_MATERIAL, 0, &resource)) return false;
    const MATERIAL_CONFIG* config = resource.data;
    const b8 result = strcmp(config->name, name) == 0 && config->diffuse_color.r == red && config->diffuse_color.a == 1.0f && config->shiness == shininess &&
                      strcmp(config->diffuse_map_name, diffuse) == 0 && strcmp(config->normal_map_name, normal) == 0 && strcmp(config->shader_name, shader) == 0;
    if (!result) PRINT_ERROR("Material '%s' has %f, %f, '%s', '%s', '%s'.", name, config->diffuse_color.r, config->shiness, config->diffuse_map_name, config->normal_map_name, config->shader_name);
    resource_system_unload(&resource);
    return result;
}

static b8 materials_check(void) {
    // Those of a person, in the format of today and the one before. The first one's texture was moved since.
    b8 ok = material_is("hand", 0.25f, 5.0f, "moved/bark", "res://models/pictures/my bark", "shader.builtin.ui");
    ok = material_is("empty", 1.0f, 32.0f, "", "", "shader.builtin.material") && ok;
    ok = material_is("old", 0.5f, 7.0f, "bark", "", "shader.x") && ok;
    RESOURCE resource;
    ok = !resource_system_load("broken", RESOURCE_TYPE_MATERIAL, 0, &resource) && ok;

    // Imported twice, which has to give the same files.
    for (u32 i = 0; i < 2; ++i) {
        filesystem_remove("res://models/Tree.y_mesh");
        if (!resource_system_load("Tree", RESOURCE_TYPE_MESH, 0, &resource)) return false;
        const GEOMETRY_CONFIG* parts = resource.data;
        const char* const names[] = {"Skin", "Skin#2", "Tree_material_2", "a_b"};
        ok = resource.data_size == 4 && ok;
        for (u32 p = 0; p < resource.data_size && p < 4; ++p) ok = strcmp(parts[p].material_name, names[p]) == 0 && ok;
        yfree(resource.full_path);
        resource_system_unload(&resource);
        ok = file_is("res://textures/Tree_texture_0.jpg", "abc") && file_is("res://textures/in_side.png", "ab") && ok;
        ok = material_is("Skin", 0.5f, 8.0f, "Tree_texture_0", "", "shader.builtin.material") && ok;
        ok = material_is("Skin#2", 1.0f, 8.0f, "res://models/pictures/my bark", "", "shader.builtin.material") && ok;
        ok = material_is("Tree_material_2", 1.0f, 8.0f, "gone", "", "shader.builtin.material") && ok;
        ok = material_is("a_b", 1.0f, 8.0f, "", "in_side", "shader.builtin.material") && ok;
    }
    return ok;
}

static u8 materials_and_their_textures(void) {
    expect_to_be_true(vfs_mount("mtest", TEST_FOLDER, false));
    expect_to_be_true(write_file("mtest://models/Tree.gltf", model) && write_file("mtest://models/pictures/my bark.png", "x") && write_file("mtest://textures/moved/bark.png", "x"));
    expect_to_be_true(write_file("mtest://textures/moved/bark.png.import", "!version = 1\nid = \"711f9e37-b8ad-43cf-a297-127a25360e90\"\nimporter = \"image\"\ntype = \"texture\"\n"));
    expect_to_be_true(write_file("mtest://materials/hand.y_material",
                                 "!version = 1\ndiffuse_color = [0.25, 1, 1, 1]\ndiffuse_map = @ext(1)\nnormal_map = @ext(2)\nshader = \"shader.builtin.ui\"\nshininess = 5\n"
                                 "[ext_resource]\n1 = { id = \"711f9e37-b8ad-43cf-a297-127a25360e90\", path = \"res://textures/bark.png\" }\n2 = { path = \"res://models/pictures/my bark.png\" }\n"));
    expect_to_be_true(write_file("mtest://materials/empty.y_material", "!version = 1\n") && write_file("mtest://materials/broken.y_material", "!version = 1\nx\n"));
    expect_to_be_true(write_file("mtest://materials/old.y_material", "# old\n\nversion=0.1\nname=old\ndiffuse_color=0.5 1.0 1.0 1.0\nshiness=7.0\ndiffuse_map_name=bark\nshader=shader.x\n"));
    vfs_unmount("mtest");

    RESOURCE_SYSTEM_CONFIG config = {.max_loader_count = 16, .asset_base_path = TEST_FOLDER};
    u64 size = 0;
    resource_system_init(&size, 0, &config);
    void* state = yallocate(size, MEMORY_TAG_ARRAY);
    expect_to_be_true(resource_system_init(&size, state, &config));
    const b8 ok = materials_check();
    resource_system_shutdown(state);
    yfree(state);
    expect_to_be_true(ok);
    return true;
}

void material_register_tests(void) {
    test_manager_register_test(materials_and_their_textures, "Materials of files and models, and where their textures are");
}
