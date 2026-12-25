#include "ytext_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <core/ytext.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define TEST_FOLDER ".zig-cache/ytext_test"

static YTEXT* parse(const char* text) {
    return ytext_parse(text, strlen(text), "test", false);
}

// Whether a text is written like this, and that again as itself.
static b8 written_is(const char* text, const char* expected) {
    b8 ok = true;
    for (u32 i = 0; i < 2 && ok; ++i) {
        YTEXT* document = parse(i ? expected : text);
        if (!document) return false;
        u64 length = 0;
        char* written = ytext_write(document, &length);
        ok = strcmp(written, expected) == 0 && length == strlen(expected);
        if (!ok) PRINT_ERROR("Expected:\n%s\nbut got:\n%s", expected, written);
        yfree(written);
        ytext_destroy(document);
    }
    return ok;
}

static b8 value_is(const char* value, const char* expected) {
    char text[512], expected_text[512];
    snprintf(text, sizeof(text), "!version = 1\na = %s\n", value);
    snprintf(expected_text, sizeof(expected_text), "!version = 1\na = %s\n", expected);
    return written_is(text, expected_text);
}

static u8 ytext_one_form(void) {
    // Order, spaces, comments, line ends and commas.
    expect_to_be_true(written_is("\xEF\xBB\xBF# a scene\r\n\r\n!version=1\r\nz=1 # last\r\nid = \"x\"\r\na = { c = 1, b = [1,\n 2, # two\n 3,], }\r\n"
                                 "[ext_resource]\n10 = 1\n9 = 2\n1a = 3\n[empty]\n[entity name=\"B\" id=\"e2\"]\n[entity id=\"e1\"]\nx = @ext(10)",
                                 "!version = 1\nid = \"x\"\na = { b = [1, 2, 3], c = 1 }\nz = 1\n\n"
                                 "[ext_resource]\n9 = 2\n10 = 1\n1a = 3\n\n[entity id=\"e2\" name=\"B\"]\n\n[entity id=\"e1\"]\nx = @ext(10)\n"));
    expect_to_be_true(value_is("\"\\u0041\\u00e9\\u20ac \\\\ \\\" \\n\\t\\u0001 é\"", "\"A\xC3\xA9\xE2\x82\xAC \\\\ \\\" \\n\\t\\u0001 é\""));
    expect_to_be_true(value_is("[[], {}, [{ \"a b\" = true }], @sub(\"a b\")]", "[[], {}, [{ \"a b\" = true }], @sub(\"a b\")]"));
    // Keys that need quotes, and those that don't.
    expect_to_be_true(written_is("!version = 1\n\"mesh:Fox.1-a_b\" = 1\n\"a#0\" = 2\n\"\" = 3\n", "!version = 1\n\"\" = 3\n\"a#0\" = 2\nmesh:Fox.1-a_b = 1\n"));
    return true;
}

static u8 ytext_numbers(void) {
    const char* const numbers[][2] = {
        {"1.0", "1.0"}, {"1", "1"}, {"-0.0", "0.0"}, {"+5", "5"}, {".5", "0.5"}, {"5.", "5.0"}, {"0.1", "0.1"}, {"1e5", "100000.0"}, {"1E+300", "1e300"},
        {"1.5e-7", "1.5e-7"}, {"0.30000000000000004", "0.30000000000000004"}, {"9223372036854775807", "9223372036854775807"},
        {"-9223372036854775808", "-9223372036854775808"}, {"18446744073709551615", "18446744073709551615"}, {"5e-324", "4.94065645841247e-324"},
    };
    for (u32 i = 0; i < sizeof(numbers) / sizeof(numbers[0]); ++i) expect_to_be_true(value_is(numbers[i][0], numbers[i][1]));

    // Every f32 comes back exactly, with as few digits as it needs.
    YTEXT* text = ytext_create();
    YTEXT_TABLE* root = ytext_root(text);
    u32 bits = 1;
    for (u32 i = 0; i < 20000; ++i) {
        bits = bits * 1664525u + 1013904223u;
        f32 value;
        memcpy(&value, &bits, sizeof(value));
        if (value != value || value - value != 0.0f) continue;
        ytext_set_f32(text, root, "a", value);
        if ((f32)ytext_get_f64(root, "a", 0.0) != value) {
            PRINT_ERROR("%.9g wasn't kept.", value);
            return false;
        }
    }
    ytext_set_f32(text, root, "a", 0.1f);
    ytext_set_u64(text, root, "b", UINT64_MAX);
    ytext_set_f64(text, root, "c", -0.0);
    char* written = ytext_write(text, 0);
    expect_to_be_true(strcmp(written, "!version = 1\na = 0.1\nb = 18446744073709551615\nc = 0.0\n") == 0);
    yfree(written);
    expect_to_be_true(ytext_get_u64(root, "b", 0) == UINT64_MAX);
    expect_to_be_true(ytext_get_i64(root, "b", 7) == 7);
    ytext_destroy(text);
    return true;
}

static u8 ytext_mistakes(void) {
    const char* const wrong[] = {
        "",
        "a = 1",
        "!version = 2",
        "!version = 1 2",
        "!version = 1\na",
        "!version = 1\na = ",
        "!version = 1\na = word",
        "!version = 1\na = 1 b = 2",
        "!version = 1\na = 1\na = 2",
        "!version = 1\na = \"open",
        "!version = 1\na = \"\\x\"",
        "!version = 1\na = \"\\u00\"",
        "!version = 1\na = \"\\ud800\"",
        "!version = 1\na = \"\xff\"",
        "!version = 1\na = [1 2]",
        "!version = 1\na = [1",
        "!version = 1\na = { b }",
        "!version = 1\na = { b = 1",
        "!version = 1\na = @ext",
        "!version = 1\na = @ext(1",
        "!version = 1\na = 1.2.3",
        "!version = 1\na = 1e",
        "!version = 1\na = -",
        "!version = 1\na = 1e999",
        "!version = 1\na = 18446744073709551616",
        "!version = 1\na = -9223372036854775809",
        "!version = 1\n[a",
        "!version = 1\n[a]\nb = 1\n[a]\nb = 2",
        "!version = 1\n[a]\nb = 1\n[ext_resource]\n1 = 2",
        "!version = 1\n<<<<<<< HEAD\na = 1\n",
    };
    for (u32 i = 0; i < sizeof(wrong) / sizeof(wrong[0]); ++i) {
        YTEXT* text = parse(wrong[i]);
        if (text) PRINT_ERROR("This was read: %s", wrong[i]);
        expect_to_be_true(text == 0);
    }
    // Lists in lists don't use up the stack.
    char deep[4096] = "!version = 1\na = ";
    memset(deep + strlen(deep), '[', 3000);
    expect_to_be_true(parse(deep) == 0);

    // Any beginning of a file is read or refused, without reading behind its end.
    const char* whole = "!version = 1\na = { b = [1.5, \"x\\n\\u0041\"], c = @ext(\"q\") } # end\n[s k=\"v\"]\n\"z z\" = true\n";
    for (u64 length = 0; length <= strlen(whole); ++length) {
        char* part = yallocate(length ? length : 1, MEMORY_TAG_ARRAY);
        memcpy(part, whole, length);
        ytext_destroy(ytext_parse(part, length, "part", false));
        yfree(part);
    }
    // Names of references can be paths.
    YTEXT* paths = parse("!version = 1\na = [@entity(e5/7/3), @entity(\"e5/2\"), @entity(\"/2\"), @entity(\"a b\")]\n");
    char* written = paths ? ytext_write(paths, 0) : 0;
    expect_to_be_true(written && strcmp(written, "!version = 1\na = [@entity(e5/7/3), @entity(e5/2), @entity(\"/2\"), @entity(\"a b\")]\n") == 0);
    yfree(written);
    ytext_destroy(paths);
    expect_to_be_true(ytext_is("# old\n\n !version=1", 18));
    expect_to_be_false(ytext_is("#material file\nversion=0.1", 26));
    return true;
}

static u8 ytext_reading_and_changing(void) {
    YTEXT* text = parse("!version = 1\nid = \"6f1e2c4a-9b3d-4e7f-8a1c-2d5e6f7a8b9c\"\non = true\ncolor = [1, 0.5, 0, 1.0]\n"
                        "[entity id=\"e1\"]\nUnknownPlugin = { speed = 3 }\n[entity id=\"e2\"]\n");
    expect_to_be_true(text != 0);
    YTEXT_TABLE* root = ytext_root(text);
    f32 color[4] = {0};
    expect_to_be_true(ytext_get_f32s(root, "color", color, 4) && color[1] == 0.5f && color[3] == 1.0f);
    expect_to_be_false(ytext_get_f32s(root, "color", color, 3));
    expect_to_be_true(ytext_get_b8(root, "on", false));
    expect_to_be_true(ytext_get_i64(root, "on", 7) == 7);
    expect_to_be_true(ytext_get(0, "on") == 0);
    expect_to_be_true(asset_id_is_valid(ytext_get_id(root, "id")));
    expect_to_be_false(asset_id_is_valid(ytext_get_id(root, "on")));

    YTEXT_SECTION* second = ytext_section(text, "entity")->next;
    expect_to_be_true(strcmp(ytext_get_string(&second->attributes, "id", ""), "e2") == 0);
    ytext_section_remove(text, second);
    expect_to_be_true(ytext_section(text, "entity")->next == 0);
    ytext_set_string(text, &ytext_section_add(text, "entity")->attributes, "id", "e3");
    expect_to_be_true(ytext_remove(root, "color"));
    expect_to_be_false(ytext_remove(root, "color"));
    ytext_remove(root, "id");

    // The same asset gets one line, and [ext_resource] is written first.
    ASSET_ID fox, material;
    asset_id_from_string("1b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9", &fox);
    asset_id_from_string("7c8d9e0f-1a2b-4c3d-8e4f-5a6b7c8d9e0f", &material);
    YTEXT_TABLE* mesh = ytext_set_table(text, &ytext_section(text, "entity")->values, "Mesh");
    ytext_set_asset(text, mesh, "mesh", fox, "res://models/fox.glb");
    ytext_set_asset(text, mesh, "material", material, "res://materials/fur.y_material");
    ytext_set_asset(text, mesh, "again", fox, "res://moved/fox.glb");
    YTEXT_ASSET asset;
    expect_to_be_true(ytext_value_asset(text, ytext_get(mesh, "again"), &asset));
    expect_to_be_true(asset_id_equal(asset.id, fox) && strcmp(asset.path, "res://models/fox.glb") == 0);
    expect_to_be_false(ytext_value_asset(text, ytext_get(root, "on"), &asset));
    ytext_set_reference(text, root, "broken", "ext", "99");
    expect_to_be_false(ytext_value_asset(text, ytext_get(root, "broken"), &asset));
    ytext_remove(root, "broken");

    char* written = ytext_write(text, 0);
    const b8 ok = strcmp(written, "!version = 1\non = true\n\n[ext_resource]\n"
                                  "1 = { id = \"1b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9\", path = \"res://models/fox.glb\" }\n"
                                  "2 = { id = \"7c8d9e0f-1a2b-4c3d-8e4f-5a6b7c8d9e0f\", path = \"res://materials/fur.y_material\" }\n\n"
                                  "[entity id=\"e1\"]\nMesh = { again = @ext(1), material = @ext(2), mesh = @ext(1) }\nUnknownPlugin = { speed = 3 }\n\n"
                                  "[entity id=\"e3\"]\n") == 0;
    if (!ok) PRINT_ERROR("%s", written);
    yfree(written);
    ytext_destroy(text);
    expect_to_be_true(ok);
    return true;
}

static u8 ytext_files(void) {
    expect_to_be_true(vfs_mount("ytest", TEST_FOLDER, false));
    YTEXT* text = parse("!version = 1\na = 1\n[ext_resource]\n1 = { path = \"res://a.png\" }\n[sub_resource]\nx = 1\n[entity]\nb = 2\n");
    b8 changed = false;
    filesystem_remove("ytest://a/b.y_scene");
    expect_to_be_true(ytext_save(text, "ytest://a/b.y_scene", &changed) && changed);
    expect_to_be_true(ytext_save(text, "ytest://a/b.y_scene", &changed) && !changed);
    ytext_destroy(text);

    // Only the header. Saving that would lose the rest.
    text = ytext_load("ytest://a/b.y_scene", true);
    expect_to_be_true(text && ytext_section(text, "ext_resource") && ytext_section(text, "sub_resource") && !ytext_section(text, "entity"));
    expect_to_be_false(ytext_save(text, "ytest://a/b.y_scene", &changed));
    ytext_destroy(text);
    text = ytext_load("ytest://a/b.y_scene", false);
    expect_to_be_true(text && ytext_section(text, "entity"));
    ytext_destroy(text);
    expect_to_be_true(ytext_load("ytest://a/missing", false) == 0);
    vfs_unmount("ytest");
    return true;
}

void ytext_register_tests(void) {
    test_manager_register_test(ytext_one_form, "ytext: the same data is always written the same");
    test_manager_register_test(ytext_numbers, "ytext: numbers are exact and short");
    test_manager_register_test(ytext_mistakes, "ytext: mistakes are refused");
    test_manager_register_test(ytext_reading_and_changing, "ytext: reading, changing and assets");
    test_manager_register_test(ytext_files, "ytext: files");
}
