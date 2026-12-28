// Texts in the world: how letters are put into lines, and which pictures they come from. Without a GPU.

#include "text_model_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <data_structures/darray.h>
#include <io/vfs.h>
#include <math.h>
#include <resources/text_model.h>
#include <stdlib.h>
#include <string.h>
#include <systems/geometry_system.h>

typedef struct TEXT {
    GEOMETRY_CONFIG* parts;
    u32 part_count;
    u32 letter_count;
    Vector3 min, max;
} TEXT;

static b8 text_make(TEXT_MODEL_DESC desc, TEXT* text) {
    char name[TEXT_MODEL_NAME_MAX], font[VFS_PATH_MAX];
    *text = (TEXT){.min = {{{INFINITY, INFINITY, 0}}}, .max = {{{-INFINITY, -INFINITY, 0}}}};
    if (desc.size == 0.0f) desc.size = 1.0f;
    if (desc.line_height == 0.0f) desc.line_height = 1.25f;
    text_model_name_write(&desc, name);
    if (!text_model_name_is(name) || !text_model_load(name, &text->parts, font)) return false;
    text->part_count = (u32)darray_length(text->parts);
    for (u32 i = 0; i < text->part_count; ++i) {
        const GEOMETRY_CONFIG* part = &text->parts[i];
        text->letter_count += part->vertex_count / 4;
        text->min.x = fminf(text->min.x, part->min_extents.x);
        text->min.y = fminf(text->min.y, part->min_extents.y);
        text->max.x = fmaxf(text->max.x, part->max_extents.x);
        text->max.y = fmaxf(text->max.y, part->max_extents.y);
    }
    return true;
}

static void text_free(TEXT* text) {
    for (u32 i = 0; i < text->part_count; ++i) {
        yfree(text->parts[i].vertices);
        yfree(text->parts[i].indices);
    }
    darray_destroy(text->parts);
}

static f32 width_of(const TEXT* text) {
    return text->max.x - text->min.x;
}

static f32 height_of(const TEXT* text) {
    return text->max.y - text->min.y;
}

static u8 lines(void) {
    expect_to_be_true(vfs_mount("res", "assets", false));
    TEXT one, two, wrapped, spaces, longest;
    // Spaces have no letter. All letters of the font are equally wide: 0.6 of its size.
    expect_to_be_true(text_make((TEXT_MODEL_DESC){.text = "ab cd"}, &one));
    expect_should_be(1, one.part_count);
    expect_should_be(4, one.letter_count);
    expect_to_be_true(width_of(&one) > 2.7f && width_of(&one) < 3.4f);
    // Its middle is where the model is.
    expect_to_be_true(fabsf(one.min.x + one.max.x) < 0.1f && fabsf(one.min.y + one.max.y) < 0.7f);
    // A second line, by itself and because there is no room.
    expect_to_be_true(text_make((TEXT_MODEL_DESC){.text = "ab\ncd"}, &two));
    expect_to_be_true(fabsf(height_of(&two) - height_of(&one) - 1.25f) < 0.01f);
    expect_to_be_true(width_of(&two) < width_of(&one) * 0.6f);
    expect_to_be_true(text_make((TEXT_MODEL_DESC){.text = "ab cd", .width = 2.0f}, &wrapped));
    expect_to_be_true(fabsf(height_of(&wrapped) - height_of(&two)) < 0.001f && fabsf(width_of(&wrapped) - width_of(&two)) < 0.001f);
    // A word that is too long is cut, and nothing gets lost.
    expect_to_be_true(text_make((TEXT_MODEL_DESC){.text = "abcdefgh", .width = 2.0f}, &longest));
    expect_should_be(8, longest.letter_count);
    expect_to_be_true(width_of(&longest) < 2.4f && height_of(&longest) > 2.5f);
    // Nothing to see is no error.
    expect_to_be_true(text_make((TEXT_MODEL_DESC){.text = " \n "}, &spaces));
    expect_should_be(0, spaces.part_count);
    text_free(&one);
    text_free(&two);
    text_free(&wrapped);
    text_free(&longest);
    text_free(&spaces);
    vfs_unmount("res");
    return true;
}

static u8 alignment(void) {
    expect_to_be_true(vfs_mount("res", "assets", false));
    // Where the first line's letter is, above a longer one.
    f32 lefts[3];
    for (u32 i = 0; i < 3; ++i) {
        TEXT text;
        expect_to_be_true(text_make((TEXT_MODEL_DESC){.text = "a\nabcde", .alignment = (E_TEXT_ALIGNMENT)i}, &text));
        lefts[i] = ((const Vertex3D*)text.parts[0].vertices)[0].position.x;
        text_free(&text);
    }
    expect_to_be_true(fabsf(lefts[1] - lefts[0] - 1.2f) < 0.01f && fabsf(lefts[2] - lefts[1] - 1.2f) < 0.01f);
    vfs_unmount("res");
    return true;
}

static u8 characters(void) {
    expect_to_be_true(vfs_mount("res", "assets", false));
    TEXT text;
    // Letters of three pictures: a, a with an accent, and an arrow. What the font doesn't have, and broken UTF-8, is a question mark.
    expect_to_be_true(text_make((TEXT_MODEL_DESC){.text = "a\xC3\xA4\xE2\x86\x90:\xF0\x9F\x98\x80\xFF"}, &text));
    expect_should_be(3, text.part_count);
    expect_should_be(6, text.letter_count);
    for (u32 i = 0; i < text.part_count; ++i) {
        for (u32 k = 0; k < i; ++k) expect_to_be_true(strcmp(text.parts[i].material_name, text.parts[k].material_name) != 0);
        expect_to_be_true(text_model_material_name_is(text.parts[i].material_name));
    }
    text_free(&text);

    // The picture is made by its name alone. Black, with letters only in its alpha.
    u32 width, height;
    u8* pixels = text_model_picture_draw("builtin.text_picture:0:" TEXT_MODEL_NO_FONT, &width, &height);
    expect_to_be_true(pixels && width == 512 && height >= 64);
    u32 inside = 0, colored = 0;
    for (u64 i = 0; i < (u64)width * height; ++i) {
        inside += pixels[i * 4 + 3] > 128;
        colored += pixels[i * 4] || pixels[i * 4 + 1] || pixels[i * 4 + 2];
    }
    expect_to_be_true(inside > 5000 && colored == 0);
    free(pixels);
    // A font that isn't there.
    expect_to_be_false(text_make((TEXT_MODEL_DESC){.text = "a", .font = {9, 9}}, &text));
    vfs_unmount("res");
    return true;
}

void text_model_register_tests(void) {
    test_manager_register_test(lines, "Text in the world: lines, by themselves and where there is no more room");
    test_manager_register_test(alignment, "Text in the world: left, middle and right");
    test_manager_register_test(characters, "Text in the world: other characters, and the pictures of the letters");
}
