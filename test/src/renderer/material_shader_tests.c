#include "material_shader_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <math/ymath.h>
#include <renderer/material_shader.h>
#include <renderer/picture_effects.h>
#include <renderer/shader_source.h>
#include <stdio.h>
#include <string.h>

#define FRAGMENT "fn fragment(in: surface_input, m: material_values, s: ptr<function, surface>) {}"

#define PICTURE "fn picture(in: picture_input, m: material_values) -> vec3f { return in.color; }"
#define VERTEX "fn vertex(in: vertex_input, m: material_values, v: ptr<function, vertex_result>) {}"
#define STRENGTH "struct material_values {\n  strength: f32,\n  way: vec3f,\n}\n"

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
    expect_should_be(160, info.outline_offset);
    expect_should_be(176, info.values_size);
    expect_to_be_true(info.values[0].is_color && info.values[1].is_color && !info.values[2].is_color);
    expect_to_be_true(info.values[2].has_range && info.values[2].range[1] == 4.0);
    expect_to_be_true(info.uses_time);
    expect_should_be(2, info.texture_count);
    expect_to_be_true(strcmp(info.textures[1].name, "ripples") == 0 && info.textures[1].use == TEXTURE_USE_MAP_NORMAL);
    expect_should_be(184, material_shader_data_size(&info));

    u32 data[46];
    material_shader_defaults_write(&info, data);
    const f32* numbers = (const f32*)data;
    expect_float_to_be(0.2f, numbers[1]);
    expect_float_to_be(1.0f, numbers[4]);  // Colors are white if nothing else is said.
    expect_float_to_be(1.5f, numbers[7]);
    expect_float_to_be(0.0f, numbers[8]);
    expect_should_be(-2, (i32)data[10]);
    expect_float_to_be(1.0f, numbers[35]);
    expect_should_be(0, data[45]);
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
        {"\n// @light cartoon\n", "2: there is no light 'cartoon'"},
        {"// @light toon\n// @light pbr\n", "2: there are two"},
        {"struct material_values {\n  light: f32,\n}", "2: 'light' is a name of the engine"},
        {FRAGMENT "\nfn light(l: light_input) -> vec3f {}", "2: it has to be 'fn light(l: light_input, s: surface) -> vec3f'"},
        {FRAGMENT "\nfn light(l: light_input, s: surface) -> vec4f {}", "2:"},
        {FRAGMENT "\nfn light(l: light_input, s: surface, x: f32) -> vec3f {}", "2:"},
        {FRAGMENT "\nfn light(l: light_input, s: surface, m: material_values, x: f32) -> vec3f {}", "2:"},
        {FRAGMENT "\n\nfn ambient(a: light_input, s: surface) -> vec3f {}", "3: it has to be 'fn ambient(a: ambient_input, s: surface) -> vec3f'"},
        // Without a limit, culling couldn't know where things are.
        {FRAGMENT "\n" VERTEX, "2: vertex() needs a line that says how far it moves things at most, in meters: '// @move_max 0.5'"},
        {"\n// @move_max 1\n" FRAGMENT, "2: @move_max is for vertex(), which isn't there"},
        {STRENGTH "// @move_max force\n" FRAGMENT VERTEX, "5: @move_max: there is no value 'force'"},
        {STRENGTH "// @move_max way\n" FRAGMENT VERTEX, "5: @move_max: 'way' has to be a f32"},
        {STRENGTH "// @move_max strength * strength\n" FRAGMENT VERTEX, "5: @move_max can have one value and one number"},
        {STRENGTH "// @move_max strength * 2 * 2\n" FRAGMENT VERTEX, "5: @move_max can have one value and one number"},
        {STRENGTH "// @move_max strength + 1\n" FRAGMENT VERTEX, "5: @move_max can have one value and one number"},
        {STRENGTH "// @move_max strength *\n" FRAGMENT VERTEX, "5: @move_max says how far"},
        {"// @move_max\n" FRAGMENT VERTEX, "1: @move_max says how far"},
        {"// @move_max 0\n" FRAGMENT VERTEX, "1: @move_max needs a number above 0"},
        {"// @move_max -2\n" FRAGMENT VERTEX, "1: @move_max needs a number above 0"},
        {"// @move_max nan\n" FRAGMENT VERTEX, "1: @move_max: there is no value 'nan'"},
        {"// @move_max 1\n// @move_max 2\n" FRAGMENT VERTEX, "2: there are two @move_max lines"},
        {"// @move_max 1\n" FRAGMENT "\nfn vertex(in: vertex_input) -> vec3f {}", "3: it has to be 'fn vertex(in: vertex_input, m: material_values, v: ptr<function, vertex_result>)'"},
        {"// @move_max 1\n" FRAGMENT "\nfn vertex(in: vertex_input, m: material_values, v: ptr<function, surface>) {}", "3: it has to be"},
        {"// @move_max 1\n" FRAGMENT "\nfn vertex(in: vertex_input, m: material_values, v: ptr<function, vertex_result>) -> f32 {}", "3: it has to be"},
        {"// @move_max 1\n" FRAGMENT "\nfn vertex(in: vertex_input, m: material_values", "3: it has to be"},
        {"// @move_max 1\n// @texture wind: data\n" FRAGMENT "\nfn vertex(in: vertex_input, m: material_values, v: ptr<function, vertex_result>) {\n  if (true) {}\n  let a = sample_wind(in.uv);\n}",
         "6: vertex() can't find out how much detail it needs, so it has to say it: sample_wind_level(uv, 0.0)"},
        {"// @outline\n" FRAGMENT, "1: @outline says how wide the outline is, in meters: '// @outline 0.02'"},
        {"// @outline thickness\n" FRAGMENT, "1: @outline: there is no value 'thickness'"},
        {"// @outline 1\n// @outline 2\n" FRAGMENT, "2: there are two @outline lines"},
        {FRAGMENT "\nfn outline(in: surface_input) -> vec3f {}", "2: it has to be 'fn outline(in: surface_input, m: material_values) -> vec3f'"},
        {FRAGMENT "\nfn outline(in: surface_input, m: material_values) -> vec4f {}", "2: it has to be 'fn outline("},
        {"struct material_values {\n  outline_color: vec3f,\n}", "2: 'outline_color' is a name of the engine"},
        {"\n// @stage light\n" FRAGMENT, "2: @stage is for picture(), which isn't there"},
        {"// @stage early\n" PICTURE, "1: there is no stage 'early'"},
        {"// @stage light\n// @stage light\n" PICTURE, "2: there are two @stage lines"},
        {PICTURE "\n" FRAGMENT, "2: fragment() is for surfaces, and this shader has a picture()"},
        {"// @light toon\n" PICTURE, "1: '@light' is for surfaces"},
        {"// @outline 1\n" PICTURE, "1: '@outline' is for surfaces"},
        {"\nfn picture(in: picture_input) -> vec3f {}", "2: it has to be 'fn picture(in: picture_input, m: material_values) -> vec3f'"},
        {"fn picture(in: picture_input, m: material_values) -> vec4f {}", "1: it has to be 'fn picture("},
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

// How far vertex() can go, from the values of a material.
static u8 test_material_shader_move_max(void) {
    static const struct {
        const char* line;
        f32 strength, expected;
    } cases[] = {{"// @move_max 0.5\n", 3.0f, 0.5f}, {"//@move_max strength\n", 3.0f, 3.0f}, {"// @move_max strength * 2\r\n", -1.5f, 3.0f}, {"// @move_max 0.25*strength  \n", 2.0f, 0.5f}, {"// @move_max strength\n", 0.0f, 0.0f}};
    MATERIAL_SHADER_INFO info;
    char error[MATERIAL_SHADER_ERROR_MAX];
    for (u32 i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        char author[1024];
        snprintf(author, sizeof(author), "struct material_values { other: vec4f, strength: f32 }\n%s" FRAGMENT "\n" VERTEX, cases[i].line);
        const b8 is_right = material_shader_parse(author, &info, error);
        if (!is_right) PRINT_ERROR("Case %u: %s", i, error);
        expect_to_be_true(is_right && info.has_vertex);
        f32 data[8] = {9.0f, 9.0f, 9.0f, 9.0f, cases[i].strength};
        expect_float_to_be(cases[i].expected, material_shader_move_max(&info, data));
    }
    expect_to_be_true(material_shader_parse(FRAGMENT, &info, error));
    expect_to_be_false(info.has_vertex);
    expect_float_to_be(0.0f, material_shader_move_max(&info, 0));
    return true;
}

// How wide a shader's outline is, which color it has, and that only the shader for the world gets it.
static u8 test_material_shader_outline(void) {
    MATERIAL_SHADER_INFO info;
    char error[MATERIAL_SHADER_ERROR_MAX];
    SHADER_SOURCE_PART parts[SHADER_SOURCE_MAX_PARTS];
    u32 part_count = 0;
    MATERIAL_SHADER_FILES files = {.engine = {"t", "// first\n// @material\n"}, .common = {"c", ""}, .author = {"a", FRAGMENT}, .look = MATERIAL_LOOK_PBR, .is_lit = true};
    files.looks[MATERIAL_LOOK_PBR] = (MATERIAL_SHADER_FILE){"pbr", ""};
    for (u32 i = 0; i < 3; ++i) {
        static const char* const authors[] = {FRAGMENT, STRENGTH "// @outline strength * 0.5\n" FRAGMENT, STRENGTH FRAGMENT "\nfn outline(in: surface_input, m: material_values) -> vec3f {}"};
        static const f32 widths[] = {0.0f, 1.5f, 0.0f};
        files.author.text = authors[i];
        expect_to_be_true(material_shader_parse(authors[i], &info, error));
        const f32 data[8] = {-3.0f};
        expect_float_to_be(widths[i], material_shader_outline_width(&info, data));
        expect_should_be(i == 2, info.has_outline_color);
        files.is_lit = true;
        char* text = material_shader_assemble(&info, &files, 0, parts, &part_count);
        expect_to_be_true(strstr(text, "fn material_outline_color(") != 0);
        expect_should_be(i == 2, strstr(text, "return outline(in, m);") != 0);
        expect_to_be_true(strstr(text, i == 0 ? "material_place + 1u" : "material_place + 3u") != 0);
        yfree(text);
        files.is_lit = false;
        text = material_shader_assemble(&info, &files, 0, parts, &part_count);
        expect_to_be_true(strstr(text, "fn material_outline") == 0);
        yfree(text);
    }
    return true;
}

// What a shader for the whole picture reads, what the engine makes of it, and which place it gets.
static u8 test_material_shader_picture(void) {
    static const struct {
        const char* text;
        b8 is_light, reads_picture, reads_depth, is_fusable;
    } cases[] = {
        {PICTURE, false, false, false, true},
        {"// @stage display\n// picture_at() isn't called\n" PICTURE, false, false, false, true},
        {"// @stage light\n" PICTURE, true, false, false, false},
        {"fn near(uv: vec2f) -> vec3f { return picture_at(uv); }\n" PICTURE, false, true, false, false},
        {"// @stage light\nfn picture(in: picture_input, m: material_values) -> vec3f { return vec3f(picture_depth(in.uv)); }", true, false, true, false},
    };
    MATERIAL_SHADER_INFO infos[5];
    char error[MATERIAL_SHADER_ERROR_MAX];
    SHADER_SOURCE_PART parts[SHADER_SOURCE_MAX_PARTS];
    u32 part_count = 0;
    for (u32 i = 0; i < 5; ++i) {
        expect_to_be_true(material_shader_parse(cases[i].text, &infos[i], error));
        expect_to_be_true(infos[i].is_picture);
        expect_should_be(cases[i].is_light, infos[i].is_light_stage);
        expect_should_be(cases[i].reads_picture, infos[i].reads_picture);
        expect_should_be(cases[i].reads_depth, infos[i].reads_depth);
        expect_should_be(cases[i].is_fusable, material_shader_is_fusable(&infos[i]));
        const MATERIAL_SHADER_FILES files = {.engine = {"t", "first\n// @material\n"}, .common = {"c", "common\n"}, .author = {"a", cases[i].text}};
        char* text = material_shader_assemble(&infos[i], &files, 0, parts, &part_count);
        expect_to_be_true(strncmp(text, "#define PICTURE\n", 16) == 0);
        expect_should_be(cases[i].is_light, strstr(text, "#define PICTURE_LIGHT\n") != 0);
        expect_should_be(cases[i].reads_depth, strstr(text, "#define PICTURE_DEPTH\n") != 0);
        yfree(text);
    }

    // Who is drawn when. Effects for light always come first, and only the first one for display can go into tonemapping.
    MATERIAL materials[6] = {0};
    MATERIAL* const all[] = {&materials[0], &materials[1], &materials[2], &materials[3], &materials[4], &materials[5]};
    const MATERIAL_SHADER_INFO *own = &infos[0], *light = &infos[2], *reads = &infos[3], *fog = &infos[4];
    PICTURE_PLAN plan = picture_plan_create(all, (const MATERIAL_SHADER_INFO* const[]){own, fog, own, light, reads, 0}, 6);
    expect_should_be(2, plan.light_count);
    expect_to_be_true(plan.light[0].material == &materials[1] && plan.light[0].place == 1);
    expect_to_be_true(plan.light[1].material == &materials[3] && plan.light[1].place == 3);
    expect_to_be_true(plan.fused.material == &materials[0]);
    expect_should_be(2, plan.display_count);
    expect_to_be_true(plan.display[0].material == &materials[2] && plan.display[1].material == &materials[4]);
    expect_to_be_true(plan.reads_depth);
    // One that comes after another one can't go before it.
    plan = picture_plan_create(all, (const MATERIAL_SHADER_INFO* const[]){reads, own}, 2);
    expect_to_be_true(!plan.fused.material && plan.display_count == 2 && !plan.reads_depth);
    plan = picture_plan_create(all, 0, 0);
    expect_to_be_true(!plan.fused.material && !plan.light_count && !plan.display_count && !plan.reads_depth);
    return true;
}

// The engine's shaders only get what vertex() needs if there is one.
static u8 test_material_shader_vertex_assembly(void) {
    MATERIAL_SHADER_INFO info;
    char error[MATERIAL_SHADER_ERROR_MAX];
    SHADER_SOURCE_PART parts[SHADER_SOURCE_MAX_PARTS];
    u32 part_count = 0;
    MATERIAL_SHADER_FILES files = {.engine = {"t", "first\n// @material\nlast\n"}, .common = {"c", "common\n"}, .author = {"flag", "// @move_max strength * 2\nstruct material_values { strength: f32 }\n" FRAGMENT "\n" VERTEX "\nwrong\n"}};
    expect_to_be_true(material_shader_parse(files.author.text, &info, error));
    char* text = material_shader_assemble(&info, &files, 0, parts, &part_count);
    expect_should_be(6, part_count);
    expect_to_be_true(strncmp(text, "#define MOVES\nfirst\n", 20) == 0);
    expect_to_be_true(strstr(text, "fn material_move(in: VertexInput") != 0);
    expect_to_be_true(strstr(text, "let most = abs(m.strength) * f32(2);") != 0);
    // The line in front doesn't put off those of the files.
    static const struct {
        const char* line;
        const char* expected;
    } lines[] = {{"first\n", "t:1:5"}, {"wrong\n", "flag:5:5"}, {"last\n", "t:3:5"}};
    for (u32 i = 0; i < 3; ++i) {
        u32 line = 1;
        for (const char* c = text; c < strstr(text, lines[i].line); ++c) line += *c == '\n';
        char message[64];
        snprintf(message, sizeof(message), "wgsl:%u:5\n", line);
        char* translated = shader_source_error_translate(parts, part_count, message);
        expect_to_be_true(strstr(translated, lines[i].expected) != 0);
        yfree(translated);
    }
    yfree(text);

    files.author.text = FRAGMENT;
    expect_to_be_true(material_shader_parse(files.author.text, &info, error));
    text = material_shader_assemble(&info, &files, 0, parts, &part_count);
    expect_to_be_true(strncmp(text, "first\n", 6) == 0 && strstr(text, "MOVES") == 0 && strstr(text, "material_move") == 0);
    yfree(text);
    return true;
}

static u8 test_material_shader_assembly(void) {
    MATERIAL_SHADER_INFO info;
    char error[MATERIAL_SHADER_ERROR_MAX];
    expect_to_be_true(material_shader_parse(water, &info, error));
    SHADER_SOURCE_PART parts[SHADER_SOURCE_MAX_PARTS];
    u32 part_count = 0;
    MATERIAL_SHADER_FILES files = {.engine = {"t", "a\n"}, .common = {"c", "common\n"}, .author = {"water", water}};
    expect_to_be_true(material_shader_assemble(&info, &files, 10, parts, &part_count) == 0);
    files.engine.text = "first\n// @material\nlast\n";
    char* text = material_shader_assemble(&info, &files, 10, parts, &part_count);
    expect_should_be(5, part_count);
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
    char* translated = shader_source_error_translate(parts, part_count, message);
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
    const char* const author = FRAGMENT;
    expect_to_be_true(material_shader_parse(author, &info, error));
    expect_should_be(32, material_shader_data_size(&info));
    expect_to_be_false(info.uses_time);
    SHADER_SOURCE_PART parts[SHADER_SOURCE_MAX_PARTS];
    u32 part_count = 0;
    const MATERIAL_SHADER_FILES files = {.engine = {"t", "first\n// @material\n"}, .common = {"c", ""}, .author = {"a", author}};
    char* text = material_shader_assemble(&info, &files, 0, parts, &part_count);
    expect_to_be_true(text && strstr(text, "struct material_values") != 0);
    yfree(text);
    return true;
}

// Which light() and ambient() a shader gets.
static u8 test_material_shader_looks(void) {
    static const char* const pbr = "// fn light(\nfn light(l: light_input, s: surface) -> vec3f { return pbr_x(); }\nfn ambient(a: ambient_input, s: surface) -> vec3f { return s.albedo; }\n";
    static const char* const unlit = "fn ambient(a: ambient_input, s: surface) -> vec3f { return s.albedo; }\n";
    static const char* const own_light = "fn light(l: light_input, s: surface,\n  m: material_values,) -> vec3<f32> { return light_pbr(l, s); }\n";
    static const char* const own_ambient = "fn ambient(a: ambient_input, s: surface) -> vec3f { return s.albedo; }\n";
    const struct {
        const char* light_line;
        const char* functions[2];
        E_MATERIAL_LOOK look;
        b8 is_lit;
        u32 looks;
        /** @brief What has to be in the text, and what can't be. */
        const char* expected[3];
        const char* unexpected[2];
    } cases[] = {
        // Realistic light if nothing is said.
        {"", {"", ""}, MATERIAL_LOOK_OF_SHADER, true, 1u << MATERIAL_LOOK_PBR, {"HAS_LIGHT = true", "return light_pbr(l, s);", "fn light_pbr(l"}, {"fn light(l", 0}},
        // unlit has no light(). The material's choice comes before the file's.
        {"// @light unlit\n", {"", ""}, MATERIAL_LOOK_OF_SHADER, true, 1u << MATERIAL_LOOK_UNLIT, {"HAS_LIGHT = false", "return ambient_unlit(a, s);", 0}, {"light_unlit", 0}},
        {"// @light pbr\n", {"", ""}, MATERIAL_LOOK_UNLIT, true, 1u << MATERIAL_LOOK_UNLIT, {"HAS_LIGHT = false", 0}, {"pbr_x", 0}},
        // The missing function is that of the look, and a ready-made one can be called.
        {"// @light unlit\n", {own_light, ""}, MATERIAL_LOOK_OF_SHADER, true, 1u << MATERIAL_LOOK_UNLIT | 1u << MATERIAL_LOOK_PBR,
         {"HAS_LIGHT = true", "return light(l, s, m);", "return ambient_unlit(a, s);"}, {0}},
        // With both of its own, no look is needed, so an author can copy one with all its helpers.
        {"", {own_ambient, "fn light(l: light_input, s: surface) -> vec3f { return pbr_x(); }"}, MATERIAL_LOOK_TOON, true, 0, {"return light(l, s);", "return ambient(a, s);", 0}, {"light_pbr", "light_toon"}},
        // The shadow pass has no light, but what an author calls has to be there.
        {"", {"", ""}, MATERIAL_LOOK_OF_SHADER, false, 0, {0}, {"HAS_LIGHT", "pbr"}},
        {"", {own_light, ""}, MATERIAL_LOOK_OF_SHADER, false, 1u << MATERIAL_LOOK_PBR, {"fn light_pbr(l", 0}, {"HAS_LIGHT", 0}},
    };
    for (u32 i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        char author[1024], error[MATERIAL_SHADER_ERROR_MAX];
        snprintf(author, sizeof(author), "%s" FRAGMENT "\n%s%s", cases[i].light_line, cases[i].functions[0], cases[i].functions[1]);
        MATERIAL_SHADER_INFO info;
        const b8 is_parsed = material_shader_parse(author, &info, error);
        if (!is_parsed) PRINT_ERROR("Case %u: %s", i, error);
        expect_to_be_true(is_parsed);
        expect_should_be(cases[i].looks, material_shader_looks_needed(&info, cases[i].look, cases[i].is_lit));

        MATERIAL_SHADER_FILES files = {.engine = {"t", "\n// @material\n"}, .common = {"c", ""}, .author = {"a", author}, .look = cases[i].look, .is_lit = cases[i].is_lit};
        if (cases[i].looks & (1u << MATERIAL_LOOK_PBR)) files.looks[MATERIAL_LOOK_PBR] = (MATERIAL_SHADER_FILE){"pbr", pbr};
        if (cases[i].looks & (1u << MATERIAL_LOOK_UNLIT)) files.looks[MATERIAL_LOOK_UNLIT] = (MATERIAL_SHADER_FILE){"unlit", unlit};
        SHADER_SOURCE_PART parts[SHADER_SOURCE_MAX_PARTS];
        u32 part_count = 0;
        char* text = material_shader_assemble(&info, &files, 0, parts, &part_count);
        expect_to_be_true(text != 0);
        for (u32 e = 0; e < 3 && cases[i].expected[e]; ++e) {
            if (!strstr(text, cases[i].expected[e])) PRINT_ERROR("Case %u: '%s' is missing.", i, cases[i].expected[e]);
            expect_to_be_true(strstr(text, cases[i].expected[e]) != 0);
        }
        for (u32 e = 0; e < 2 && cases[i].unexpected[e]; ++e) {
            if (strstr(text, cases[i].unexpected[e])) PRINT_ERROR("Case %u: '%s' shouldn't be there.", i, cases[i].unexpected[e]);
            expect_to_be_true(strstr(text, cases[i].unexpected[e]) == 0);
        }
        // Errors in a look's file have its lines.
        if (cases[i].looks == 1u << MATERIAL_LOOK_PBR) {
            u32 line = 1;
            for (const char* c = text; c < strstr(text, "fn ambient_pbr"); ++c) line += *c == '\n';
            char message[64];
            snprintf(message, sizeof(message), "wgsl:%u:5\n", line);
            char* translated = shader_source_error_translate(parts, part_count, message);
            expect_to_be_true(strstr(translated, "pbr:3:5") != 0);
            yfree(translated);
        }
        yfree(text);
    }
    expect_should_be(MATERIAL_LOOK_BLINN_PHONG, material_look_find("blinn_phong"));
    expect_should_be(MATERIAL_LOOK_OF_SHADER, material_look_find(""));
    expect_should_be(MATERIAL_LOOK_OF_SHADER, material_look_find("Toon"));
    return true;
}

void material_shader_register_tests(void) {
    test_manager_register_test(test_material_shader_values, "Material shaders: where values are, and their defaults");
    test_manager_register_test(test_material_shader_mistakes, "Material shaders: mistakes have the author's line");
    test_manager_register_test(test_material_shader_move_max, "Material shaders: how far vertex() can move things");
    test_manager_register_test(test_material_shader_outline, "Material shaders: how wide an outline is, and its color");
    test_manager_register_test(test_material_shader_picture, "Material shaders: effects over the whole picture");
    test_manager_register_test(test_material_shader_vertex_assembly, "Material shaders: vertex() only costs those that have one");
    test_manager_register_test(test_material_shader_assembly, "Material shaders: what the engine writes, and lines of errors in it");
    test_manager_register_test(test_material_shader_looks, "Material shaders: which light() and ambient() they get");
    test_manager_register_test(test_material_shader_empty, "Material shaders: without values and textures");
}
