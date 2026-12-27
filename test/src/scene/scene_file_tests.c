// Scenes in files (scene/scene_file.h). They run with the engine, and in the small programs of `zig build test-scene`.

#include "scene_file_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <io/filesystem.h>
#include <math.h>
#include <memory/yheap.h>
#include <stdint.h>
#include <scene/scene_file.h>
#include <stdio.h>
#include <string.h>

#define NONE ENTITY_HANDLE_INVALID
#define HEAD "!version = 1\nid = \"9b2a4c10-7e31-4f8a-9c12-3d4e5f607182\"\n"

// ---- A component with every type ----

typedef enum TEAM { TEAM_NONE, TEAM_RED = 5, TEAM_BLUE = -2 } TEAM;
typedef struct PART {
    f32 weight;
    u32 hidden;
    ENTITY_HANDLE owner;
} PART;
typedef struct EVERYTHING {
    b8 on;
    i32 i32_value;
    u32 u32_value;
    i64 i64_value;
    u64 u64_value;
    f32 f32_value;
    f64 f64_value;
    Vector2 vec2;
    Vector4 vec4;
    Color color;
    char title[12];
    yname tag;
    ASSET_ID asset;
    ENTITY_HANDLE target;
    TEAM team;
    u8 bits;
    PART part;
    f32 wheels[3];
    PART parts[2];
    YLIST(ENTITY_HANDLE, 4) friends;
    YLIST(PART, 3) bag;
    u32 not_saved;
    u32 not_in_table;
} EVERYTHING;

static const YENUM_VALUE teams[] = {YENUM("none", TEAM_NONE), YENUM("red", TEAM_RED, .old_name = "crimson"), YENUM("blue", TEAM_BLUE)};
static const YENUM_VALUE bits[] = {YENUM("low", 3), YENUM("one", 1), YENUM("high", 128)};
#define PART_DEFAULT ((PART){.weight = 1.5f})
#define EVERYTHING_DEFAULT ((EVERYTHING){.i32_value = 4, .title = "none", .part = {.weight = 9}, .wheels = {1, 2, 3}, .parts = {{.weight = 7}, {.weight = 8}}, .not_in_table = 11})
YPROPERTY_STRUCT(PART, PART_DEFAULT, YPROPERTY_F32(PART, weight, YPROP_ALL), YPROPERTY_U32(PART, hidden, YPROP_INSPECT), YPROPERTY_ENTITY_HANDLE(PART, owner, YPROP_ALL));
YPROPERTY_STRUCT(EVERYTHING, EVERYTHING_DEFAULT,
    YPROPERTY_BOOL(EVERYTHING, on, YPROP_ALL),
    YPROPERTY_I32(EVERYTHING, i32_value, YPROP_ALL, .old_name = "number"),
    YPROPERTY_U32(EVERYTHING, u32_value, YPROP_ALL),
    YPROPERTY_I64(EVERYTHING, i64_value, YPROP_ALL),
    YPROPERTY_U64(EVERYTHING, u64_value, YPROP_ALL),
    YPROPERTY_F32(EVERYTHING, f32_value, YPROP_ALL),
    YPROPERTY_F64(EVERYTHING, f64_value, YPROP_ALL),
    YPROPERTY_VEC2(EVERYTHING, vec2, YPROP_ALL),
    YPROPERTY_VEC4(EVERYTHING, vec4, YPROP_ALL),
    YPROPERTY_COLOR(EVERYTHING, color, YPROP_ALL),
    YPROPERTY_STRING(EVERYTHING, title, YPROP_ALL),
    YPROPERTY_YNAME(EVERYTHING, tag, YPROP_ALL),
    YPROPERTY_ASSET_ID(EVERYTHING, asset, YPROP_ALL),
    YPROPERTY_ENTITY_HANDLE(EVERYTHING, target, YPROP_ALL),
    YPROPERTY_ENUM(EVERYTHING, team, teams, YPROP_ALL),
    YPROPERTY_FLAGS(EVERYTHING, bits, bits, YPROP_ALL),
    YPROPERTY_NESTED(EVERYTHING, part, PART, YPROP_ALL),
    YPROPERTY_ARRAY(EVERYTHING, wheels, YPROPERTY_F32(EVERYTHING, wheels[0], 0), YPROP_ALL),
    YPROPERTY_ARRAY(EVERYTHING, parts, YPROPERTY_NESTED(EVERYTHING, parts[0], PART, 0), YPROP_ALL),
    YPROPERTY_LIST(EVERYTHING, friends, YPROPERTY_ENTITY_HANDLE(EVERYTHING, friends.items[0], 0), YPROP_ALL),
    YPROPERTY_LIST(EVERYTHING, bag, YPROPERTY_NESTED(EVERYTHING, bag.items[0], PART, 0), YPROP_ALL),
    YPROPERTY_U32(EVERYTHING, not_saved, YPROP_INSPECT));

typedef struct FORGOTTEN {
    u32 value;
} FORGOTTEN;

static COMPONENT_ID everything_register(SCENE_TREE* tree) {
    return yworld_component_register(tree->world, &COMPONENT_DESC_OF(EVERYTHING, .old_name = "Anything", .properties = YSTRUCT_OF(EVERYTHING)));
}

// ---- Tools ----

static ENTITY_HANDLE read_text(SCENE_TREE* tree, const char* text, ENTITY_HANDLE parent) {
    return scene_file_read(tree, text, strlen(text), "test", parent);
}

// Whether the scene is saved as this text. Shows it if not.
static b8 is_written_as(SCENE_TREE* tree, ENTITY_HANDLE root, const char* expected) {
    u64 length = 0;
    char* text = scene_file_write(tree, root, &length);
    const b8 ok = text && length == strlen(expected) && memcmp(text, expected, length) == 0;
    if (!ok) printf("expected:\n%s\nwritten:\n%s\n", expected, text ? text : "nothing");
    if (text) yfree(text);
    return ok;
}

static ENTITY_HANDLE nth(const SCENE_TREE* tree, ENTITY_HANDLE root, u32 index) {
    ENTITY_HANDLE entity = root;
    for (u32 i = 0; i < index; ++i) entity = scene_tree_next(tree, root, entity);
    return entity;
}

static b8 same(ENTITY_HANDLE a, ENTITY_HANDLE b) {
    return entity_handle_equals(a, b);
}

static b8 contains(const char* text, const char* part) {
    return text && strstr(text, part) != 0;
}

// ---- Tests ----

static u8 roundtrip(void) {
    expect_to_be_true(yname_system_init());  // Unless it runs already.
    static const char* text = HEAD
        "\n[ext_resource]\n"
        "3 = { id = \"1b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9\", path = \"res://models/house.glb\" }\n"
        "7 = { id = \"7c8d9e0f-1a2b-4c3d-8e4f-5a6b7c8d9e0f\", path = \"res://materials/brick.y_material\" }\n"
        "\n[entity id=\"e101\" name=\"House\"]\n"
        "MeshInstance = { material_override = @ext(7), mesh = @ext(3) }\n"
        "Transform = { position = [0.0, 1.0, 0.0], rotation = [0.0, 0.38268343, 0.0, 0.9238795] }\n"
        "\n[entity id=\"5\" name=\"Second first\" parent=\"e101\"]\n"
        "\n[entity id=\"4\" parent=\"5\"]\n"
        "Tag = true\n"
        "Transform = {}\n"
        "\n[entity id=\"e102\" name=\"\" parent=\"e101\"]\n"
        "Camera = { fov_degrees = 60.0, is_active = false }\n"
        "PointLight = { color = [1.0, 0.9, 0.7, 1.0], range = 12.0 }\n";
    SCENE_TREE* tree = scene_tree_create(0);
    const COMPONENT_ID tag = yworld_component_register(tree->world, &COMPONENT_DESC_TAG(Tag));
    const COMPONENT_ID sparse = yworld_component_register(tree->world, &COMPONENT_DESC_SPARSE_TAG(Sparse));
    const ENTITY_HANDLE root = read_text(tree, text, NONE);
    expect_to_be_true(yworld_is_alive(tree->world, root));
    const ENTITY_HANDLE second = nth(tree, root, 1), third = nth(tree, root, 2), last = nth(tree, root, 3);
    expect_to_be_true(strcmp(yname_string(((NAME_COMP*)yworld_get(tree->world, second, tree->name))->name), "Second first") == 0);
    expect_to_be_true(yworld_has(tree->world, third, tag) && !yworld_has(tree->world, third, tree->name) && !yworld_has(tree->world, last, tree->transform));
    expect_to_be_true(same(((HIERARCHY_COMP*)yworld_get(tree->world, third, tree->hierarchy))->parent, second));
    expect_to_be_false(entity_handle_is_valid(nth(tree, root, 4)));
    const TRANSFORM_COMP* place = yworld_get(tree->world, third, tree->transform);
    expect_to_be_true(place->rotation.w == 1.0f && place->scale.x == 1.0f);
    expect_float_to_be(0.35f, ((POINT_LIGHT_COMP*)yworld_get(tree->world, last, tree->point_light))->falloff_linear);
    scene_tree_update(tree);
    expect_float_to_be(1.0f, ((WORLD_TRANSFORM_COMP*)yworld_get(tree->world, third, tree->world_transform))->matrix.data[13]);
    expect_to_be_true(is_written_as(tree, root, text));
    // Sparse tags aren't saved.
    yworld_add(tree->world, root, sparse, 0);
    expect_to_be_true(is_written_as(tree, root, text));

    // Another order of the children, an asset less and a new one: only the lines about them change.
    scene_tree_parent_set(tree, second, root);
    yworld_property_set(tree->world, root, tree->mesh_instance, yname_hash("mesh"), &(ASSET_ID){0x11, 0x22});
    char* changed = scene_file_write(tree, root, 0);
    expect_to_be_true(contains(changed, "\n7 = {") && contains(changed, "\n8 = { id = \"00000000-0000-0022-0000-000000000011\" }") && !contains(changed, "\n3 = {"));
    expect_to_be_true(strstr(changed, "id=\"e102\"") < strstr(changed, "id=\"5\"") && contains(changed, "mesh = @ext(8)"));
    yfree(changed);
    // The numbers stay, also when what was between them is gone.
    yworld_property_reset(tree->world, root, tree->mesh_instance, yname_hash("material_override"));
    changed = scene_file_write(tree, root, 0);
    expect_to_be_true(contains(changed, "\n8 = {") && !contains(changed, "\n7 = {"));
    yfree(changed);
    scene_tree_destroy(tree);
    return true;
}

static u8 every_type(void) {
    expect_to_be_true(yname_system_init());  // Unless it runs already.
    static const char* text = HEAD
        "\n[ext_resource]\n1 = { id = \"1b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9\", path = \"res://x.glb\" }\n"
        "\n[entity id=\"a\"]\n"
        "EVERYTHING = { asset = @ext(1), bag = [{}, { owner = @entity(b), weight = 2.0 }], bits = [\"low\", \"high\", 64], color = [0.1, 0.2, 0.3, 1.0], "
        "f32_value = 0.1, f64_value = 0.1, friends = [@entity(b), \"\", @entity(a)], i32_value = -2147483648, i64_value = -9223372036854775808, on = true, "
        "part = { owner = @entity(a) }, parts = [{ weight = 7.0 }, {}], tag = \"wood\", target = @entity(b), team = \"blue\", title = \"\\\"\xC3\xA4\\n\", "
        "u32_value = 4294967295, u64_value = 18446744073709551615, vec2 = [1e-10, -2.0], vec4 = [1.0, 2.0, 3.0, 4.0], wheels = [1.0, 0.0, 3.0] }\n"
        "\n[entity id=\"b\" parent=\"a\"]\n"
        "EVERYTHING = { target = @entity(a), team = 77 }\n";
    SCENE_TREE* tree = scene_tree_create(0);
    const COMPONENT_ID everything = everything_register(tree);
    const ENTITY_HANDLE a = read_text(tree, text, NONE), b = nth(tree, a, 1);
    const EVERYTHING* value = yworld_get(tree->world, a, everything);
    expect_to_be_true(value->i32_value == INT32_MIN && value->u32_value == UINT32_MAX && value->i64_value == INT64_MIN && value->u64_value == UINT64_MAX);
    expect_to_be_true(value->f32_value == 0.1f && value->f64_value == 0.1 && value->vec4.w == 4 && value->on && value->bits == (3 | 128 | 64) && value->team == TEAM_BLUE);
    expect_to_be_true(strcmp(value->title, "\"\xC3\xA4\n") == 0 && value->tag == yname_hash("wood") && value->not_in_table == 11);
    expect_to_be_true(same(value->target, b) && same(value->part.owner, a) && value->part.weight == 9 && value->wheels[1] == 0);
    expect_to_be_true(value->friends.count == 3 && same(value->friends.items[0], b) && !entity_handle_is_valid(value->friends.items[1]) && same(value->friends.items[2], a));
    expect_to_be_true(value->bag.count == 2 && value->bag.items[0].weight == 1.5f && same(value->bag.items[1].owner, b) && value->parts[1].weight == 1.5f);
    expect_to_be_true(is_written_as(tree, a, text));

    // An entity that is gone, whose place another one of the scene has now.
    const ENTITY_HANDLE gone = yworld_spawn(tree->world, 0, 0);
    yworld_property_set(tree->world, b, everything, yname_hash("target"), &gone);
    yworld_despawn(tree->world, gone);
    const ENTITY_HANDLE next = yworld_spawn(tree->world, 0, 0);
    scene_tree_parent_set(tree, next, a);
    char* reused = scene_file_write(tree, a, 0);
    expect_to_be_true(next.index == gone.index && contains(reused, "\nEVERYTHING = { team = 77 }\n"));
    yfree(reused);
    yworld_despawn(tree->world, next);

    // What isn't saved, and entities that are gone or elsewhere.
    const ENTITY_HANDLE outside = yworld_spawn(tree->world, 0, 0);
    EVERYTHING other = EVERYTHING_DEFAULT;
    other.not_saved = other.not_in_table = other.part.hidden = 99;
    other.target = outside;
    other.friends.count = 1;
    other.friends.items[0] = outside;
    yworld_add(tree->world, b, everything, &other);
    char* written = scene_file_write(tree, a, 0);
    expect_to_be_true(contains(written, "\nEVERYTHING = { friends = [\"\"] }\n"));
    yfree(written);
    scene_tree_destroy(tree);
    return true;
}

// Texts that aren't as the engine writes them.
static u8 other_forms(void) {
    SCENE_TREE* tree = scene_tree_create(0);
    const COMPONENT_ID everything = everything_register(tree);
    // Old names. With both, the new one counts.
    const ENTITY_HANDLE a = read_text(tree, "!version = 1\n[entity id=\"player\"]\nAnything = { number = 7, team = \"crimson\", f32_value = 2, target = @entity(friend) }\n"
        "[entity id=\"friend\" parent=\"player\"]\nAnything = { number = 1 }\nEVERYTHING = { number = 2, i32_value = 3 }\n", NONE);
    const EVERYTHING* value = yworld_get(tree->world, a, everything);
    expect_to_be_true(value->i32_value == 7 && value->team == TEAM_RED && value->f32_value == 2.0f && same(value->target, nth(tree, a, 1)));
    expect_should_be(3, ((EVERYTHING*)yworld_get(tree->world, value->target, everything))->i32_value);
    char* written = scene_file_write(tree, a, 0);
    expect_to_be_true(contains(written, "i32_value = 7") && !contains(written, "number") && !contains(written, "Anything") && !contains(written, "crimson"));
    // The file has an ID now, and keeps it.
    const ASSET_ID id = scene_file_id_get(tree, a);
    expect_to_be_true(asset_id_is_valid(id) && is_written_as(tree, a, written));
    yfree(written);
    expect_to_be_true(scene_file_id_set(tree, a, ASSET_ID_NONE));
    written = scene_file_write(tree, a, 0);
    expect_to_be_true(asset_id_is_valid(scene_file_id_get(tree, a)) && !asset_id_equal(scene_file_id_get(tree, a), id));
    yfree(written);

    // Parents after their children, missing ones, circles, more than one root, and IDs that are there twice or not at all.
    const ENTITY_HANDLE b = read_text(tree, "!version = 1\n[entity id=\"1\" parent=\"2\"]\n[entity id=\"2\"]\n[entity id=\"3\" parent=\"99\"]\n"
        "[entity id=\"4\" parent=\"5\"]\n[entity id=\"5\" parent=\"4\"]\n[entity id=\"6\"]\n[entity id=\"2\" parent=\"1\"]\n[entity parent=\"6\"]\n", NONE);
    u32 count = 0;
    for (ENTITY_HANDLE entity = b; entity_handle_is_valid(entity); entity = scene_tree_next(tree, b, entity)) ++count;
    expect_should_be(8, count);
    written = scene_file_write(tree, b, 0);
    expect_to_be_true(contains(written, "\n[entity id=\"2\"]\n") && contains(written, "[entity id=\"1\" parent=\"2\"]") && contains(written, "[entity id=\"3\" parent=\"2\"]"));
    SCENE_TREE* other = scene_tree_create(0);
    expect_to_be_true(is_written_as(other, read_text(other, written, NONE), written));
    scene_tree_destroy(other);
    yfree(written);

    // Too much for a text and a list.
    const ENTITY_HANDLE c = read_text(tree, "!version = 1\n[entity id=\"1\"]\nEVERYTHING = { title = \"12345678901234567890\", wheels = [5, 6], bag = [{}, {}, {}, {}, {}] }\n", NONE);
    value = yworld_get(tree->world, c, everything);
    expect_to_be_true(strcmp(value->title, "12345678901") == 0 && value->wheels[0] == 5 && value->wheels[2] == 3 && value->bag.count == 3);
    scene_tree_destroy(tree);
    return true;
}

static u8 unknown_stays(void) {
    static const char* text = HEAD
        "weather = \"rain\"\n"
        "\n[ext_resource]\n"
        "2 = { id = \"1b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9\", path = \"res://a.glb\" }\n"
        "4 = { id = \"2b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9\", path = \"res://b.png\" }\n"
        "5 = { id = \"3b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9\", path = \"res://c.png\" }\n"
        "\n[sub_resource]\nx = { picture = @ext(5) }\n"
        "\n[plugin mode=\"fast\"]\nlist = [1, 2]\n"
        "\n[entity id=\"1\" layer=3]\n"
        "EVERYTHING = { bits = [\"nothing\"], i32_value = \"many\", part = { color = [@ext(4)], weight = 3.0 }, vec2 = [1.0, 2.0, 3.0] }\n"
        "Hierarchy = 5\n"
        "Water = { depth = 3.5, shore = { map = @ext(4) }, waves = [@ext(4), @sub(x), @entity(2)] }\n"
        "\n[entity id=\"2\" parent=\"1\"]\n"
        "Transform = { shear = [1, 2], speed = 1 }\n"
        "Wet = true\n";
    SCENE_TREE* tree = scene_tree_create(0);
    const COMPONENT_ID everything = everything_register(tree);
    const ENTITY_HANDLE root = read_text(tree, text, NONE), child = nth(tree, root, 1);
    // Line 2 isn't used by anything.
    char expected[2048];
    const char* line = strstr(text, "2 = {");
    snprintf(expected, sizeof(expected), "%.*s%s", (int)(line - text), text, strchr(line, '\n') + 1);
    expect_to_be_true(is_written_as(tree, root, expected) && is_written_as(tree, root, expected));
    const EVERYTHING* value = yworld_get(tree->world, root, everything);
    expect_to_be_true(value->i32_value == 4 && value->bits == 0 && value->part.weight == 3.0f);

    // A new value replaces what wasn't understood. Fields go with their component, but not other unknown ones.
    yworld_property_set(tree->world, root, everything, yname_hash("i32_value"), &(i32){8});
    yworld_remove(tree->world, child, tree->transform);
    char* written = scene_file_write(tree, root, 0);
    expect_to_be_true(contains(written, "i32_value = 8") && !contains(written, "shear") && contains(written, "Wet = true") && contains(written, "color = [@ext(4)]"));
    yfree(written);
    yworld_remove(tree->world, root, everything);
    written = scene_file_write(tree, root, 0);
    expect_to_be_true(!contains(written, "EVERYTHING") && contains(written, "waves"));
    yfree(written);

    // In another scene, the assets get that one's numbers.
    const ENTITY_HANDLE other = yworld_spawn(tree->world, 0, 0);
    scene_tree_parent_set(tree, root, other);
    written = scene_file_write(tree, other, 0);
    expect_to_be_true(contains(written, "\n1 = { id = \"2b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9\", path = \"res://b.png\" }\n") && contains(written, "map = @ext(1)"));
    // And the entities other IDs, also where only the plugin knows about them.
    char waves[96], wet[96];
    const char* id = strstr(written, "@entity(") + 8;
    snprintf(waves, sizeof(waves), "waves = [@ext(1), @sub(x), @entity(%.8s)]", id);
    snprintf(wet, sizeof(wet), "[entity id=\"%.8s\" parent=", id);
    expect_to_be_true(contains(written, waves) && contains(written, wet));
    yfree(written);

    // The plugin is loaded, and the entity got the component: that one counts.
    yworld_component_register(tree->world, &(COMPONENT_DESC){.name = "Wet"});
    yworld_component_register(tree->world, &(COMPONENT_DESC){.name = "Water", .size = sizeof(PART), .alignment = _Alignof(PART), .properties = YSTRUCT_OF(PART)});
    written = scene_file_write(tree, other, 0);
    expect_to_be_true(contains(written, "shore") && contains(written, "Wet"));
    yfree(written);
    yworld_add(tree->world, root, yworld_component_find(tree->world, yname_hash("Water")), 0);
    written = scene_file_write(tree, other, 0);
    expect_to_be_true(contains(written, "Water = {}") && !contains(written, "shore"));
    yfree(written);
    scene_tree_destroy(tree);
    return true;
}

static u8 scenes_in_scenes(void) {
    expect_to_be_true(yname_system_init());  // Unless it runs already.
    static const char* wheel = HEAD "\n[entity id=\"1\" name=\"wheel\"]\nEVERYTHING = { target = @entity(2) }\n\n[entity id=\"2\" name=\"tyre\" parent=\"1\"]\n";
    SCENE_TREE* tree = scene_tree_create(0);
    const COMPONENT_ID everything = everything_register(tree);
    const ENTITY_HANDLE car = yworld_spawn(tree->world, &(COMPONENT_VALUE){tree->transform, 0}, 1);
    ENTITY_HANDLE wheels[3];
    for (u32 i = 0; i < 3; ++i) {
        wheels[i] = read_text(tree, wheel, car);
        expect_to_be_true(same(((HIERARCHY_COMP*)yworld_get(tree->world, wheels[i], tree->hierarchy))->parent, car));
        expect_to_be_true(same(((EVERYTHING*)yworld_get(tree->world, wheels[i], everything))->target, nth(tree, wheels[i], 1)));
    }
    // Each entity has its own ID in the car's file, the same ones each time. The wheels' own file doesn't change.
    char* written = scene_file_write(tree, car, 0);
    expect_to_be_true(written && is_written_as(tree, car, written));
    for (u32 i = 0; i < 3; ++i) expect_to_be_true(is_written_as(tree, wheels[i], wheel));
    SCENE_TREE* other = scene_tree_create(0);
    const COMPONENT_ID there = everything_register(other);
    const ENTITY_HANDLE copy = read_text(other, written, NONE);
    for (u32 i = 0; i < 3; ++i) {
        const ENTITY_HANDLE copied_wheel = nth(other, copy, 1 + i * 2);
        expect_to_be_true(same(((EVERYTHING*)yworld_get(other->world, copied_wheel, there))->target, nth(other, copy, 2 + i * 2)));
    }
    expect_to_be_true(is_written_as(other, copy, written));
    scene_tree_destroy(other);
    // Without the second wheel, the third one keeps its IDs.
    char* less;
    yworld_despawn(tree->world, wheels[1]);
    less = scene_file_write(tree, car, 0);
    expect_to_be_true(less && strlen(less) < strlen(written));
    const char* last = strrchr(written, '[');
    expect_to_be_true(strcmp(strrchr(less, '['), last) == 0);
    yfree(less);
    yfree(written);
    // A new part gets an ID that stays.
    scene_tree_parent_set(tree, yworld_spawn(tree->world, 0, 0), wheels[2]);
    written = scene_file_write(tree, wheels[2], 0);
    expect_to_be_true(written && strncmp(written, wheel, strlen(wheel)) == 0 && is_written_as(tree, wheels[2], written));
    yfree(written);
    scene_tree_destroy(tree);
    return true;
}

static u8 refusing(void) {
    static const char* text = HEAD "\n[entity id=\"1\"]\n";
    SCENE_TREE* tree = scene_tree_create(0);
    const COMPONENT_ID forgotten = yworld_component_register(tree->world, &COMPONENT_DESC_OF(FORGOTTEN));
    YWORLD_STATS stats;
    expect_to_be_false(entity_handle_is_valid(read_text(tree, "!version = 1\n[entity id=\"1\"]\nTransform = {\n", NONE)));
    expect_to_be_false(entity_handle_is_valid(read_text(tree, "!version = 1\n[material]\na = 1\n", NONE)));
    expect_to_be_false(entity_handle_is_valid(scene_file_load(tree, "ytest://not/there.y_scene", NONE)));
    const ENTITY_HANDLE gone = yworld_spawn(tree->world, 0, 0);
    yworld_despawn(tree->world, gone);
    expect_to_be_false(entity_handle_is_valid(read_text(tree, text, gone)));
    expect_to_be_true(scene_file_write(tree, gone, 0) == 0 && !scene_file_id_set(tree, gone, ASSET_ID_NONE));
    const ENTITY_HANDLE root = read_text(tree, text, NONE);
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){0});
    expect_to_be_false(entity_handle_is_valid(read_text(tree, text, NONE)));
    expect_to_be_true(scene_file_write(tree, root, 0) == 0);
    yquery_end(&query);
    yworld_stats(tree->world, &stats);
    expect_should_be(1, stats.entity_count);
    // Only a warning.
    yworld_add(tree->world, root, forgotten, &(FORGOTTEN){5});
    expect_to_be_true(is_written_as(tree, root, text));
    scene_tree_destroy(tree);
    return true;
}

// Each allocation of the world fails once.
typedef struct LIMITED_MEMORY {
    u32 blocks;
    i32 left;
} LIMITED_MEMORY;

static void* limited_allocate(void* context, u64 size, u64 alignment, u8 tag) {
    LIMITED_MEMORY* memory = context;
    if (memory->left == 0) return 0;
    --memory->left;
    ++memory->blocks;
    return yallocate_aligned(size, (u16)alignment, (E_MEMORY_TAG)tag);
}

static void limited_free(void* context, void* block, u64 size) {
    (void)size;
    --((LIMITED_MEMORY*)context)->blocks;
    yfree(block);
}

static u8 out_of_memory(void) {
    static const char* text = HEAD "\n[entity id=\"1\"]\nTransform = {}\nWater = { depth = 1 }\n\n[entity id=\"2\" parent=\"1\"]\nCamera = { x = 1 }\n\n[entity id=\"3\" parent=\"2\"]\n";
    static const ALLOCATOR_VTABLE vtable = {.allocate = limited_allocate, .free = limited_free};
    u32 failed = 0;
    b8 is_finished = false;
    for (i32 allowed = 0; !is_finished; ++allowed) {
        expect_to_be_true(allowed < 1000);
        LIMITED_MEMORY memory = {.left = -1};
        SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.allocator = {.vtable = &vtable, .context = &memory}});
        const ENTITY_HANDLE parent = yworld_spawn(tree->world, 0, 0);
        memory.left = allowed;
        ENTITY_HANDLE root = read_text(tree, text, parent);
        char* written = entity_handle_is_valid(root) ? scene_file_write(tree, root, 0) : 0;
        is_finished = written != 0;
        failed += !is_finished;
        memory.left = -1;
        YWORLD_STATS stats;
        yworld_stats(tree->world, &stats);
        expect_should_be(entity_handle_is_valid(root) ? 4 : 1, stats.entity_count);
        if (written) yfree(written);
        if (!entity_handle_is_valid(root)) root = read_text(tree, text, parent);
        expect_to_be_true(is_written_as(tree, root, text));
        scene_tree_destroy(tree);
        expect_should_be(0, memory.blocks);
    }
    expect_to_be_true(failed > 3);
    return true;
}

// A level in a heap of its own goes with the heap, without looking at its entities.
static u8 level_heap(void) {
    static const char* text = HEAD "\n[entity id=\"1\"]\nWater = { depth = 1 }\n\n[entity id=\"2\" parent=\"1\"]\n";
    YHEAP heap;
    YHEAP_STATS stats;
    const u64 before = ymemory_get_tag_usage(MEMORY_TAG_SCENE) + ymemory_get_tag_usage(MEMORY_TAG_RESOURCE);
    expect_to_be_true(yheap_create(&(YHEAP_CONFIG){.name = "level", .initial_size = MEBIBYTES(2)}, &heap));
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.allocator = allocator_yheap(&heap, 0)});
    const ENTITY_HANDLE root = read_text(tree, text, NONE);
    expect_to_be_true(is_written_as(tree, root, text));
    scene_tree_update(tree);
    // Running it takes nothing more.
    yheap_lock(&heap, true);
    for (u32 i = 0; i < 10; ++i) scene_tree_update(tree);
    yheap_lock(&heap, false);
    yheap_stats(&heap, &stats);
    expect_to_be_true(stats.used > 0);
    yheap_destroy(&heap);
    expect_to_be_true(ymemory_get_tag_usage(MEMORY_TAG_SCENE) + ymemory_get_tag_usage(MEMORY_TAG_RESOURCE) == before);
    return true;
}

static u8 files(void) {
    expect_to_be_true(yname_system_init());  // Unless it runs already.
    char path[64];  // Several programs run these tests at once.
    snprintf(path, sizeof(path), ".zig-cache/scene-%016llx.y_scene", (unsigned long long)asset_id_generate().lo);
    SCENE_TREE* tree = scene_tree_create(0);
    const ENTITY_HANDLE root = yworld_spawn(tree->world, &(COMPONENT_VALUE){tree->transform, 0}, 1);
    b8 changed = false;
    expect_to_be_true(scene_file_save(tree, root, path, &changed) && changed);
    expect_to_be_true(scene_file_save(tree, root, path, &changed) && !changed);
    const ENTITY_HANDLE copy = scene_file_load(tree, path, root);
    filesystem_remove(path);
    expect_to_be_true(asset_id_equal(scene_file_id_get(tree, copy), scene_file_id_get(tree, root)) && yworld_has(tree->world, copy, tree->transform));

    // The testbed's scenes, one of them with Sponza.
    static const char* const scenes[] = {"assets/scenes/tests/test_scene.y_scene", "assets/scenes/tests/box_scene.y_scene", "assets/scenes/tests/character_scene.y_scene"};
    for (u32 i = 0; i < 3; ++i) {
        u64 length = 0;
        char* text = filesystem_read_file(scenes[i], &length);
        expect_to_be_true(text != 0);
        char* with_end = yallocate_aligned(length + 1, 8, MEMORY_TAG_STRING);
        memcpy(with_end, text, length);
        with_end[length] = 0;
        const ENTITY_HANDLE scene = scene_file_load(tree, scenes[i], NONE);
        expect_to_be_true(is_written_as(tree, scene, with_end));
        yfree(text);
        yfree(with_end);
    }
    scene_tree_destroy(tree);
    return true;
}

// More entities than fit into the first tables, all with parents and assets.
static u8 many(void) {
    SCENE_TREE* tree = scene_tree_create(0);
    const ENTITY_HANDLE root = yworld_spawn(tree->world, 0, 0);
    ENTITY_HANDLE above = root;
    for (u32 i = 0; i < 3000; ++i) {
        TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
        place.position.x = (f32)i * 0.37f;
        const ENTITY_HANDLE entity = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, &place}, {tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = {i % 700 + 1, 9}}}}, 2);
        scene_tree_parent_set(tree, entity, i % 50 ? above : root);
        if (i % 3 == 0) above = entity;
    }
    char* written = scene_file_write(tree, root, 0);
    SCENE_TREE* other = scene_tree_create(0);
    const ENTITY_HANDLE copy = read_text(other, written, NONE);
    expect_to_be_true(contains(written, "\n700 = {") && !contains(written, "\n701 = {") && is_written_as(other, copy, written));
    for (ENTITY_HANDLE a = scene_tree_next(tree, root, root), b = scene_tree_next(other, copy, copy); entity_handle_is_valid(a) || entity_handle_is_valid(b);
         a = scene_tree_next(tree, root, a), b = scene_tree_next(other, copy, b)) {
        const TRANSFORM_COMP *x = yworld_get(tree->world, a, tree->transform), *y = yworld_get(other->world, b, other->transform);
        expect_to_be_true(x && y && x->position.x == y->position.x);
    }
    yfree(written);
    scene_tree_destroy(other);
    scene_tree_destroy(tree);
    return true;
}

void scene_file_register_tests(void) {
    test_manager_register_test(roundtrip, "Scene files: saving what was loaded gives the same bytes");
    test_manager_register_test(every_type, "Scene files: every type of property");
    test_manager_register_test(other_forms, "Scene files: old names, and files with mistakes");
    test_manager_register_test(unknown_stays, "Scene files: what isn't understood stays");
    test_manager_register_test(scenes_in_scenes, "Scene files: a scene several times in another one");
    test_manager_register_test(refusing, "Scene files: what isn't possible");
    test_manager_register_test(out_of_memory, "Scene files: every allocation fails once");
    test_manager_register_test(level_heap, "Scene files: a level in its own heap");
    test_manager_register_test(files, "Scene files: files, and the testbed's scenes");
    test_manager_register_test(many, "Scene files: thousands of entities");
}
