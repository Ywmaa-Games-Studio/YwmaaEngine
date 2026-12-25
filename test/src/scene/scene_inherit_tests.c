// Scenes that refer to other scenes (scene/scene_inherit.h). They run with the engine, and in the small programs of
// `zig build test-scene`, several at once: each has a folder of its own for the files.

#include "scene_inherit_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <memory/yheap.h>
#include <scene/scene_file.h>
#include <scene/scene_inherit.h>
#include <scene/scene_source.h>
#include <stdio.h>
#include <string.h>

#define NONE ENTITY_HANDLE_INVALID
#ifndef RANDOM_ROUNDS
#define RANDOM_ROUNDS 60
#endif
#define ENEMY "inherit://enemy.y_scene"
#define BOSS "inherit://boss.y_scene"
#define LEVEL "inherit://level.y_scene"
#define ENEMY_ID "11111111-7e31-4f8a-9c12-3d4e5f607182"
#define BOSS_ID "22222222-7e31-4f8a-9c12-3d4e5f607182"
#define LEVEL_ID "33333333-7e31-4f8a-9c12-3d4e5f607182"
#define HEAD(id) "!version = 1\nid = \"" id "\"\n"
#define EXT(id, path) "\n[ext_resource]\n1 = { id = \"" id "\", path = \"" path "\" }\n"

typedef struct ARM {
    f32 length;
    ENTITY_HANDLE hand;
} ARM;
typedef struct FOLLOW {
    ENTITY_HANDLE target;
    f32 speed;
    ARM arm;
    YLIST(ENTITY_HANDLE, 4) friends;
} FOLLOW;
#define FOLLOW_DEFAULT ((FOLLOW){.speed = 1.0f, .arm = {.length = 2.0f}})
YPROPERTY_STRUCT(ARM, ((ARM){.length = 2.0f}), YPROPERTY_F32(ARM, length, YPROP_ALL), YPROPERTY_ENTITY_HANDLE(ARM, hand, YPROP_ALL));
YPROPERTY_STRUCT(FOLLOW, FOLLOW_DEFAULT,
    YPROPERTY_ENTITY_HANDLE(FOLLOW, target, YPROP_ALL),
    YPROPERTY_F32(FOLLOW, speed, YPROP_ALL),
    YPROPERTY_NESTED(FOLLOW, arm, ARM, YPROP_ALL),
    YPROPERTY_LIST(FOLLOW, friends, YPROPERTY_ENTITY_HANDLE(FOLLOW, friends.items[0], 0), YPROP_ALL));

// An enemy with a lamp that burns, an arm with a hand, and a tail.
static const char* const enemy = HEAD(ENEMY_ID)
    "\n[entity id=\"1\" name=\"Enemy\"]\nFOLLOW = { target = @entity(4) }\nTransform = {}\n"
    "\n[entity id=\"2\" name=\"Lamp\" parent=\"1\"]\nBurning = true\nPointLight = { range = 5.0 }\nTransform = { position = [0.0, 2.0, 0.0] }\n"
    "\n[entity id=\"3\" name=\"Arm\" parent=\"1\"]\nTransform = {}\n"
    "\n[entity id=\"4\" name=\"Hand\" parent=\"3\"]\nFOLLOW = { friends = [@entity(1), @entity(2)], target = @entity(2) }\n"
    "\n[entity id=\"5\" name=\"Tail\" parent=\"1\"]\n";

// ---- Tools ----

static char folder[64];

static void folder_make(void) {
    if (!folder[0]) {
        snprintf(folder, sizeof(folder), ".zig-cache/inherit-%016llx", (unsigned long long)asset_id_generate().lo);
        vfs_mount("inherit", folder, false);
    }
}

static SCENE_TREE* tree_create(void) {
    folder_make();
    SCENE_TREE* tree = scene_tree_create(0);
    yworld_component_register(tree->world, &COMPONENT_DESC_OF(FOLLOW, .properties = YSTRUCT_OF(FOLLOW)));
    yworld_component_register(tree->world, &COMPONENT_DESC_TAG(Burning));
    return tree;
}

static COMPONENT_ID type(const SCENE_TREE* tree, const char* name) {
    return yworld_component_find(tree->world, yname_hash(name));
}

static void put(const char* path, const char* text) {
    folder_make();
    filesystem_write_file(path, text, strlen(text));
}

static void clean(void) {
    const char* const paths[] = {ENEMY, BOSS, LEVEL};
    for (u32 i = 0; i < 3; ++i) {
        if (filesystem_exists(paths[i])) filesystem_remove(paths[i]);
    }
    if (folder[0]) remove(folder);  // It is empty now.
}

static b8 is_written_as(SCENE_TREE* tree, ENTITY_HANDLE root, const char* expected) {
    u64 length = 0;
    char* text = scene_file_write(tree, root, &length);
    const b8 ok = text && length == strlen(expected) && memcmp(text, expected, length) == 0;
    if (!ok) printf("expected:\n%s\nwritten:\n%.*s\n", expected, (int)length, text ? text : "");
    if (text) yfree(text);
    return ok;
}

// Loads a text and compares what is saved.
static b8 stays(const char* text) {
    SCENE_TREE* tree = tree_create();
    const ENTITY_HANDLE root = scene_file_read(tree, text, strlen(text), "test", NONE);
    const b8 ok = entity_handle_is_valid(root) && is_written_as(tree, root, text) && is_written_as(tree, root, text);
    scene_tree_destroy(tree);
    return ok;
}

static ENTITY_HANDLE named(const SCENE_TREE* tree, ENTITY_HANDLE root, const char* name) {
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) {
        const NAME_COMP* there = yworld_get(tree->world, entity, tree->name);
        if (there && strcmp(yname_string(there->name), name) == 0) return entity;
    }
    return NONE;
}

// The names of everything: "Enemy(Lamp Arm(Hand) Tail)".
static void names_write(const SCENE_TREE* tree, ENTITY_HANDLE entity, char* out) {
    const NAME_COMP* name = yworld_get(tree->world, entity, tree->name);
    strcat(out, name ? yname_string(name->name) : "-");
    const HIERARCHY_COMP* links = yworld_get(tree->world, entity, tree->hierarchy);
    if (!links || !entity_handle_is_valid(links->first_child)) return;
    strcat(out, "(");
    for (ENTITY_HANDLE child = links->first_child; entity_handle_is_valid(child);) {
        names_write(tree, child, out);
        child = ((const HIERARCHY_COMP*)yworld_get(tree->world, child, tree->hierarchy))->next_sibling;
        if (entity_handle_is_valid(child)) strcat(out, " ");
    }
    strcat(out, ")");
}

static b8 has_names(const SCENE_TREE* tree, ENTITY_HANDLE root, const char* expected) {
    char names[1024] = "";
    if (yworld_is_alive(tree->world, root)) names_write(tree, root, names);
    if (strcmp(names, expected) != 0) printf("expected: %s\nthere:    %s\n", expected, names);
    return strcmp(names, expected) == 0;
}

static b8 same(ENTITY_HANDLE a, ENTITY_HANDLE b) {
    return entity_handle_equals(a, b) && entity_handle_is_valid(a);
}

static f32 range_of(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    const POINT_LIGHT_COMP* light = yworld_get(tree->world, entity, tree->point_light);
    return light ? light->range : -1.0f;
}

static ENTITY_HANDLE spawn_named(SCENE_TREE* tree, const char* name, ENTITY_HANDLE parent) {
    const ENTITY_HANDLE entity = yworld_spawn(tree->world, &(COMPONENT_VALUE){tree->name, &(NAME_COMP){yname_create(name)}}, 1);
    scene_tree_parent_set(tree, entity, parent);
    return entity;
}

// ---- Tests ----

// Everything that can be different, in a level that has the enemy twice.
static const char* const level_with_changes = HEAD(LEVEL_ID) EXT(ENEMY_ID, ENEMY)
    "\n[entity id=\"1\" name=\"Level\"]\nTransform = {}\n"
    "\n[entity id=\"a\" instance=@ext(1) parent=\"1\"]\nTransform = { position = [4.0, 0.0, 0.0] }\n"
    "\n[entity id=\"b\" instance=@ext(1) name=\"Second\" parent=\"1\"]\n"
    "\n[entity id=\"b/2\"]\nBurning = false\nPointLight = { range = 20.0 }\n"
    "\n[entity id=\"b/3\" removed=true]\n"
    "\n[entity id=\"b/5\" name=\"Long tail\"]\nBurning = true\nFOLLOW = { arm = { hand = @entity(a/4) }, target = @entity(c) }\nTransform = {}\n"
    "\n[entity id=\"c\" name=\"Flag\" parent=\"b/2\"]\nFOLLOW = { target = @entity(b/5) }\n";

static u8 differences(void) {
    expect_to_be_true(yname_system_init());  // Unless it runs already.
    put(ENEMY, enemy);
    SCENE_TREE* tree = tree_create();
    const COMPONENT_ID follow = type(tree, "FOLLOW"), burning = type(tree, "Burning");
    const ENTITY_HANDLE level = scene_file_read(tree, level_with_changes, strlen(level_with_changes), "test", NONE);
    expect_to_be_true(has_names(tree, level, "Level(Enemy(Lamp Arm(Hand) Tail) Second(Lamp(Flag) Long tail))"));
    const ENTITY_HANDLE a = named(tree, level, "Enemy"), b = named(tree, level, "Second");
    const ENTITY_HANDLE hand = named(tree, a, "Hand"), lamp = named(tree, a, "Lamp"), lamp_b = named(tree, b, "Lamp"), tail = named(tree, b, "Long tail");
    // Each copy refers to its own entities.
    const FOLLOW* value = yworld_get(tree->world, hand, follow);
    expect_to_be_true(same(value->target, lamp) && value->friends.count == 2 && same(value->friends.items[0], a) && same(value->friends.items[1], lamp));
    expect_to_be_true(same(((FOLLOW*)yworld_get(tree->world, a, follow))->target, hand));
    expect_to_be_false(entity_handle_is_valid(((FOLLOW*)yworld_get(tree->world, b, follow))->target));  // The arm is gone.
    value = yworld_get(tree->world, tail, follow);
    expect_to_be_true(same(value->arm.hand, hand) && value->arm.length == 2.0f && same(value->target, named(tree, level, "Flag")));
    expect_to_be_true(range_of(tree, lamp) == 5.0f && range_of(tree, lamp_b) == 20.0f);
    expect_to_be_true(yworld_has(tree->world, lamp, burning) && !yworld_has(tree->world, lamp_b, burning) && yworld_has(tree->world, tail, burning));
    expect_to_be_true(((TRANSFORM_COMP*)yworld_get(tree->world, lamp_b, tree->transform))->position.y == 2.0f);
    expect_to_be_true(is_written_as(tree, level, level_with_changes));
    scene_tree_destroy(tree);
    expect_to_be_true(stays(level_with_changes));

    // The same made by hand.
    tree = tree_create();
    const ENTITY_HANDLE own = scene_file_read(tree, HEAD(LEVEL_ID) "\n[entity id=\"1\" name=\"Level\"]\nTransform = {}\n", strlen(HEAD(LEVEL_ID) "\n[entity id=\"1\" name=\"Level\"]\nTransform = {}\n"), "test", NONE);
    const ENTITY_HANDLE one = scene_file_load(tree, ENEMY, own);
    char* written = scene_file_write(tree, own, 0);
    expect_to_be_true(written && strstr(written, "instance=@ext(1) parent=\"1\"]\n") && !strstr(written, "Transform = { ") && !strstr(written, "Lamp"));
    yfree(written);
    yworld_property_set(tree->world, one, tree->transform, yname_hash("position"), &(Vector3){{{1, 2, 3}}});
    yworld_despawn(tree->world, named(tree, one, "Arm"));
    yworld_remove(tree->world, named(tree, one, "Lamp"), type(tree, "Burning"));
    yworld_remove(tree->world, named(tree, one, "Tail"), tree->name);
    spawn_named(tree, "Hat", one);
    written = scene_file_write(tree, own, 0);
    expect_to_be_true(written && strstr(written, "\nTransform = { position = [1.0, 2.0, 3.0] }\n") && strstr(written, "/2\"]\nBurning = false\n\n") &&
        strstr(written, "/3\" removed=true]\n") && strstr(written, "/5\" name=false]\n") && strstr(written, "name=\"Hat\"") && !strstr(written, "FOLLOW") && !strstr(written, "PointLight"));
    expect_to_be_true(is_written_as(tree, own, written) && stays(written));
    // The enemy's own file has all of it.
    char* alone = scene_file_write(tree, one, 0);
    expect_to_be_true(alone && strstr(alone, ENEMY_ID) && !strstr(alone, "instance") && strstr(alone, "name=\"Hat\"") && strstr(alone, "[entity id=\"2\" name=\"Lamp\" parent=\"1\"]\nPointLight"));
    expect_to_be_true(is_written_as(tree, own, written));
    yfree(alone);
    yfree(written);
    scene_tree_destroy(tree);
    clean();
    return true;
}

// A boss is an enemy with a crown, and a level has two of them.
static const char* const boss = HEAD(BOSS_ID) EXT(ENEMY_ID, ENEMY)
    "\n[entity id=\"1\" instance=@ext(1) name=\"Boss\"]\nFOLLOW = { speed = 3.0 }\n"
    "\n[entity id=\"1/2\"]\nPointLight = { range = 50.0 }\n"
    "\n[entity id=\"9\" name=\"Crown\" parent=\"1/3\"]\nFOLLOW = { target = @entity(1/4) }\n";

static u8 levels(void) {
    static const char* text = HEAD(LEVEL_ID) EXT(BOSS_ID, BOSS)
        "\n[entity id=\"1\" name=\"Level\"]\n"
        "\n[entity id=\"7\" instance=@ext(1) parent=\"1\"]\n"
        "\n[entity id=\"7/1/2\"]\nPointLight = { range = 60.0 }\n"
        "\n[entity id=\"7/9\"]\nFOLLOW = { speed = 4.0 }\n"
        "\n[entity id=\"8\" instance=@ext(1) parent=\"1\"]\n"
        "\n[entity id=\"8/1/4\" removed=true]\n";
    put(ENEMY, enemy);
    put(BOSS, boss);
    SCENE_TREE* tree = tree_create();
    const COMPONENT_ID follow = type(tree, "FOLLOW");
    const ENTITY_HANDLE level = scene_file_read(tree, text, strlen(text), "test", NONE);
    expect_to_be_true(has_names(tree, level, "Level(Boss(Lamp Arm(Hand Crown) Tail) Boss(Lamp Arm(Crown) Tail))"));
    const ENTITY_HANDLE first = named(tree, level, "Boss"), crown = named(tree, first, "Crown");
    expect_to_be_true(range_of(tree, named(tree, first, "Lamp")) == 60.0f && ((FOLLOW*)yworld_get(tree->world, first, follow))->speed == 3.0f);
    expect_to_be_true(same(((FOLLOW*)yworld_get(tree->world, first, follow))->target, named(tree, first, "Hand")));
    expect_to_be_true(same(((FOLLOW*)yworld_get(tree->world, crown, follow))->target, named(tree, first, "Hand")));
    const ENTITY_HANDLE second = ((HIERARCHY_COMP*)yworld_get(tree->world, first, tree->hierarchy))->next_sibling;
    expect_to_be_true(range_of(tree, named(tree, second, "Lamp")) == 50.0f);
    expect_to_be_true(is_written_as(tree, level, text));
    // As the boss's own file, with what the level changed, which is the boss's now.
    char* written = scene_file_write(tree, first, 0);
    expect_to_be_true(written && strstr(written, BOSS_ID) && strstr(written, "\n[entity id=\"1/2\"]\nPointLight = { range = 60.0 }\n") && strstr(written, "speed = 4.0, target = @entity(1/4)"));
    yfree(written);
    expect_to_be_true(is_written_as(tree, level, text));

    // Only the crown's part of the boss, such as for copying it. Nothing about the level changes.
    written = scene_file_write(tree, named(tree, first, "Arm"), 0);
    expect_to_be_true(written && strncmp(written, "!version = 1\n\n[entity id=", 25) == 0 && strstr(written, "Crown") && strstr(written, "Hand"));
    yfree(written);
    expect_to_be_true(is_written_as(tree, level, text));
    scene_tree_destroy(tree);

    // The boss itself.
    tree = tree_create();
    const ENTITY_HANDLE alone = scene_file_load(tree, BOSS, NONE);
    expect_to_be_true(is_written_as(tree, alone, boss));
    b8 changed = true;
    expect_to_be_true(scene_file_save(tree, alone, BOSS, &changed) && !changed);
    // Another one on top of it.
    const ENTITY_HANDLE king = scene_inherit(tree, BOSS, NONE);
    expect_to_be_true(has_names(tree, king, "Boss(Lamp Arm(Hand Crown) Tail)") && !asset_id_is_valid(scene_file_id_get(tree, king)));
    written = scene_file_write(tree, king, 0);
    const char* section = written ? strstr(written, "\n[entity") : 0;
    expect_to_be_true(section && !strstr(section + 2, "[entity") && strstr(section, " instance=@ext(1)]\n") && !strstr(section, "name"));
    yfree(written);
    scene_tree_destroy(tree);
    clean();
    return true;
}

// The other scene changes: copies follow, except where they are different on purpose.
static u8 base_changes(void) {
    static const char* text = HEAD(LEVEL_ID) EXT(ENEMY_ID, ENEMY)
        "\n[entity id=\"1\" name=\"Level\"]\n"
        "\n[entity id=\"a\" instance=@ext(1) parent=\"1\"]\n"
        "\n[entity id=\"b\" instance=@ext(1) parent=\"1\"]\n"
        "\n[entity id=\"b/2\" name=\"Lamp\"]\nBurning = false\nPointLight = { range = 8.0 }\n"
        "\n[entity id=\"b/4\" parent=\"b\"]\nFOLLOW = { arm = { length = 7.0 } }\n";
    put(ENEMY, enemy);
    SCENE_TREE* tree = tree_create();
    const ENTITY_HANDLE level = scene_file_read(tree, text, strlen(text), "test", NONE);
    expect_to_be_true(is_written_as(tree, level, text));
    expect_to_be_true(has_names(tree, level, "Level(Enemy(Lamp Arm(Hand) Tail) Enemy(Lamp Arm Tail Hand))"));

    // The enemy is changed and saved in the same tree. The level is the same until it is loaded again.
    const ENTITY_HANDLE own = scene_file_load(tree, ENEMY, NONE);
    const ENTITY_HANDLE own_lamp = named(tree, own, "Lamp");
    yworld_property_set(tree->world, own_lamp, tree->point_light, yname_hash("range"), &(f32){8.0f});
    yworld_property_set(tree->world, own_lamp, tree->transform, yname_hash("position"), &(Vector3){{{9, 9, 9}}});
    yworld_remove(tree->world, own_lamp, type(tree, "Burning"));
    scene_tree_parent_set(tree, named(tree, own, "Hand"), own);
    spawn_named(tree, "Hat", own_lamp);
    b8 changed = false;
    expect_to_be_true(scene_file_save(tree, own, ENEMY, &changed) && changed);
    expect_to_be_true(is_written_as(tree, level, text));
    const ENTITY_HANDLE fresh = scene_file_load(tree, ENEMY, NONE);
    expect_to_be_true(has_names(tree, fresh, "Enemy(Lamp(Hat) Arm Tail Hand)"));

    const ENTITY_HANDLE again = scene_file_read(tree, text, strlen(text), "test", NONE);
    expect_to_be_true(has_names(tree, again, "Level(Enemy(Lamp(Hat) Arm Tail Hand) Enemy(Lamp(Hat) Arm Tail Hand))"));
    const ENTITY_HANDLE a = named(tree, again, "Enemy"), b = ((HIERARCHY_COMP*)yworld_get(tree->world, a, tree->hierarchy))->next_sibling;
    const ENTITY_HANDLE lamp = named(tree, b, "Lamp"), hand = named(tree, b, "Hand");
    expect_to_be_true(range_of(tree, named(tree, a, "Lamp")) == 8.0f && ((TRANSFORM_COMP*)yworld_get(tree->world, lamp, tree->transform))->position.x == 9.0f);
    // The same values now, but they stay in the file.
    expect_to_be_true(is_written_as(tree, again, text));
    const yname range = yname_hash("range"), arm = yname_hash("arm");
    const COMPONENT_ID follow = type(tree, "FOLLOW"), burning = type(tree, "Burning");
    expect_to_be_true(scene_property_is_overridden(tree, again, lamp, tree->point_light, range) && !scene_property_is_overridden(tree, again, lamp, tree->point_light, yname_hash("color")));
    expect_to_be_true(scene_property_is_overridden(tree, again, hand, follow, arm) && !scene_property_is_overridden(tree, again, hand, follow, yname_hash("target")));
    expect_to_be_false(scene_property_is_overridden(tree, b, lamp, tree->point_light, range));  // Seen from the enemy's file.
    expect_to_be_true(same(scene_instance_root(tree, again, hand), b) && !entity_handle_is_valid(scene_instance_root(tree, again, again)));

    // Until they are reverted.
    expect_to_be_true(scene_property_revert(tree, again, lamp, tree->point_light, range) && !scene_property_is_overridden(tree, again, lamp, tree->point_light, range));
    expect_to_be_true(scene_property_revert(tree, again, hand, follow, arm) && ((FOLLOW*)yworld_get(tree->world, hand, follow))->arm.length == 2.0f);
    expect_to_be_true(scene_component_revert(tree, again, lamp, burning) && scene_component_revert(tree, again, lamp, tree->name));
    static const char* reverted = HEAD(LEVEL_ID) EXT(ENEMY_ID, ENEMY)
        "\n[entity id=\"1\" name=\"Level\"]\n"
        "\n[entity id=\"a\" instance=@ext(1) parent=\"1\"]\n"
        "\n[entity id=\"b\" instance=@ext(1) parent=\"1\"]\n"
        "\n[entity id=\"b/4\" parent=\"b\"]\n";
    expect_to_be_true(is_written_as(tree, again, reverted));
    scene_tree_destroy(tree);
    clean();
    return true;
}

static u8 reverts(void) {
    put(ENEMY, enemy);
    SCENE_TREE* tree = tree_create();
    const COMPONENT_ID follow = type(tree, "FOLLOW"), burning = type(tree, "Burning");
    const ENTITY_HANDLE level = spawn_named(tree, "Level", NONE);
    // Also before the level was ever saved.
    const ENTITY_HANDLE a = scene_file_load(tree, ENEMY, level), lamp = named(tree, a, "Lamp"), hand = named(tree, a, "Hand"), arm = named(tree, a, "Arm");
    expect_to_be_true(same(scene_instance_root(tree, level, lamp), a) && !scene_property_is_overridden(tree, level, hand, follow, yname_hash("target")));
    yworld_property_set(tree->world, hand, follow, yname_hash("target"), &arm);
    expect_to_be_true(scene_property_is_overridden(tree, level, hand, follow, yname_hash("target")));
    expect_to_be_true(scene_property_revert(tree, level, hand, follow, yname_hash("target")) && same(((FOLLOW*)yworld_get(tree->world, hand, follow))->target, lamp));
    yworld_remove(tree->world, lamp, tree->point_light);
    yworld_add(tree->world, lamp, tree->camera, 0);
    expect_to_be_true(scene_component_revert(tree, level, lamp, tree->point_light) && range_of(tree, lamp) == 5.0f);
    expect_to_be_true(scene_property_is_overridden(tree, level, lamp, tree->camera, yname_hash("near_clip")) && !scene_property_revert(tree, level, lamp, tree->camera, yname_hash("near_clip")));
    expect_to_be_true(scene_component_revert(tree, level, lamp, tree->camera) && !yworld_has(tree->world, lamp, tree->camera));
    // Of the level's own entities there is nothing to revert.
    expect_to_be_false(scene_component_revert(tree, level, level, tree->name) || scene_property_revert(tree, level, level, tree->name, yname_hash("name")) || scene_instance_revert(tree, level, level) || scene_instance_revert(tree, level, lamp));

    // Everything at once.
    char* before = scene_file_write(tree, level, 0);
    yworld_property_set(tree->world, a, tree->transform, yname_hash("position"), &(Vector3){{{5, 0, 0}}});
    scene_tree_parent_set(tree, named(tree, a, "Tail"), lamp);
    const ENTITY_HANDLE hat = spawn_named(tree, "Hat", a);
    scene_tree_parent_set(tree, lamp, hat);
    yworld_despawn(tree->world, arm);
    yworld_remove(tree->world, lamp, burning);
    yworld_property_set(tree->world, lamp, tree->point_light, yname_hash("range"), &(f32){1});
    char* changed = scene_file_write(tree, level, 0);
    expect_to_be_true(changed && strstr(changed, "/3\" removed=true]") && strstr(changed, "Hat") && stays(changed));
    expect_to_be_true(has_names(tree, level, "Level(Enemy(Hat(Lamp(Tail))))"));
    expect_to_be_true(scene_instance_revert(tree, level, a));
    expect_to_be_true(has_names(tree, level, "Level(Enemy(Lamp Arm(Hand) Tail))") && yworld_is_alive(tree->world, lamp) && !yworld_is_alive(tree->world, hat));
    const FOLLOW* value = yworld_get(tree->world, named(tree, a, "Hand"), follow);
    expect_to_be_true(same(value->target, lamp) && same(value->friends.items[0], a) && same(((FOLLOW*)yworld_get(tree->world, a, follow))->target, named(tree, a, "Hand")));
    // It stays where it is.
    char* after = scene_file_write(tree, level, 0);
    expect_to_be_true(strstr(after, "\nTransform = { position = [5.0, 0.0, 0.0] }\n") != 0);
    yworld_property_reset(tree->world, a, tree->transform, yname_hash("position"));
    expect_to_be_true(is_written_as(tree, level, before));
    yfree(before);
    yfree(changed);
    yfree(after);

    // With a scene in it, whose first entity is gone.
    put(BOSS, boss);
    const ENTITY_HANDLE camp = spawn_named(tree, "Camp", NONE);
    scene_file_load(tree, BOSS, camp);
    expect_to_be_true(scene_file_save(tree, camp, LEVEL, 0));
    const ENTITY_HANDLE world = spawn_named(tree, "World", NONE), camp_2 = scene_file_load(tree, LEVEL, world);
    scene_tree_parent_set(tree, named(tree, camp_2, "Crown"), camp_2);
    yworld_despawn(tree->world, named(tree, camp_2, "Boss"));
    changed = scene_file_write(tree, world, 0);
    expect_to_be_true(has_names(tree, world, "World(Camp(Crown))") && changed && stays(changed));
    yfree(changed);
    expect_to_be_true(scene_instance_revert(tree, world, camp_2) && has_names(tree, world, "World(Camp(Boss(Lamp Arm(Hand Crown) Tail)))"));
    changed = scene_file_write(tree, world, 0);
    expect_to_be_true(changed && strstr(changed, "instance=") && !strstr(changed, "/"  "1") && !strstr(changed, "removed"));
    yfree(changed);
    scene_tree_destroy(tree);
    clean();
    return true;
}

// Where children are among each other.
static u8 order(void) {
    put(ENEMY, enemy);
    static const char* const orders[] = {"Lamp Arm(Hand) Tail", "Tail Lamp Arm(Hand)", "Arm(Hand) Tail Lamp", "Tail Arm(Hand) Lamp", "Arm(Hand) Lamp Tail", "Lamp Tail Arm(Hand)"};
    SCENE_TREE* tree = tree_create();
    const ENTITY_HANDLE level = spawn_named(tree, "Level", NONE);
    const ENTITY_HANDLE a = scene_file_load(tree, ENEMY, level);
    for (u32 i = 0; i < 6; ++i) {
        // Each of them, and with others at every place.
        for (u32 k = 0; k < 5; ++k) {
            char names[128], expected[160] = "Level(Enemy(";
            strcpy(names, orders[i]);
            ENTITY_HANDLE added = NONE;
            u32 count = 0;
            for (char* name = strtok(names, " "); name; name = strtok(0, " "), ++count) {
                if (count == k) {
                    added = spawn_named(tree, "X", a);
                    strcat(expected, "X ");
                }
                strcat(strcat(expected, name), " ");
                if (strchr(name, '(')) *strchr(name, '(') = 0;
                scene_tree_parent_set(tree, named(tree, a, name), a);
            }
            if (k == 3) {
                added = spawn_named(tree, "X", a);
                strcat(expected, "X ");
            }
            strcpy(expected + strlen(expected) - 1, "))");
            expect_to_be_true(has_names(tree, level, expected));
            char* written = scene_file_write(tree, level, 0);
            expect_to_be_true(written && (i || k == 3 || k == 4 || strstr(written, "before=")) && (i || k < 3 || !strstr(written, "before=")));
            SCENE_TREE* other = tree_create();
            const ENTITY_HANDLE copy = scene_file_read(other, written, strlen(written), "test", NONE);
            expect_to_be_true(has_names(other, copy, expected) && is_written_as(other, copy, written));
            scene_tree_destroy(other);
            yfree(written);
            if (entity_handle_is_valid(added)) yworld_despawn(tree->world, added);
        }
    }
    scene_tree_destroy(tree);
    // By hand: in circles, and before what isn't a sibling.
    tree = tree_create();
    static const char* text = "!version = 1\n[entity id=\"1\" name=\"R\"]\n[entity id=\"2\" name=\"a\" parent=\"1\" before=\"3\"]\n[entity id=\"3\" name=\"b\" parent=\"1\" before=\"2\"]\n"
        "[entity id=\"4\" name=\"c\" parent=\"1\" before=\"1\"]\n[entity id=\"5\" name=\"d\" parent=\"1\" before=\"4\"]\n[entity id=\"6\" name=\"e\" parent=\"1\" before=\"6\"]\n";
    const ENTITY_HANDLE root = scene_file_read(tree, text, strlen(text), "test", NONE);
    u32 count = 0;
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) ++count;
    expect_should_be(6, count);
    scene_tree_destroy(tree);
    clean();
    return true;
}

// Files that aren't there, that have changed, or that would be in themselves.
static u8 broken(void) {
    static const char* missing = HEAD(LEVEL_ID) "\n[ext_resource]\n1 = { id = \"" ENEMY_ID "\", path = \"" ENEMY "\" }\n2 = { id = \"44444444-7e31-4f8a-9c12-3d4e5f607182\", path = \"res://models/hat.glb\" }\n"
        "\n[entity id=\"1\" name=\"Level\"]\nFOLLOW = { friends = [@entity(1), @entity(b/2)], target = @entity(b/2) }\n"
        "\n[entity id=\"b\" instance=@ext(1) parent=\"1\"]\nBurning = false\nTransform = { position = [0.0, 0.0, 0.0] }\n"
        "\n[entity id=\"b/2\" name=\"Light\"]\nBurning = false\nMeshInstance = { mesh = @ext(2) }\n"
        "\n[entity id=\"b/3\" removed=true]\n"
        "\n[entity id=\"b/5\" before=\"b/2\"]\n"
        "\n[entity id=\"d\" before=\"b/5\" name=\"Rope\" parent=\"b\"]\n"
        "\n[entity id=\"c\" name=\"Flag\" parent=\"b/2\"]\n";
    clean();
    expect_to_be_true(stays(missing));
    put(ENEMY, "nothing that is a scene");
    expect_to_be_true(stays(missing));
    // It is there again.
    SCENE_TREE* tree = tree_create();
    const ENTITY_HANDLE before = scene_file_read(tree, missing, strlen(missing), "test", NONE);
    expect_to_be_true(has_names(tree, before, "Level(-(Rope Flag))"));
    put(ENEMY, enemy);
    const ENTITY_HANDLE after = scene_file_read(tree, missing, strlen(missing), "test", NONE);
    expect_to_be_true(has_names(tree, after, "Level(Enemy(Rope Tail Light(Flag)))"));
    expect_to_be_true(same(((FOLLOW*)yworld_get(tree->world, after, type(tree, "FOLLOW")))->friends.items[1], named(tree, after, "Light")));
    expect_to_be_true(is_written_as(tree, after, missing) && is_written_as(tree, before, missing));
    scene_tree_destroy(tree);

    // Without the lamp: what is known of it stays.
    static const char* less = HEAD(ENEMY_ID) "\n[entity id=\"1\" name=\"Enemy\"]\n\n[entity id=\"5\" name=\"Tail\" parent=\"1\"]\n";
    put(ENEMY, less);
    tree = tree_create();
    const ENTITY_HANDLE changed = scene_file_read(tree, missing, strlen(missing), "test", NONE);
    expect_to_be_true(has_names(tree, changed, "Level(Enemy(Rope Tail Flag))"));
    char* written = scene_file_write(tree, changed, 0);
    expect_to_be_true(written && strstr(written, "[entity id=\"b/2\" name=\"Light\"]\nBurning = false\nMeshInstance = { mesh = @ext(2) }\n") && strstr(written, "name=\"Flag\" parent=\"b/2\"") && strstr(written, "before=\"b/2\""));
    expect_to_be_true(is_written_as(tree, changed, written));
    yfree(written);
    scene_tree_destroy(tree);

    // An enemy that has a boss, which is an enemy.
    put(BOSS, boss);
    put(ENEMY, HEAD(ENEMY_ID) EXT(BOSS_ID, BOSS) "\n[entity id=\"1\" name=\"Enemy\"]\n\n[entity id=\"2\" instance=@ext(1) parent=\"1\"]\n");
    tree = tree_create();
    const ENTITY_HANDLE circle = scene_file_load(tree, ENEMY, NONE);
    expect_to_be_true(has_names(tree, circle, "Enemy(Boss(Crown))"));
    expect_to_be_true(is_written_as(tree, circle, HEAD(ENEMY_ID) EXT(BOSS_ID, BOSS) "\n[entity id=\"1\" name=\"Enemy\"]\n\n[entity id=\"2\" instance=@ext(1) parent=\"1\"]\n"));
    scene_tree_destroy(tree);
    // It can't be made either: the enemy gets a boss.
    put(ENEMY, enemy);
    tree = tree_create();
    const ENTITY_HANDLE own = scene_file_load(tree, ENEMY, NONE), inner = scene_file_load(tree, BOSS, own);
    expect_to_be_false(scene_file_save(tree, own, ENEMY, 0));
    expect_to_be_true(scene_file_write(tree, own, 0) == 0);
    expect_to_be_false(scene_file_save(tree, own, BOSS, 0));
    yworld_despawn(tree->world, inner);
    expect_to_be_true(is_written_as(tree, own, enemy));

    // Many in each other.
    ENTITY_HANDLE last = NONE;
    char path[64] = ENEMY;
    for (u32 i = 0; i < 40; ++i) {
        last = scene_inherit(tree, path, NONE);
        snprintf(path, sizeof(path), "inherit://%u.y_scene", i);
        expect_to_be_true(scene_file_save(tree, last, path, 0));
    }
    scene_file_forget(tree, 0);
    scene_file_load(tree, path, NONE);
    for (u32 i = 0; i < 40; ++i) {
        snprintf(path, sizeof(path), "inherit://%u.y_scene", i);
        filesystem_remove(path);
    }
    scene_tree_destroy(tree);
    clean();
    return true;
}

// Types that are registered after the scene was loaded, and what isn't understood.
static u8 unknown(void) {
    static const char* base = HEAD(ENEMY_ID) "\n[entity id=\"1\" name=\"Enemy\" team=\"red\"]\nWater = { depth = 3.0 }\n\n[entity id=\"2\" name=\"Lamp\" parent=\"1\"]\nTransform = { shear = 1 }\nWet = true\n";
    static const char* text = HEAD(LEVEL_ID) EXT(ENEMY_ID, ENEMY)
        "\n[entity id=\"1\" name=\"Level\"]\n"
        "\n[entity id=\"b\" instance=@ext(1) layer=2 parent=\"1\"]\nWater = { depth = 9.0 }\n"
        "\n[entity id=\"b/2\"]\nTransform = { twist = @entity(b/2) }\nWind = false\n";
    put(ENEMY, base);
    SCENE_TREE* tree = tree_create();
    const ENTITY_HANDLE level = scene_file_read(tree, text, strlen(text), "test", NONE), b = named(tree, level, "Enemy");
    expect_to_be_true(is_written_as(tree, level, text) && is_written_as(tree, b, base) && is_written_as(tree, level, text));
    // Now they are known. The copy doesn't have them, but that isn't a change.
    yworld_component_register(tree->world, &(COMPONENT_DESC){.name = "Wet"});
    expect_to_be_true(is_written_as(tree, level, text));
    const ENTITY_HANDLE second = scene_file_load(tree, ENEMY, NONE);
    expect_to_be_true(yworld_has(tree->world, named(tree, second, "Lamp"), type(tree, "Wet")) && is_written_as(tree, second, base));
    expect_to_be_true(is_written_as(tree, level, text));
    scene_tree_destroy(tree);
    clean();
    return true;
}

// A file is read once, however many copies there are.
static u8 copies(void) {
    put(ENEMY, enemy);
    put(BOSS, boss);
    SCENE_TREE* tree = tree_create();
    const ENTITY_HANDLE level = spawn_named(tree, "Level", NONE);
    expect_to_be_true(entity_handle_is_valid(scene_file_load(tree, BOSS, level)));
    clean();
    for (u32 i = 0; i < 300; ++i) {
        const ENTITY_HANDLE one = scene_file_load(tree, i % 2 ? BOSS : ENEMY, level);
        expect_to_be_true(has_names(tree, one, i % 2 ? "Boss(Lamp Arm(Hand Crown) Tail)" : "Enemy(Lamp Arm(Hand) Tail)"));
    }
    char* written = scene_file_write(tree, level, 0);
    expect_to_be_true(written && !strstr(written, "Lamp") && is_written_as(tree, level, written));
    yfree(written);
    // The file isn't there anymore.
    scene_file_forget(tree, ENEMY);
    expect_to_be_false(entity_handle_is_valid(scene_file_load(tree, BOSS, level)));
    put(ENEMY, HEAD(ENEMY_ID) "\n[entity id=\"1\" name=\"New\"]\n");
    put(BOSS, boss);
    expect_to_be_true(has_names(tree, scene_file_load(tree, ENEMY, NONE), "New"));
    expect_to_be_true(has_names(tree, scene_file_load(tree, BOSS, NONE), "Boss(Crown)"));

    // Loaded only once: all of it is saved in the scene that it is in.
    put(ENEMY, enemy);
    const ENTITY_HANDLE single = scene_file_load_once(tree, ENEMY, NONE), other = spawn_named(tree, "Other", NONE);
    expect_to_be_true(is_written_as(tree, single, enemy) && tree->scene_sources->first != 0);
    scene_tree_parent_set(tree, single, other);
    written = scene_file_write(tree, other, 0);
    expect_to_be_true(written && !strstr(written, "instance") && strstr(written, "Lamp") && stays(written));
    yfree(written);
    scene_tree_destroy(tree);
    clean();
    return true;
}

// Saving a part of a scene as a scene of its own, "save as", and moving things between scenes.
static u8 parts(void) {
    put(ENEMY, enemy);
    SCENE_TREE* tree = tree_create();
    static const char* text = HEAD(LEVEL_ID) "\n[entity id=\"1\" name=\"Level\"]\n\n[entity id=\"2\" name=\"House\" parent=\"1\"]\nTransform = {}\n\n[entity id=\"3\" name=\"Door\" parent=\"2\"]\n";
    const ENTITY_HANDLE level = scene_file_read(tree, text, strlen(text), "test", NONE), house = named(tree, level, "House");
    expect_to_be_true(scene_file_save(tree, house, BOSS, 0));
    char* written = scene_file_write(tree, level, 0);
    expect_to_be_true(written && strstr(written, "\n[entity id=\"2\" instance=@ext(1) parent=\"1\"]\n") && !strstr(written, "Door"));
    expect_to_be_true(is_written_as(tree, level, written) && stays(written));
    yfree(written);
    // The same with another file: "save as".
    expect_to_be_true(scene_file_id_set(tree, house, ASSET_ID_NONE));
    spawn_named(tree, "Window", house);
    expect_to_be_true(scene_file_save(tree, house, ENEMY, 0));
    written = scene_file_write(tree, level, 0);
    expect_to_be_true(written && strstr(written, ENEMY) && !strstr(written, BOSS) && !strstr(written, "Window"));
    yfree(written);

    // An entity of a scene goes elsewhere in the level: it still belongs to it. In another scene, it doesn't.
    const ENTITY_HANDLE door = named(tree, house, "Door"), window = named(tree, house, "Window");
    scene_tree_parent_set(tree, door, level);
    written = scene_file_write(tree, level, 0);
    expect_to_be_true(written && strstr(written, "\n[entity id=\"2/3\" parent=\"1\"]\n") && !strstr(written, "removed") && stays(written));
    yfree(written);
    const ENTITY_HANDLE other = spawn_named(tree, "Other", NONE);
    scene_tree_parent_set(tree, window, other);
    scene_tree_parent_set(tree, door, other);
    written = scene_file_write(tree, other, 0);
    expect_to_be_true(written && strstr(written, "name=\"Door\"") && strstr(written, "name=\"Window\"") && !strstr(written, "instance") && stays(written));
    yfree(written);
    written = scene_file_write(tree, level, 0);
    expect_to_be_true(written && strstr(written, "\n[entity id=\"2/3\" removed=true]\n") && stays(written));
    yfree(written);
    scene_tree_destroy(tree);
    clean();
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
    static const char* text = HEAD(LEVEL_ID) EXT(BOSS_ID, BOSS)
        "\n[entity id=\"1\" name=\"Level\"]\n\n[entity id=\"7\" instance=@ext(1) parent=\"1\"]\n\n[entity id=\"7/1/2\"]\nTransform = { speed = 1 }\n\n[entity id=\"7/1/3\" removed=true]\n";
    static const ALLOCATOR_VTABLE vtable = {.allocate = limited_allocate, .free = limited_free};
    put(ENEMY, enemy);
    put(BOSS, boss);
    put(LEVEL, text);
    const u64 engine = ymemory_get_tag_usage(MEMORY_TAG_SCENE);
    u32 failed = 0;
    b8 is_finished = false;
    for (i32 allowed = 0; !is_finished; ++allowed) {
        expect_to_be_true(allowed < 1000);
        LIMITED_MEMORY memory = {.left = -1};
        SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.allocator = {.vtable = &vtable, .context = &memory}});
        yworld_component_register(tree->world, &COMPONENT_DESC_OF(FOLLOW, .properties = YSTRUCT_OF(FOLLOW)));
        yworld_component_register(tree->world, &COMPONENT_DESC_TAG(Burning));
        const ENTITY_HANDLE parent = yworld_spawn(tree->world, 0, 0);
        YWORLD_STATS stats;
        memory.left = allowed;
        ENTITY_HANDLE root = scene_file_load(tree, LEVEL, parent);
        yworld_stats(tree->world, &stats);
        const b8 is_loaded = entity_handle_is_valid(root);
        expect_should_be(is_loaded ? 5 : 1, stats.entity_count);
        char* written = is_loaded ? scene_file_write(tree, root, 0) : 0;
        const b8 is_reverted = written && scene_instance_revert(tree, root, named(tree, root, "Boss"));
        const ENTITY_HANDLE other = is_reverted ? scene_inherit(tree, BOSS, NONE) : NONE;
        is_finished = entity_handle_is_valid(other);
        failed += !is_finished;
        memory.left = -1;
        if (written) yfree(written);
        if (!is_loaded) root = scene_file_load(tree, LEVEL, parent);
        if (!written) expect_to_be_true(is_written_as(tree, root, text));
        if (!is_loaded) expect_to_be_true(has_names(tree, root, "Level(Boss(Lamp Tail))"));
        expect_to_be_true(scene_instance_revert(tree, root, named(tree, root, "Boss")));
        expect_to_be_true(has_names(tree, root, "Level(Boss(Lamp Arm(Hand Crown) Tail))"));
        scene_tree_destroy(tree);
        expect_should_be(0, memory.blocks);
    }
    expect_to_be_true(failed > 20 && ymemory_get_tag_usage(MEMORY_TAG_SCENE) == engine);

    // A level in a heap of its own goes with the heap.
    YHEAP heap;
    expect_to_be_true(yheap_create(&(YHEAP_CONFIG){.name = "level", .initial_size = MEBIBYTES(2)}, &heap));
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.allocator = allocator_yheap(&heap, 0)});
    yworld_component_register(tree->world, &COMPONENT_DESC_OF(FOLLOW, .properties = YSTRUCT_OF(FOLLOW)));
    yworld_component_register(tree->world, &COMPONENT_DESC_TAG(Burning));
    const ENTITY_HANDLE root = scene_file_load(tree, LEVEL, NONE);
    expect_to_be_true(is_written_as(tree, root, text));
    yheap_destroy(&heap);
    expect_to_be_true(ymemory_get_tag_usage(MEMORY_TAG_SCENE) == engine);
    clean();
    return true;
}

// A model works like a scene with one entity.
static u8 models(void) {
    static const char* text = HEAD(LEVEL_ID) EXT("55555555-7e31-4f8a-9c12-3d4e5f607182", "folder/old fox.glb")
        "\n[entity id=\"1\" name=\"Level\"]\n"
        "\n[entity id=\"2\" instance=@ext(1) parent=\"1\"]\nTransform = { position = [1.0, 0.0, 0.0] }\n"
        "\n[entity id=\"3\" instance=@ext(1) name=\"Fox\" parent=\"1\"]\nMeshInstance = false\n"
        "\n[entity id=\"4\" name=\"Hat\" parent=\"3\"]\n";
    SCENE_TREE* tree = tree_create();
    const ENTITY_HANDLE level = scene_file_read(tree, text, strlen(text), "test", NONE);
    expect_to_be_true(has_names(tree, level, "Level(old fox Fox(Hat))"));
    const ENTITY_HANDLE fox = named(tree, level, "old fox");
    ASSET_ID id;
    expect_to_be_true(asset_id_from_string("55555555-7e31-4f8a-9c12-3d4e5f607182", &id));
    const MESH_INSTANCE_COMP* mesh = yworld_get(tree->world, fox, tree->mesh_instance);
    expect_to_be_true(mesh && asset_id_equal(mesh->mesh, id) && !yworld_has(tree->world, named(tree, level, "Fox"), tree->mesh_instance));
    expect_to_be_true(is_written_as(tree, level, text));

    // An enemy made from it, and a boss from that.
    expect_to_be_true(scene_file_save(tree, fox, ENEMY, 0));
    const ENTITY_HANDLE king = scene_inherit(tree, ENEMY, NONE);
    spawn_named(tree, "Crown", king);
    expect_to_be_true(scene_file_save(tree, king, BOSS, 0) && has_names(tree, scene_file_load(tree, BOSS, NONE), "old fox(Crown)"));
    char* written = scene_file_write(tree, fox, 0);
    expect_to_be_true(written && strstr(written, "\n[entity id=\"2\" instance=@ext(1)]\nTransform = { position = [1.0, 0.0, 0.0] }\n") && strstr(written, "old fox.glb"));
    yfree(written);
    written = scene_file_write(tree, level, 0);
    expect_to_be_true(written && strstr(written, ENEMY) && strstr(written, "\n[entity id=\"2\" instance=@ext(2) parent=\"1\"]\nTransform = { position = [1.0, 0.0, 0.0] }\n"));  // It stays until it is reverted.
    yfree(written);
    scene_tree_destroy(tree);
    clean();
    return true;
}

// ---- Anything that can be done to a level ----

static u32 random_state;

static u32 any(u32 count) {
    random_state = random_state * 1664525U + 1013904223U;
    return (random_state >> 8) % count;
}

static u32 count_of(const SCENE_TREE* tree, ENTITY_HANDLE root) {
    u32 count = 0;
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) ++count;
    return count;
}

static ENTITY_HANDLE any_entity(const SCENE_TREE* tree, ENTITY_HANDLE root) {
    ENTITY_HANDLE entity = root;
    for (u32 i = any(count_of(tree, root)); i; --i) entity = scene_tree_next(tree, root, entity);
    return entity;
}

// Where it is below the root. -1: not there.
static i32 place_of(const SCENE_TREE* tree, ENTITY_HANDLE root, ENTITY_HANDLE wanted) {
    i32 place = 0;
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity), ++place) {
        if (entity_handle_equals(entity, wanted)) return place;
    }
    return -1;
}

// `only_inside`: the first one's name and Transform don't count.
static b8 is_same_scene(const SCENE_TREE* tree, ENTITY_HANDLE root, const SCENE_TREE* other, ENTITY_HANDLE other_root, b8 only_inside) {
    ENTITY_HANDLE a = root, b = other_root;
    const COMPONENT_ID follow = type(tree, "FOLLOW"), burning = type(tree, "Burning");
    while (entity_handle_is_valid(a) && entity_handle_is_valid(b)) {
        const HIERARCHY_COMP *x = yworld_get(tree->world, a, tree->hierarchy), *y = yworld_get(other->world, b, tree->hierarchy);
        if (!entity_handle_equals(a, root) && place_of(tree, root, x->parent) != place_of(other, other_root, y->parent)) return false;
        const COMPONENT_ID components[] = {tree->name, tree->transform, tree->point_light, burning, follow};
        for (u32 i = only_inside && entity_handle_equals(a, root) ? 2 : 0; i < 5; ++i) {
            if (yworld_has(tree->world, a, components[i]) != yworld_has(other->world, b, components[i])) return false;
            const void *v = yworld_get(tree->world, a, components[i]), *w = yworld_get(other->world, b, components[i]);
            if (v && components[i] != follow && !ystruct_equals(yworld_component_desc(tree->world, components[i])->properties, v, w)) return false;
        }
        const FOLLOW *f = yworld_get(tree->world, a, follow), *g = yworld_get(other->world, b, follow);
        if (f && (f->speed != g->speed || f->arm.length != g->arm.length || f->friends.count != g->friends.count)) return false;
        if (f && (place_of(tree, root, f->target) != place_of(other, other_root, g->target) || place_of(tree, root, f->arm.hand) != place_of(other, other_root, g->arm.hand))) return false;
        for (u32 i = 0; f && i < f->friends.count; ++i) {
            if (place_of(tree, root, f->friends.items[i]) != place_of(other, other_root, g->friends.items[i])) return false;
        }
        a = scene_tree_next(tree, root, a);
        b = scene_tree_next(other, other_root, b);
    }
    return !entity_handle_is_valid(a) && !entity_handle_is_valid(b);
}

static void change_anything(SCENE_TREE* tree, ENTITY_HANDLE level) {
    static const char* const names[] = {"Ann", "Bob", "Lamp", "Tail"};
    const COMPONENT_ID follow = type(tree, "FOLLOW"), burning = type(tree, "Burning");
    const ENTITY_HANDLE entity = any_entity(tree, level), other = any_entity(tree, level);
    const f32 number = (f32)any(4);
    FOLLOW* value = yworld_get(tree->world, entity, follow);
    switch (any(14)) {
        case 0: yworld_property_set(tree->world, entity, tree->point_light, yname_hash("range"), &number); break;
        case 1: yworld_property_set(tree->world, entity, follow, yname_hash("speed"), &number); break;
        case 2: yworld_property_set(tree->world, entity, follow, yname_hash("target"), &other); break;
        case 3: if (value) value->arm = (ARM){number, other}; break;
        case 4: if (value) value->friends.count = any(5); break;
        case 5: if (value) value->friends.items[any(4)] = other; break;
        case 6: yworld_add(tree->world, entity, any(2) ? burning : follow, 0); break;
        case 7: yworld_remove(tree->world, entity, any(2) ? burning : any(2) ? follow : tree->point_light); break;
        case 8: any(4) ? yworld_add(tree->world, entity, tree->name, &(NAME_COMP){yname_create(names[any(4)])}) : yworld_remove(tree->world, entity, tree->name); break;
        case 9: if (!entity_handle_equals(entity, level)) scene_tree_parent_set(tree, entity, other); break;
        case 10: {
            const HIERARCHY_COMP* links = yworld_get(tree->world, other, tree->hierarchy);
            if (links && !entity_handle_equals(entity, level) && !entity_handle_equals(other, level)) scene_tree_parent_set_before(tree, entity, links->parent, other);
            break;
        }
        case 11: if (!entity_handle_equals(entity, level) && any(2)) yworld_despawn(tree->world, entity); break;
        case 12: spawn_named(tree, names[any(4)], entity); break;
        case 13: if (count_of(tree, level) < 40) scene_file_load(tree, any(2) ? ENEMY : BOSS, entity); break;
    }
}

static b8 random_round(u32 seed, b8 has_saves) {
    random_state = seed;
    put(ENEMY, enemy);
    put(BOSS, boss);
    SCENE_TREE* tree = tree_create();
    const ENTITY_HANDLE level = spawn_named(tree, "Level", NONE);
    scene_file_load(tree, BOSS, level);
    if (!has_saves) scene_file_load(tree, ENEMY, level);
    b8 ok = true;
    u32 file_count = 0;
    for (u32 step = 0; step < 12 && ok; ++step) {
        for (u32 i = any(6) + 1; i; --i) change_anything(tree, level);
        const ENTITY_HANDLE part = any_entity(tree, level);
        if (has_saves && any(3) == 0) {
            // Whatever it is becomes a new file.
            char path[64];
            snprintf(path, sizeof(path), "inherit://%u.y_scene", file_count++);
            scene_file_id_set(tree, part, ASSET_ID_NONE);
            scene_file_save(tree, part, path, 0);
        } else {
            char* written = scene_file_write(tree, part, 0);
            SCENE_TREE* other = tree_create();
            const ENTITY_HANDLE copy = written ? scene_file_read(other, written, strlen(written), "random part", NONE) : NONE;
            ok = !written || is_same_scene(tree, part, other, copy, false);
            if (!ok) printf("A part of the scene isn't the same (%u):\n%s\n", seed, written);
            scene_tree_destroy(other);
            if (written) yfree(written);
        }
        char* written = scene_file_write(tree, level, 0);
        if (!written) break;
        ok = ok && is_written_as(tree, level, written);
        SCENE_TREE* other = tree_create();
        const ENTITY_HANDLE copy = scene_file_read(other, written, strlen(written), "random", NONE);
        ok = ok && is_same_scene(tree, level, other, copy, false) && is_written_as(other, copy, written);
        if (!ok) printf("Not the same (%u, step %u):\n%s\n", seed, step, written);
        // Go on with what was read.
        const ENTITY_HANDLE inside = any_entity(other, copy), instance = scene_instance_root(other, copy, inside);
        if (ok && !has_saves && entity_handle_is_valid(instance)) {
            ok = scene_instance_revert(other, copy, instance);
            SCENE_TREE* fresh = tree_create();
            const b8 is_boss = asset_id_equal(scene_file_id_get(other, instance), scene_file_id_get(fresh, scene_file_load(fresh, BOSS, NONE)));
            ok = ok && is_same_scene(other, instance, fresh, scene_file_load(fresh, is_boss ? BOSS : ENEMY, NONE), true);
            if (!ok) printf("Not reverted (%u, step %u):\n%s\n", seed, step, written);
            scene_tree_destroy(fresh);
        }
        scene_tree_destroy(other);
        yfree(written);
    }
    scene_tree_destroy(tree);
    while (file_count) {
        char path[64];
        snprintf(path, sizeof(path), "inherit://%u.y_scene", --file_count);
        if (filesystem_exists(path)) filesystem_remove(path);
    }
    clean();
    return ok;
}

static u8 anything(void) {
    expect_to_be_true(yname_system_init());  // Unless it runs already.
    const char* const names[] = {"Ann", "Bob"};
    for (u32 i = 0; i < 2; ++i) yname_create(names[i]);
#ifdef RANDOM_SHOW
    setvbuf(stdout, 0, _IONBF, 0);
    for (u32 i = 0; i < RANDOM_ROUNDS; ++i) printf("round %u\n", i), random_round(i * 7919 + 1, i % 3 == 2);
#endif
    for (u32 i = 0; i < RANDOM_ROUNDS; ++i) expect_to_be_true(random_round(i * 7919 + 1, i % 3 == 2));
    return true;
}

void scene_inherit_register_tests(void) {
    test_manager_register_test(differences, "Inherited scenes: only what is different is saved");
    test_manager_register_test(levels, "Inherited scenes: several levels");
    test_manager_register_test(base_changes, "Inherited scenes: the other scene changes");
    test_manager_register_test(reverts, "Inherited scenes: reverting");
    test_manager_register_test(order, "Inherited scenes: the order of children");
    test_manager_register_test(broken, "Inherited scenes: missing files and circles");
    test_manager_register_test(unknown, "Inherited scenes: what isn't understood stays");
    test_manager_register_test(copies, "Inherited scenes: many copies need the file once");
    test_manager_register_test(parts, "Inherited scenes: parts, save as, and moving");
    test_manager_register_test(out_of_memory, "Inherited scenes: every allocation fails once");
    test_manager_register_test(models, "Inherited scenes: models");
    test_manager_register_test(anything, "Inherited scenes: whatever is done to a level, it is saved as it is");
}
