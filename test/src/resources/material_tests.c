#include "material_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <math/ymath.h>
#include <resources/loaders/material_loader.h>
#include <resources/resource_types.h>
#include <stdio.h>
#include <string.h>
#include <systems/geometry_system.h>
#include <systems/resource_system.h>

#define TEST_FOLDER ".zig-cache/material_test"

// A triangle for each of four materials: two with the same name, one without, and one whose name looks like a path. The
// textures are inside the file (one without a name), beside it, and nowhere.
// Textures with an ID are found by it, wherever they are.
#define BARK_NAME "asset://711f9e37-b8ad-43cf-a297-127a25360e90"

static const char* const model =
    "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"byteLength\":36,\"uri\":\"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA\"}],"
    "\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}],"
    "\"meshes\":[{\"name\":\"M\",\"primitives\":[{\"attributes\":{\"POSITION\":0},\"material\":0},{\"attributes\":{\"POSITION\":0},\"material\":1},"
    "{\"attributes\":{\"POSITION\":0},\"material\":2},{\"attributes\":{\"POSITION\":0},\"material\":3}]}],"
    "\"images\":[{\"uri\":\"data:image/jpeg;base64,YWJj\"},{\"uri\":\"pictures/my%20bark.png\"},{\"uri\":\"gone.png\"},{\"name\":\"in/side\",\"uri\":\"data:image/png;base64,YWI=\"}],"
    "\"textures\":[{\"source\":0},{\"source\":1},{\"source\":2},{\"source\":3}],"
    "\"materials\":[{\"name\":\"Skin\",\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0},\"baseColorFactor\":[0.5,1,1,1]}},"
    "{\"name\":\"Skin\",\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":1},\"metallicFactor\":0,\"roughnessFactor\":0.25,\"metallicRoughnessTexture\":{\"index\":3}},"
    "\"occlusionTexture\":{\"index\":3,\"strength\":0.5},\"emissiveFactor\":[1,0.5,0],\"extensions\":{\"KHR_materials_emissive_strength\":{\"emissiveStrength\":3}},"
    "\"alphaMode\":\"MASK\",\"alphaCutoff\":0.4,\"doubleSided\":true},{\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":2}},\"alphaMode\":\"BLEND\"},"
    "{\"name\":\"a/b\",\"normalTexture\":{\"index\":3,\"scale\":0.5}}]}";

static const char* const box = "mtllib Box.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl plain\nf 1 2 3\nusemtl glass\nf 1 2 3\n";
static const char* const box_materials =
    "newmtl plain\nNs 6\nKd 1 0.5 1\nKe 1 0 0\nd 1\n\nnewmtl glass\nNs 10\nKd 1 1 1\nd 0.5\nmap_Ks textures\\shine.tga\n";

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

// A picture inside a model is a file named by its ID. Expected ones are ".jpg=abc": what the file ends with, and has in it.
static b8 map_is(const char* name, const char* expected) {
    if (expected[0] != '.') return strcmp(name, expected) == 0;
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s%.4s", name, expected);
    return strncmp(name, "cooked://", 9) == 0 && file_is(path, expected + 5);
}

// Loads a material and compares it.
static b8 material_is(const char* name, const MATERIAL_CONFIG* expected) {
    RESOURCE resource;
    if (!resource_system_load(name, RESOURCE_TYPE_MATERIAL, 0, &resource)) return false;
    const MATERIAL_CONFIG* config = resource.data;
    b8 result = strcmp(config->name, name) == 0 && strcmp(config->shader_name, expected->shader_name) == 0 && config->alpha == expected->alpha &&
                config->look == expected->look && config->double_sided == expected->double_sided &&
                config->has_outline_color == expected->has_outline_color;
    for (u32 i = 0; i < MATERIAL_MAP_COUNT; ++i) result = result && map_is(config->map_names[i], expected->map_names[i]);
    const f32 numbers[2][19] = {
        {config->albedo.r, config->albedo.g, config->albedo.b, config->albedo.a, config->metallic, config->roughness, config->roughness_range.x, config->roughness_range.y,
         config->emissive.r, config->emissive.g, config->emissive.b, config->emissive_strength, config->normal_scale, config->occlusion, config->alpha_cutoff,
         config->outline, config->outline_color.r, config->outline_color.g, config->outline_color.b},
        {expected->albedo.r, expected->albedo.g, expected->albedo.b, expected->albedo.a, expected->metallic, expected->roughness, expected->roughness_range.x, expected->roughness_range.y,
         expected->emissive.r, expected->emissive.g, expected->emissive.b, expected->emissive_strength, expected->normal_scale, expected->occlusion, expected->alpha_cutoff,
         expected->outline, expected->outline_color.r, expected->outline_color.g, expected->outline_color.b}};
    for (u32 i = 0; i < 19; ++i) {
        if (yabs(numbers[0][i] - numbers[1][i]) < 0.001f) continue;
        PRINT_ERROR("Number %u of material '%s' is %f, not %f.", i, name, numbers[0][i], numbers[1][i]);
        result = false;
    }
    if (!result) PRINT_ERROR("Material '%s' is wrong.", name);
    resource_system_unload(&resource);
    return result;
}

static MATERIAL_CONFIG material_expected(f32 metallic, const char* albedo_map) {
    MATERIAL_CONFIG config = material_config_default();
    config.shader_name = "shader.builtin.material";
    config.metallic = metallic;
    strcpy(config.map_names[MATERIAL_MAP_ALBEDO], albedo_map);
    return config;
}

static b8 custom_material_is_right(const char* name) {
    RESOURCE resource;
    if (!resource_system_load(name, RESOURCE_TYPE_MATERIAL, 0, &resource)) return false;
    const MATERIAL_CONFIG* config = resource.data;
    static const struct {
        const char* name;
        u32 count;
        f64 numbers[4];
        const char* texture;
    } expected[] = {{"count", 1, {-3}, ""}, {"is_calm", 1, {1}, ""}, {"ripples", 0, {0}, BARK_NAME}, {"rows", 4, {1, 2, 3, 4.5}, ""}, {"tint", 3, {0.5, 1, 0}, ""}};
    b8 result = material_config_is_custom(config) && strcmp(config->shader_name, "res://shaders/moved/water.y_shader.wgsl") == 0 && config->alpha == MATERIAL_ALPHA_CUTOUT && config->look == MATERIAL_LOOK_UNLIT &&
                yabs(config->alpha_cutoff - 0.25f) < 0.001f && config->double_sided && config->custom_value_count == 5 &&
                config->outline == 0.0f && !config->has_outline_color;
    for (u32 i = 0; i < 5 && result; ++i) {
        const MATERIAL_CUSTOM_VALUE* value = &config->custom_values[i];
        result = strcmp(value->name, expected[i].name) == 0 && value->number_count == expected[i].count && strcmp(value->texture_name, expected[i].texture) == 0;
        for (u32 n = 0; n < value->number_count && result; ++n) result = value->numbers[n] == expected[i].numbers[n];
        if (!result) PRINT_ERROR("Value '%s' of material '%s' is wrong.", value->name, name);
    }
    // Saved and read again, nothing is lost.
    if (result && strcmp(name, "water") == 0) result = material_config_save(config, "res://materials/water_saved.y_material") && custom_material_is_right("water_saved");
    resource_system_unload(&resource);
    return result;
}

static b8 materials_check(void) {
    // Those of a person. The first one's texture was moved since.
    MATERIAL_CONFIG expected = material_expected(0.25f, BARK_NAME);
    expected.albedo = (Vector4){{{0.25f, 1.0f, 1.0f, 0.5f}}};
    expected.roughness = 0.5f;
    expected.roughness_range = (Vector2){{{1.0f, 0.25f}}};
    expected.emissive = (Vector3){{{1.0f, 0.5f, 0.0f}}};
    expected.emissive_strength = 4.0f;
    expected.normal_scale = 2.0f;
    expected.occlusion = 0.75f;
    expected.look = MATERIAL_LOOK_TOON;
    expected.alpha = MATERIAL_ALPHA_CUTOUT;
    expected.alpha_cutoff = 0.3f;
    expected.double_sided = true;
    expected.outline = 0.03f;
    expected.outline_color = (Vector3){{{0.25f, 0.5f, 1.0f}}};
    expected.has_outline_color = true;
    strcpy(expected.map_names[MATERIAL_MAP_NORMAL], "res://models/pictures/my bark");
    strcpy(expected.map_names[MATERIAL_MAP_METALLIC_ROUGHNESS], "rough");
    b8 ok = material_is("hand", &expected);
    // Saved and read again, nothing is lost.
    ok = material_config_save(&expected, "res://materials/saved.y_material") && material_is("saved", &expected) && ok;
    ok = custom_material_is_right("water") && ok;
    expected = material_expected(0.0f, "");
    ok = material_is("empty", &expected) && ok;
    // Textures alone are shown as they are.
    expected.metallic = 1.0f;
    expected.emissive = (Vector3){{{1.0f, 1.0f, 1.0f}}};
    strcpy(expected.map_names[MATERIAL_MAP_METALLIC_ROUGHNESS], "rough");
    strcpy(expected.map_names[MATERIAL_MAP_EMISSIVE], "glow");
    ok = material_is("textures", &expected) && ok;
    RESOURCE resource;
    ok = !resource_system_load("broken", RESOURCE_TYPE_MATERIAL, 0, &resource) && ok;

    // Cooked, then loaded as it is.
    char names[4][MATERIAL_NAME_MAX_LENGTH];
    for (u32 i = 0; i < 2; ++i) {
        if (!resource_system_load("Tree", RESOURCE_TYPE_MESH, 0, &resource)) return false;
        const GEOMETRY_CONFIG* parts = resource.data;
        ok = resource.data_size == 4 && ok;
        for (u32 p = 0; p < resource.data_size && p < 4; ++p) {
            ok = strncmp(parts[p].material_name, "cooked://", 9) == 0 && (i == 0 || strcmp(parts[p].material_name, names[p]) == 0) && ok;
            strcpy(names[p], parts[p].material_name);
        }
        resource_system_unload(&resource);
    }
    // What a glTF file leaves out makes a material metal. Its factors are linear, ours are as on the screen.
    expected = material_expected(1.0f, ".jpg=abc");
    expected.albedo.r = 0.7297f;
    ok = material_is(names[0], &expected) && ok;
    expected = material_expected(0.0f, "res://models/pictures/my bark");
    expected.roughness = 0.25f;
    expected.emissive = (Vector3){{{1.0f, 0.7297f, 0.0f}}};
    expected.emissive_strength = 3.0f;
    expected.occlusion = 0.5f;
    expected.alpha = MATERIAL_ALPHA_CUTOUT;
    expected.alpha_cutoff = 0.4f;
    expected.double_sided = true;
    strcpy(expected.map_names[MATERIAL_MAP_METALLIC_ROUGHNESS], ".png=ab");
    strcpy(expected.map_names[MATERIAL_MAP_OCCLUSION], ".png=ab");
    ok = material_is(names[1], &expected) && ok;
    expected = material_expected(1.0f, "gone");
    expected.alpha = MATERIAL_ALPHA_BLEND;
    ok = material_is(names[2], &expected) && ok;
    expected = material_expected(1.0f, "");
    expected.normal_scale = 0.5f;
    strcpy(expected.map_names[MATERIAL_MAP_NORMAL], ".png=ab");
    ok = material_is(names[3], &expected) && ok;

    // A .mtl file: shininess and specular maps become roughness.
    if (!resource_system_load("Box", RESOURCE_TYPE_MESH, 0, &resource)) return false;
    const GEOMETRY_CONFIG* parts = resource.data;
    ok = resource.data_size == 2 && ok;
    for (u32 p = 0; p < resource.data_size && p < 2; ++p) strcpy(names[p], parts[p].material_name);
    resource_system_unload(&resource);
    expected = material_expected(0.0f, "");
    expected.albedo.g = 0.5f;
    expected.roughness = 0.5f;
    expected.emissive.r = 1.0f;
    ok = material_is(names[0], &expected) && ok;
    expected = material_expected(0.0f, "");
    expected.albedo.a = 0.5f;
    expected.alpha = MATERIAL_ALPHA_BLEND;
    expected.roughness_range = (Vector2){{{1.0f, 0.25f}}};
    strcpy(expected.map_names[MATERIAL_MAP_METALLIC_ROUGHNESS], "shine");
    ok = material_is(names[1], &expected) && ok;
    return ok;
}

static u8 materials_and_their_textures(void) {
    expect_to_be_true(vfs_mount("mtest", TEST_FOLDER, false));
    expect_to_be_true(write_file("mtest://models/Tree.gltf", model) && write_file("mtest://models/pictures/my bark.png", "x") && write_file("mtest://textures/moved/bark.png", "x"));
    expect_to_be_true(write_file("mtest://textures/moved/bark.png.import", "!version = 1\nid = \"711f9e37-b8ad-43cf-a297-127a25360e90\"\nimporter = \"image\"\ntype = \"texture\"\n"));
    expect_to_be_true(write_file("mtest://materials/hand.y_material",
                                 "!version = 1\nalbedo = [0.25, 1, 1, 0.5]\nalbedo_map = @ext(1)\nnormal_map = @ext(2)\nmetallic_roughness_map = \"rough\"\nmetallic = 0.25\nroughness = 0.5\n"
                                 "roughness_range = [1, 0.25]\nemissive = [1, 0.5, 0]\nemissive_strength = 4\nnormal_scale = 2\nocclusion = 0.75\nlight = \"toon\"\nalpha = \"cutout\"\nalpha_cutoff = 0.3\ndouble_sided = true\noutline = 0.03\noutline_color = [0.25, 0.5, 1]\n"
                                 "[ext_resource]\n1 = { id = \"711f9e37-b8ad-43cf-a297-127a25360e90\", path = \"res://textures/bark.png\" }\n2 = { path = \"res://models/pictures/my bark.png\" }\n"));
    expect_to_be_true(write_file("mtest://materials/empty.y_material", "!version = 1\n") && write_file("mtest://materials/broken.y_material", "!version = 1\nx\n"));
    // With a shader of its own, which was moved too. Its values can have any name.
    expect_to_be_true(write_file("mtest://shaders/moved/water.y_shader.wgsl", "x") &&
                      write_file("mtest://shaders/moved/water.y_shader.wgsl.import", "!version = 1\nid = \"5f1c37a5-7c2f-4e39-bf0c-0d0f6fbb1a10\"\nimporter = \"wgsl\"\ntype = \"shader\"\n"));
    expect_to_be_true(write_file("mtest://materials/water.y_material",
                                 "!version = 1\nid = \"0c1f37a5-7c2f-4e39-bf0c-0d0f6fbb1a10\"\nshader = @ext(1)\ntint = [0.5, 1, 0]\nrows = [[1, 2], [3, 4.5]]\ncount = -3\nis_calm = true\nripples = @ext(2)\nlight = \"unlit\"\n"
                                 "alpha = \"cutout\"\nalpha_cutoff = 0.25\ndouble_sided = true\noutline = 0\n[ext_resource]\n1 = { id = \"5f1c37a5-7c2f-4e39-bf0c-0d0f6fbb1a10\", path = \"res://shaders/water.y_shader.wgsl\" }\n"
                                 "2 = { id = \"711f9e37-b8ad-43cf-a297-127a25360e90\", path = \"res://textures/bark.png\" }\n"));
    expect_to_be_true(write_file("mtest://materials/textures.y_material", "!version = 1\nmetallic_roughness_map = \"rough\"\nemissive_map = \"glow\"\n"));
    expect_to_be_true(write_file("mtest://models/Box.obj", box) && write_file("mtest://models/Box.mtl", box_materials));
    vfs_unmount("mtest");

    expect_to_be_true(vfs_mount("cache", TEST_FOLDER "/cache", false));
    RESOURCE_SYSTEM_CONFIG config = {.max_loader_count = 16, .asset_base_path = TEST_FOLDER};
    u64 size = 0;
    resource_system_init(&size, 0, &config);
    void* state = yallocate(size, MEMORY_TAG_ARRAY);
    expect_to_be_true(resource_system_init(&size, state, &config));
    const b8 ok = materials_check();
    resource_system_shutdown(state);
    yfree(state);
    vfs_unmount("cache");
    expect_to_be_true(ok);
    return true;
}

void material_register_tests(void) {
    test_manager_register_test(materials_and_their_textures, "Materials of files and models, and where their textures are");
}
