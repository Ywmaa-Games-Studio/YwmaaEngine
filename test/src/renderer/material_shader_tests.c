#include "material_shader_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <math/ymath.h>
#include <renderer/material_shader.h>
#include <renderer/shader_source.h>
#include <stdio.h>
#include <string.h>

static const char* const water =
    "// struct material_values { old: f32 }\n"
    "struct material_values {\n"
    "    tint: vec4f,  // @color @default(0.1, 0.2, 0.3, 1)\n"
    "    glow: vec3<f32>,  // @color\n"
    "    speed: f32,  // How fast. @range(0, 4) @default(1.5)\n"
    "    /* a: f32, */ wave: vec2f, count: i32,  // @default(-2)\n"
    "    turn: mat4x4f,\n"
    "    colors: array<vec4<f32>, 2>,  // @default(1)\n"
    "    bits: u32\n"
    "}\n"
    "// @texture bark: color\n"
    "//   @texture ripples : normal\n"
    "fn fragment(in: surface_input, m: material_values, s: ptr<function, surface>) {\n"
    "    (*s).albedo = m.tint.rgb * sample_bark(in.uv + in.time).rgb;\n"
    "}\n";

static u8 test_material_shader_values(void) {
    MATERIAL_SHADER_INFO info;
    char error[MATERIAL_SHADER_ERROR_MAX];
    expect_to_be_true(material_shader_parse(water, &info, error));
    // As WGSL lays them out in uniform buffers.
    static const struct {
        const char* name;
        u32 offset, numbers, elements;
    } expected[] = {{"tint", 0, 4, 1}, {"glow", 16, 3, 1}, {"speed", 28, 1, 1}, {"wave", 32, 2, 1}, {"count", 40, 1, 1}, {"turn", 48, 4, 4}, {"colors", 112, 4, 2}, {"bits", 144, 1, 1}};
    expect_should_be(8, info.value_count);
    for (u32 i = 0; i < 8; ++i) {
        const MATERIAL_SHADER_VALUE* value = material_shader_value_find(&info, expected[i].name);
        expect_to_be_true(value == &info.values[i]);
        expect_should_be(expected[i].offset, value->offset);
        expect_should_be(expected[i].numbers, value->numbers_per_element);
        expect_should_be(expected[i].elements, value->element_count);
    }
    expect_should_be(148, info.alpha_cutoff_offset);
    expect_should_be(152, info.flags_offset);
    expect_should_be(160, info.values_size);
    expect_to_be_true(info.values[0].is_color && info.values[1].is_color && !info.values[2].is_color);
    expect_to_be_true(info.values[2].has_range && info.values[2].range[1] == 4.0);
    expect_to_be_true(info.uses_time);
    expect_should_be(2, info.texture_count);
    expect_to_be_true(strcmp(info.textures[1].name, "ripples") == 0 && info.textures[1].use == TEXTURE_USE_MAP_NORMAL);
    expect_should_be(168, material_shader_data_size(&info));

    u32 data[42];
    material_shader_defaults_write(&info, data);
    const f32* numbers = (const f32*)data;
    expect_float_to_be(0.2f, numbers[1]);
    expect_float_to_be(1.0f, numbers[4]);  // Colors are white if nothing else is said.
    expect_float_to_be(1.5f, numbers[7]);
    expect_float_to_be(0.0f, numbers[8]);
    expect_should_be(-2, (i32)data[10]);
    expect_float_to_be(1.0f, numbers[35]);
    expect_should_be(0, data[41]);
    material_shader_value_write(material_shader_value_find(&info, "bits"), (const f64[]){4000000000.0}, data);
    expect_should_be(4000000000u, data[36]);
    material_shader_value_write(material_shader_value_find(&info, "colors"), (const f64[]){1, 2, 3, 4, 5, 6, 7, 8}, data);
    expect_float_to_be(4.0f, numbers[31]);
    expect_float_to_be(5.0f, numbers[32]);
    return true;
}

// The line of a mistake, and what is wrong.
static u8 test_material_shader_mistakes(void) {
    static const char* const wrong[][2] = {
        {"\nstruct material_values {\n  a: f32,\n  b: vec2h,\n}\n", "4:"},
        {"struct material_values {\n  a: f32\n  b: f32 }", "2:"},
        {"struct material_values {\n  a: f32, // @colour\n}", "2: '@colour'"},
        {"struct material_values {\n  a: f32, // @color\n}", "2:"},
        {"struct material_values {\n  @size(32) a: f32,\n}", "2:"},
        {"struct material_values {\n  a: vec3f, // @default(1, 2)\n}", "2:"},
        {"struct material_values {\n  // @default(1)\n  a: f32,\n}", "2:"},
        {"struct material_values {\n  a: f32,\n  a: f32,\n}", "3: there are two of 'a'"},
        {"struct material_values {\n  alpha: f32,\n}", "2:"},
        {"struct material_values {\n  a: array<f32, 4>,\n}", "2:"},
        {"struct material_values {\n  a: f32,\n", "2:"},
        {"\n// @texture bark\n", "2:"},
        {"\n// @texture bark: wood\n", "2:"},
        {"\n#ifdef MDI\n", "2:"},
        {"\n\n@group(2) @binding(0) var t: texture_2d<f32>;\n", "3: @group"},
        {"fn fragments() {}\n", "1:"},
    };
    MATERIAL_SHADER_INFO info;
    char error[MATERIAL_SHADER_ERROR_MAX];
    for (u32 i = 0; i < sizeof(wrong) / sizeof(wrong[0]); ++i) {
        const b8 is_right = !material_shader_parse(wrong[i][0], &info, error) && strncmp(error, wrong[i][1], strlen(wrong[i][1])) == 0;
        if (!is_right) PRINT_ERROR("Mistake %u gives '%s', not '%s'.", i, error, wrong[i][1]);
        expect_to_be_true(is_right);
    }
    return true;
}

static u8 test_material_shader_assembly(void) {
    MATERIAL_SHADER_INFO info;
    char error[MATERIAL_SHADER_ERROR_MAX];
    expect_to_be_true(material_shader_parse(water, &info, error));
    SHADER_SOURCE_PART parts[MATERIAL_SHADER_PART_COUNT];
    expect_to_be_true(material_shader_assemble(&info, "t", "a\n", "c", "b\n", "water", water, 10, parts) == 0);
    char* text = material_shader_assemble(&info, "t", "first\n// @material\nlast\n", "c", "common\n", "water", water, 10, parts);
    expect_to_be_true(text != 0);
    static const char* const expected[] = {
        "first\n", "common\n", "material_alpha_cutoff: f32", "material_flags: u32", "fn sample_bark(uv: vec2f)", "fn sample_ripples_in_branch(", "fn has_bark()",
        "@binding(10) var material_sampler_0", "@binding(13) var material_texture_1", "last\n"};
    for (u32 i = 0; i < sizeof(expected) / sizeof(expected[0]); ++i) {
        const b8 is_there = strstr(text, expected[i]) != 0;
        if (!is_there) PRINT_ERROR("'%s' is missing.", expected[i]);
        expect_to_be_true(is_there);
    }

    // A compiler's message about a line of the author's has that line, not the one in the whole text.
    u32 line = 1;
    const char* const found = strstr(text, "    (*s).albedo");
    for (const char* c = text; c < found; ++c) line += *c == '\n';
    char message[128], wanted[128];
    snprintf(message, sizeof(message), "error: wrong\n  --> wgsl:%u:5\n%u | x\n", line, line);
    char* translated = shader_source_error_translate(parts, MATERIAL_SHADER_PART_COUNT, message);
    snprintf(wanted, sizeof(wanted), "water:14:5");
    expect_to_be_true(strstr(translated, wanted) != 0 && strstr(translated, "14 | x") != 0);
    yfree(translated);
    yfree(text);
    return true;
}

// The least an author can write: no values, no textures.
static u8 test_material_shader_empty(void) {
    MATERIAL_SHADER_INFO info;
    char error[MATERIAL_SHADER_ERROR_MAX];
    const char* const author = "fn fragment(in: surface_input, m: material_values, s: ptr<function, surface>) {}";
    expect_to_be_true(material_shader_parse(author, &info, error));
    expect_should_be(16, material_shader_data_size(&info));
    expect_to_be_false(info.uses_time);
    SHADER_SOURCE_PART parts[MATERIAL_SHADER_PART_COUNT];
    char* text = material_shader_assemble(&info, "t", "first\n// @material\n", "c", "", "a", author, 0, parts);
    expect_to_be_true(text && strstr(text, "struct material_values") != 0);
    yfree(text);
    return true;
}

void material_shader_register_tests(void) {
    test_manager_register_test(test_material_shader_values, "Material shaders: where values are, and their defaults");
    test_manager_register_test(test_material_shader_mistakes, "Material shaders: mistakes have the author's line");
    test_manager_register_test(test_material_shader_assembly, "Material shaders: what the engine writes, and lines of errors in it");
    test_manager_register_test(test_material_shader_empty, "Material shaders: without values and textures");
}
