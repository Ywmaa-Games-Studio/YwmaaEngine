// Undo and redo for scenes (scene/scene_undo.h).

#include "scene_undo_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <scene/scene_copy.h>
#include <scene/scene_inherit.h>
#include <scene/scene_undo.h>
#include <scene/yworld_internal.h>

#define FOLDER "undo"
#include "scene_test_tools.h"

#ifndef RANDOM_ROUNDS
#define RANDOM_ROUNDS 60
#endif
#ifndef RANDOM_FIRST
#define RANDOM_FIRST 0
#endif

// A level with everything that undo has to keep: overrides, also with the same value as the other scene, a removed
// component, unknown components, fields and attributes, and changes to an entity that the enemy doesn't have.
static const char* const level_text = HEAD(LEVEL_ID) EXT(ENEMY_ID, ENEMY)
    "\n[entity id=\"1\" name=\"Level\"]\nTransform = {}\n"
    "\n[entity id=\"2\" instance=@ext(1) name=\"Guard\" parent=\"1\"]\nTransform = { position = [4.0, 0.0, 0.0] }\n"
    "\n[entity id=\"2/9\"]\nTransform = { position = [1.0, 0.0, 0.0] }\n"
    "\n[entity id=\"2/2\"]\nBurning = false\nPlugin = { power = 3 }\nPointLight = { range = 5.0 }\n"
    "\n[entity id=\"2/4\" mark=\"x\"]\nFOLLOW = { strange = 1, target = @entity(7) }\n"
    "\n[entity id=\"7\" name=\"House\" parent=\"1\"]\nFOLLOW = { friends = [@entity(2/2), @entity(8)], target = @entity(2) }\n"
    "\n[entity id=\"8\" name=\"Door\" parent=\"7\"]\nPlugin = true\nTransform = {}\n"
    "\n[entity id=\"9\" name=\"Tree\" parent=\"1\"]\n";

typedef struct SCENE {
    SCENE_TREE* tree;
    YUNDO* journal;
    SCENE_UNDO* undo;
    ENTITY_HANDLE level;
} SCENE;

static SCENE scene_begin(void) {
    put(ENEMY, enemy);
    SCENE scene = {.tree = tree_create(), .journal = yundo_create(0)};
    scene.undo = scene_undo_create(scene.tree, scene.journal);
    scene.level = scene_file_read(scene.tree, level_text, strlen(level_text), "test", NONE);
    return scene;
}

static void scene_end(SCENE* scene) {
    scene_tree_destroy(scene->tree);
    yundo_destroy(scene->journal);
    clean();
}

// Undo gives the text from before, redo the one from now, several times.
static b8 goes_back(SCENE* scene, const char* before) {
    char* now = scene_file_write(scene->tree, scene->level, 0);
    b8 ok = now && strcmp(now, before) != 0;
    for (u32 i = 0; i < 3 && ok; ++i) {
        ok = yundo_undo(scene->journal) && is_written_as(scene->tree, scene->level, before) && yundo_redo(scene->journal) && is_written_as(scene->tree, scene->level, now);
    }
    ok = ok && yundo_undo(scene->journal);
    if (now) yfree(now);
    return ok;
}

static u8 changes(void) {
    SCENE scene = scene_begin();
    SCENE_TREE* tree = scene.tree;
    SCENE_UNDO* undo = scene.undo;
    const COMPONENT_ID follow = type(tree, "FOLLOW"), burning = type(tree, "Burning");
    expect_to_be_true(is_written_as(tree, scene.level, level_text));
    expect_to_be_true(!scene_undo_create(tree, scene.journal) && scene_undo_journal(undo) == scene.journal);
#define E(name) named(tree, scene.level, name)
    const yname range = yname_hash("range"), target = yname_hash("target");

    // Fields, for several entities at once, and dragged.
    yundo_group_begin(scene.journal, "Range");
    for (u32 i = 0; i < 30; ++i) {
        expect_to_be_true(scene_undo_property_set(undo, E("Lamp"), tree->point_light, range, &(f32){(f32)i}));
        expect_to_be_true(scene_undo_property_set(undo, E("House"), follow, yname_hash("speed"), &(f32){(f32)i * 2}));
    }
    yundo_group_end(scene.journal);
    expect_to_be_true(goes_back(&scene, level_text) && range_of(tree, E("Lamp")) == 5.0f);
    expect_to_be_true(scene_undo_property_reset(undo, E("Guard"), tree->transform, yname_hash("position")) && goes_back(&scene, level_text));
    // Nothing changes, so there is nothing to undo.
    expect_to_be_true(scene_undo_property_set(undo, E("Lamp"), tree->point_light, range, &(f32){5}) && scene_undo_parent_set(undo, E("Tree"), scene.level));
    expect_to_be_true(!yundo_undo_label(scene.journal));

    // Components and tags.
    expect_to_be_true(scene_undo_component_add(undo, E("Tree"), tree->point_light, &(POINT_LIGHT_COMP){.range = 3}) && goes_back(&scene, level_text));
    expect_to_be_true(scene_undo_component_add(undo, E("Lamp"), burning, 0) && goes_back(&scene, level_text));
    expect_to_be_true(scene_undo_component_remove(undo, E("House"), follow) && goes_back(&scene, level_text));
    expect_to_be_true(scene_undo_component_add(undo, E("House"), follow, &(FOLLOW){.speed = 9, .target = E("Door")}) && goes_back(&scene, level_text));
    expect_to_be_true(!scene_undo_component_add(undo, E("Tree"), tree->world_transform, 0) && !scene_undo_component_add(undo, E("Tree"), tree->dirty, 0) && !scene_undo_component_add(undo, NONE, burning, 0));

    // Places.
    expect_to_be_true(scene_undo_parent_set(undo, E("Lamp"), E("Door")) && goes_back(&scene, level_text));
    expect_to_be_true(scene_undo_parent_set_before(undo, E("Tree"), scene.level, E("Guard")) && goes_back(&scene, level_text));
    expect_to_be_true(!scene_undo_parent_set(undo, E("House"), E("Door")) && !scene_undo_parent_set_before(undo, E("House"), E("Guard"), E("Tree")) && !yundo_undo_label(scene.journal));

    // Everything new.
    expect_to_be_true(scene_undo_spawned(undo, scene_file_load(tree, ENEMY, E("House"))) && goes_back(&scene, level_text));

    // Going back to the other scene's values.
    expect_to_be_true(scene_undo_property_revert(undo, scene.level, E("Lamp"), tree->point_light, range) && goes_back(&scene, level_text));
    expect_to_be_true(scene_undo_property_revert(undo, scene.level, E("Hand"), follow, target) && goes_back(&scene, level_text));
    expect_to_be_true(scene_undo_component_revert(undo, scene.level, E("Lamp"), burning) && goes_back(&scene, level_text));
    expect_to_be_true(scene_undo_instance_revert(undo, scene.level, E("Guard")) && goes_back(&scene, level_text));

    // Code that writes itself.
    expect_to_be_false(scene_undo_watch(undo, E("House")));
    yundo_group_begin(scene.journal, "Own");
    expect_to_be_true(scene_undo_watch(undo, E("House")) && scene_undo_watch(undo, E("House")) && scene_undo_watch(undo, E("Lamp")) && scene_undo_watch(undo, E("Tree")));
    FOLLOW* follows = yworld_get(tree->world, E("House"), follow);
    follows->friends.count = 1;
    follows->speed = 4;
    // Between them, the functions.
    expect_to_be_true(scene_undo_property_set(undo, E("House"), follow, yname_hash("speed"), &(f32){6}));
    ((FOLLOW*)yworld_get(tree->world, E("House"), follow))->speed = 7;
    yworld_remove(tree->world, E("Lamp"), tree->point_light);
    yworld_add(tree->world, E("Tree"), burning, 0);
    yworld_add(tree->world, E("Tree"), follow, &(FOLLOW){.target = E("Lamp")});
    yundo_group_begin(scene.journal, 0);
    ((FOLLOW*)yworld_get(tree->world, E("House"), follow))->speed = 8;
    scene_undo_despawn(undo, E("Tree"));
    expect_to_be_true(yundo_group_cancel(scene.journal) && ((FOLLOW*)yworld_get(tree->world, E("House"), follow))->speed == 7);
    ((FOLLOW*)yworld_get(tree->world, E("House"), follow))->arm.length = 5;
    yundo_group_end(scene.journal);
    expect_to_be_true(goes_back(&scene, level_text));

    // Only what is undone tells the tree.
    scene_undo_property_set(undo, E("Guard"), tree->transform, yname_hash("scale"), &(Vector3){.x = 2, .y = 2, .z = 2});
    scene_tree_update(tree);
    yundo_undo(scene.journal);
    expect_to_be_true(yworld_has(tree->world, E("Guard"), tree->dirty));
    scene_end(&scene);
    return true;
}

static u8 removing(void) {
    SCENE scene = scene_begin();
    SCENE_TREE* tree = scene.tree;
    SCENE_UNDO* undo = scene.undo;
    const COMPONENT_ID follow = type(tree, "FOLLOW");
    const char* const roots[] = {"Guard", "House", "Lamp", "Arm", "Door"};
    for (u32 i = 0; i < 5; ++i) {
        const ENTITY_HANDLE old = E(roots[i]);
        expect_to_be_true(scene_undo_despawn(undo, old) && !yworld_is_alive(tree->world, old) && !entity_handle_is_valid(scene_undo_entity_now(undo, old)));
        expect_to_be_true(goes_back(&scene, level_text));
        // Everything knows the new one.
        expect_to_be_true(!same(old, E(roots[i])) && same(scene_undo_entity_now(undo, old), E(roots[i])));
        expect_to_be_true(same(((FOLLOW*)yworld_get(tree->world, E("House"), follow))->target, E("Guard")));
        expect_to_be_true(same(((FOLLOW*)yworld_get(tree->world, E("Hand"), follow))->target, E("House")));
    }

    // Later changes to what comes back, and to what refers to it.
    const ENTITY_HANDLE lamp = E("Lamp");
    scene_undo_property_set(undo, lamp, tree->point_light, yname_hash("range"), &(f32){8});
    scene_undo_property_set(undo, E("Tree"), tree->name, yname_hash("name"), &(yname){yname_create("Ann")});
    scene_undo_component_add(undo, E("Door"), follow, &(FOLLOW){.target = lamp});
    scene_undo_parent_set(undo, E("Door"), lamp);
    scene_undo_despawn(undo, E("Arm"));
    scene_undo_despawn(undo, E("Guard"));
    char* last = scene_file_write(tree, scene.level, 0);
    for (u32 i = 0; i < 4; ++i) {
        for (u32 k = 0; k < 6; ++k) expect_to_be_true(yundo_undo(scene.journal));
        expect_to_be_true(!yundo_undo(scene.journal) && is_written_as(tree, scene.level, level_text));
        for (u32 k = 0; k < 6; ++k) expect_to_be_true(yundo_redo(scene.journal));
        expect_to_be_true(!yundo_redo(scene.journal) && is_written_as(tree, scene.level, last));
    }
    yfree(last);

    // Saved in between, with something of the enemy elsewhere: without the enemy, it becomes the level's own.
    while (yundo_undo(scene.journal)) {}
    scene_undo_parent_set(undo, E("Hand"), E("House"));
    char* moved = scene_file_write(tree, scene.level, 0);
    scene_undo_despawn(undo, E("Guard"));
    expect_to_be_true(goes_back(&scene, moved));
    yundo_undo(scene.journal);
    expect_to_be_true(is_written_as(tree, scene.level, level_text) && yundo_is_saved(scene.journal));
    yfree(moved);

    // The program removed something itself: what is about that is passed over.
    yundo_clear(scene.journal);
    scene_undo_property_set(undo, E("Tree"), tree->name, yname_hash("name"), &(yname){yname_create("Bob")});
    scene_undo_property_set(undo, E("House"), tree->name, yname_hash("name"), &(yname){yname_create("Ann")});
    scene_undo_despawn(undo, E("Door"));
    yworld_despawn(tree->world, E("Ann"));
    expect_to_be_true(yundo_undo(scene.journal) && entity_handle_is_valid(E("Tree")) && !yundo_undo(scene.journal));
    scene_end(&scene);

    // Without the scene's own functions for it, the undo goes first.
    scene = scene_begin();
    scene_undo_despawn(scene.undo, named(scene.tree, scene.level, "Guard"));
    scene_undo_destroy(scene.undo);
    expect_to_be_true(yundo_bytes(scene.journal) == 0);
    scene_end(&scene);
    return true;
}

// Things go to another scene that has their IDs already, which is saved, and come back.
static u8 other_scene(void) {
    SCENE scene = scene_begin();
    SCENE_TREE* tree = scene.tree;
    static const char* const other_text = HEAD(BOSS_ID) "\n[entity id=\"1\" name=\"Other\"]\n\n[entity id=\"2\" name=\"First\" parent=\"1\"]\n\n[entity id=\"7\" name=\"Second\" parent=\"1\"]\n";
    const ENTITY_HANDLE other = scene_file_read(tree, other_text, strlen(other_text), "test", NONE);
    expect_to_be_true(is_written_as(tree, scene.level, level_text) && is_written_as(tree, other, other_text));
    const char* const moved[] = {"Guard", "House"};
    for (u32 i = 0; i < 2; ++i) {
        expect_to_be_true(scene_undo_parent_set(scene.undo, E(moved[i]), other));
        char* here = scene_file_write(tree, scene.level, 0);
        char* there = scene_file_write(tree, other, 0);
        expect_to_be_true(here && there && !strstr(here, moved[i]) && strstr(there, moved[i]));
        for (u32 k = 0; k < 2; ++k) {
            expect_to_be_true(yundo_undo(scene.journal) && is_written_as(tree, other, other_text) && is_written_as(tree, scene.level, level_text));
            expect_to_be_true(yundo_redo(scene.journal) && is_written_as(tree, other, there) && is_written_as(tree, scene.level, here));
        }
        yundo_undo(scene.journal);
        yfree(here);
        yfree(there);
    }
    scene_end(&scene);
    return true;
}

// However long somebody works, nothing grows.
static u8 stays_small(void) {
    SCENE scene = scene_begin();
    u64 bytes = 0;
    for (u32 i = 0; i < 600; ++i) {
        SCENE_TREE* tree = scene.tree;
        scene_undo_property_set(scene.undo, E("House"), type(tree, "FOLLOW"), yname_hash("target"), &(ENTITY_HANDLE){0});
        scene_undo_despawn(scene.undo, E("Guard"));
        for (u32 k = 0; k < 3; ++k) {
            yundo_undo(scene.journal);
            yundo_redo(scene.journal);
        }
        while (yundo_undo(scene.journal)) {}
        // One that never comes back, and refers to itself.
        const ENTITY_HANDLE added = spawn_named(tree, "Ann", scene.level);
        yworld_add(tree->world, added, type(tree, "FOLLOW"), &(FOLLOW){.target = added});
        scene_undo_despawn(scene.undo, added);
        yundo_clear(scene.journal);
        const u64 now = ymemory_get_tag_usage(MEMORY_TAG_ENGINE) + ymemory_get_tag_usage(MEMORY_TAG_SCENE);
        if (i == 20) bytes = now;
        if (i > 20) expect_to_be_true(now <= bytes);
    }
    expect_to_be_true(is_written_as(scene.tree, scene.level, level_text));
    scene_end(&scene);
    return true;
}

static u8 too_large(void) {
    SCENE scene = scene_begin();
    SCENE_TREE* tree = scene.tree;
    scene_undo_destroy(scene.undo);
    yundo_destroy(scene.journal);
    scene.journal = yundo_create(&(YUNDO_CONFIG){.max_bytes = 800});
    scene.undo = scene_undo_create(tree, scene.journal);
    yundo_group_begin(scene.journal, 0);
    expect_to_be_true(scene_undo_property_set(scene.undo, E("Lamp"), tree->point_light, yname_hash("range"), &(f32){8}) && scene_undo_watch(scene.undo, E("Tree")));
    expect_to_be_true(scene_undo_despawn(scene.undo, E("Guard")) && yundo_is_lost(scene.journal) && !entity_handle_is_valid(E("Guard")));
    expect_to_be_true(scene_undo_component_remove(scene.undo, E("Door"), tree->transform) && scene_undo_parent_set(scene.undo, E("Door"), scene.level) && scene_undo_watch(scene.undo, E("Door")));
    expect_to_be_true(scene_undo_spawned(scene.undo, spawn_named(tree, "Ann", scene.level)));
    yundo_group_end(scene.journal);
    expect_to_be_true(!yundo_undo(scene.journal) && has_names(tree, scene.level, "Level(House Tree Door Ann)"));
    // Undoing something small needs too much to do it again.
    yworld_despawn(tree->world, E("Ann"));
    expect_to_be_true(scene_undo_spawned(scene.undo, scene_file_load(tree, ENEMY, scene.level)) && yundo_undo(scene.journal));
    expect_to_be_true(!yundo_redo(scene.journal) && yundo_bytes(scene.journal) == 0 && has_names(tree, scene.level, "Level(House Tree Door)"));
    scene_end(&scene);
    return true;
}

// ---- A component type gets other fields ----

typedef struct OLD_GUN {
    f32 reach;
    i32 ammo;
    ENTITY_HANDLE target;
    f32 gone;
    char title[8];
} OLD_GUN;
YPROPERTY_STRUCT(OLD_GUN, ((OLD_GUN){.reach = 1, .title = "Gun"}), YPROPERTY_F32(OLD_GUN, reach, YPROP_ALL), YPROPERTY_I32(OLD_GUN, ammo, YPROP_ALL),
    YPROPERTY_ENTITY_HANDLE(OLD_GUN, target, YPROP_ALL), YPROPERTY_F32(OLD_GUN, gone, YPROP_ALL), YPROPERTY_STRING(OLD_GUN, title, YPROP_ALL));
typedef struct NEW_GUN {
    f64 added;
    ENTITY_HANDLE target;
    f32 ammo;
    f32 range;
    f32 title;
} NEW_GUN;
YPROPERTY_STRUCT(NEW_GUN, ((NEW_GUN){.added = 7, .range = 2}), YPROPERTY_F64(NEW_GUN, added, YPROP_ALL), YPROPERTY_ENTITY_HANDLE(NEW_GUN, target, YPROP_ALL),
    YPROPERTY_F32(NEW_GUN, ammo, YPROP_ALL), YPROPERTY_F32(NEW_GUN, range, YPROP_ALL, .old_name = "reach"), YPROPERTY_F32(NEW_GUN, title, YPROP_ALL));

static u8 reloaded(void) {
    SCENE scene = scene_begin();
    SCENE_TREE* tree = scene.tree;
    SCENE_UNDO* undo = scene.undo;
    const COMPONENT_DESC old_desc = {.name = "Gun", .size = sizeof(OLD_GUN), .alignment = _Alignof(OLD_GUN), .properties = YSTRUCT_OF(OLD_GUN)};
    const COMPONENT_DESC new_desc = {.name = "Gun", .size = sizeof(NEW_GUN), .alignment = _Alignof(NEW_GUN), .properties = YSTRUCT_OF(NEW_GUN)};
    const COMPONENT_ID gun = yworld_component_register(tree->world, &old_desc);
#define SET(field, type_name, value) expect_to_be_true(scene_undo_property_set(undo, E("Tree"), gun, yname_hash(field), &(type_name){value}))
    scene_undo_component_add(undo, E("Tree"), gun, &(OLD_GUN){.reach = 3, .ammo = 4, .target = E("House"), .gone = 5, .title = "Big"});
    SET("reach", f32, 30);
    SET("gone", f32, 50);
    expect_to_be_true(scene_undo_property_set(undo, E("Tree"), gun, yname_hash("title"), "Small\0\0"));
    SET("ammo", i32, 40);
    expect_to_be_true(scene_undo_property_set(undo, E("Tree"), gun, yname_hash("target"), &(ENTITY_HANDLE){0}));
    scene_undo_despawn(undo, E("House"));
    scene_undo_despawn(undo, E("Tree"));
    expect_to_be_true(yworld_component_register(tree->world, &new_desc) == gun);

    yundo_undo(scene.journal);
#define GUN ((const NEW_GUN*)yworld_get(tree->world, E("Tree"), gun))
    expect_to_be_true(GUN->added == 7 && GUN->ammo == 40 && GUN->range == 30 && GUN->title == 0);
    yundo_undo(scene.journal);
    expect_to_be_true(yundo_undo(scene.journal) && same(GUN->target, E("House")));
    expect_to_be_true(yundo_undo(scene.journal) && GUN->ammo == 4);
    // The text is a number now, and one field is gone: they are passed over.
    expect_to_be_true(yundo_undo(scene.journal) && GUN->range == 3 && GUN->title == 0 && GUN->added == 7);
    expect_to_be_true(yundo_undo(scene.journal) && !GUN && !yundo_undo(scene.journal) && is_written_as(tree, scene.level, level_text));
    expect_to_be_true(yundo_redo(scene.journal) && GUN->range == 3 && GUN->ammo == 4 && same(GUN->target, E("House")));
    expect_to_be_true(yundo_redo(scene.journal) && GUN->range == 30 && yundo_redo(scene.journal) && GUN->ammo == 40);
    // And back to the first one.
    yworld_component_register(tree->world, &old_desc);
    expect_to_be_true(yundo_undo(scene.journal) && ((const OLD_GUN*)yworld_get(tree->world, E("Tree"), gun))->ammo == 4);
    while (yundo_redo(scene.journal)) {}
    expect_to_be_true(has_names(tree, scene.level, "Level(Guard(Lamp Arm(Hand) Tail))"));
    while (yundo_undo(scene.journal)) {}
    expect_to_be_true(is_written_as(tree, scene.level, level_text));

    // While something is dragged: what was watched isn't comparable anymore.
    scene_undo_component_add(undo, E("Tree"), gun, 0);
    yundo_group_begin(scene.journal, "Drag");
    scene_undo_watch(undo, E("Tree"));
    yworld_component_register(tree->world, &new_desc);
    yundo_group_end(scene.journal);
    expect_to_be_true(!yundo_undo(scene.journal) && !yundo_is_saved(scene.journal));
    scene_end(&scene);
    return true;
}

// ---- Without memory ----

#define ACTIONS 13

static b8 action(SCENE_UNDO* undo, ENTITY_HANDLE level, u32 which) {
    SCENE_TREE* tree = scene_undo_tree(undo);
    YUNDO* journal = scene_undo_journal(undo);
    const SCENE scene = {.tree = tree, .level = level};
    const COMPONENT_ID follow = type(tree, "FOLLOW"), burning = type(tree, "Burning");
    switch (which) {
        case 0: return scene_undo_property_set(undo, E("Lamp"), tree->point_light, yname_hash("range"), &(f32){9});
        case 1: return scene_undo_property_set(undo, E("House"), follow, yname_hash("target"), &(ENTITY_HANDLE){E("Door").index, E("Door").generation});
        case 2: return scene_undo_component_add(undo, E("Door"), follow, &(FOLLOW){.target = E("Lamp"), .friends = {.count = 1, .items = {E("Tree")}}});
        case 3: return scene_undo_component_add(undo, E("Tree"), burning, 0);
        case 4: return scene_undo_despawn(undo, E("Arm"));
        case 5: return scene_undo_parent_set_before(undo, E("Tree"), E("House"), E("Door"));
        case 6: return scene_undo_property_revert(undo, level, E("Lamp"), tree->point_light, yname_hash("range"));
        case 7: return scene_undo_instance_revert(undo, level, E("Guard"));
        case 8: return scene_undo_component_remove(undo, E("House"), follow);
        case 9: {
            const ENTITY_HANDLE added = scene_file_load(tree, ENEMY, E("Door"));
            if (!entity_handle_is_valid(added)) return false;
            if (scene_undo_spawned(undo, added)) return true;
            ((LIMITED_MEMORY*)yworld_storage(tree->world)->memory.allocator.context)->left = -1;
            yworld_despawn(tree->world, added);
            return false;
        }
        case 10: return scene_undo_despawn(undo, E("House"));
        case 11: return scene_undo_component_revert(undo, level, E("Lamp"), burning) || yworld_has(tree->world, E("Lamp"), burning);
        case 12: {
            yundo_group_begin(journal, "Own");
            const b8 ok = scene_undo_watch(undo, E("Lamp"));
            if (ok) ((POINT_LIGHT_COMP*)yworld_get(tree->world, E("Lamp"), tree->point_light))->range += 1;
            if (ok && yundo_group_cancel(journal)) return true;
            if (ok) {
                // There was none to compare. Then the values stay, and everything before is forgotten.
                ((POINT_LIGHT_COMP*)yworld_get(tree->world, E("Lamp"), tree->point_light))->range -= 1;
                return false;
            }
            yundo_group_end(journal);
            return false;
        }
    }
    return true;
}

// `fails_once`: only one allocation, and not all after it.
static void* failing_allocate(void* context, u64 size, u64 alignment, u8 tag) {
    LIMITED_MEMORY* memory = context;
    if (memory->left == 0) {
        memory->left = -1;
        return 0;
    }
    return limited_allocate(context, size, alignment, tag);
}

static char* text_now(SCENE_TREE* tree, ENTITY_HANDLE level, LIMITED_MEMORY* memory) {
    const i32 left = memory->left;
    memory->left = -1;
    char* text = scene_file_write(tree, level, 0);
    memory->left = left;
    return text;
}

static b8 out_of_memory_round(b8 fails_once, i32 allowed, b8* out_is_finished) {
    const ALLOCATOR_VTABLE vtable = {.allocate = fails_once ? failing_allocate : limited_allocate, .free = limited_free};
    LIMITED_MEMORY memory = {.left = -1};
    const ALLOCATOR allocator = {.vtable = &vtable, .context = &memory};
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.allocator = allocator});
    yworld_component_register(tree->world, &COMPONENT_DESC_OF(FOLLOW, .properties = YSTRUCT_OF(FOLLOW)));
    yworld_component_register(tree->world, &COMPONENT_DESC_TAG(Burning));
    YUNDO* journal = yundo_create(&(YUNDO_CONFIG){.allocator = allocator});
    SCENE_UNDO* undo = scene_undo_create(tree, journal);
    const ENTITY_HANDLE level = scene_file_read(tree, level_text, strlen(level_text), "test", NONE);
    char* texts[ACTIONS + 1] = {text_now(tree, level, &memory)};
    b8 ok = strcmp(texts[0], level_text) == 0;
    b8 has_failed = false;
    memory.left = allowed;
    u32 done = 0, first = 0;
    for (; done < ACTIONS && ok; ++done) {
        b8 is_done = action(undo, level, done);
        const i32 left = memory.left;
        has_failed |= !is_done || (fails_once && left < 0);
        if (!is_done) {
            // As if nothing had happened. With memory it works.
            memory.left = -1;
            char* text = text_now(tree, level, &memory);
            if (done == 7 && strcmp(text, texts[done]) != 0) {
                // Without memory, not even going back was possible.
                yfree(text);
                yundo_undo(journal);
                text = text_now(tree, level, &memory);
            }
            ok = strcmp(text, texts[done]) == 0;
            if (!ok) printf("Action %u failed and left something (%d):\n%s\nbefore:\n%s\n", done, allowed, text, texts[done]);
            yfree(text);
            is_done = action(undo, level, done);
            ok = ok && is_done;
        }
        texts[done + 1] = text_now(tree, level, &memory);
        if (!yundo_undo_label(journal)) first = done + 1;
    }
    for (u32 round = 0; round < 2 && ok; ++round) {
        for (u32 is_redo = 0; is_redo < 2 && ok; ++is_redo) {
            while (ok) {
                const b8 is_end = is_redo ? !yundo_redo_label(journal) : !yundo_undo_label(journal);
                if (is_end) break;
                if (!(is_redo ? yundo_redo(journal) : yundo_undo(journal))) {
                    has_failed = true;
                    memory.left = -1;
                    ok = is_redo ? yundo_redo(journal) : yundo_undo(journal);
                    if (!ok) printf("It can't be %s with memory (%d).\n", is_redo ? "redone" : "undone", allowed);
                }
                has_failed |= fails_once && memory.left < 0;
            }
            char* text = text_now(tree, level, &memory);
            ok = ok && strcmp(text, texts[is_redo ? done : first]) == 0;
            if (!ok) printf("Not the same after %s (%d):\n%s\nexpected:\n%s\n", is_redo ? "redo" : "undo", allowed, text, texts[is_redo ? done : first]);
            yfree(text);
        }
    }
    *out_is_finished = !has_failed;
    for (u32 i = 0; i <= ACTIONS; ++i) {
        if (texts[i]) yfree(texts[i]);
    }
    memory.left = -1;
    scene_tree_destroy(tree);
    yundo_destroy(journal);
    return ok && memory.blocks == 0;
}

static u8 out_of_memory(void) {
    put(ENEMY, enemy);
    for (u32 fails_once = 0; fails_once < 2; ++fails_once) {
        b8 is_finished = false;
        i32 allowed = 0;
        for (; !is_finished; ++allowed) {
            expect_to_be_true(allowed < 5000);
            expect_to_be_true(out_of_memory_round(fails_once != 0, allowed, &is_finished));
        }
        expect_to_be_true(allowed > 100);
    }
    clean();
    return true;
}

// ---- Anything that can be done to two scenes ----

#define STEPS 24

typedef struct ROUND {
    SCENE_TREE* tree;
    YUNDO* journal;
    SCENE_UNDO* undo;
    ENTITY_HANDLE roots[2];
} ROUND;

static b8 is_root(const ROUND* round, ENTITY_HANDLE entity) {
    return entity_handle_equals(entity, round->roots[0]) || entity_handle_equals(entity, round->roots[1]);
}

static b8 change_anything(ROUND* round) {
    static const char* const names[] = {"Ann", "Bob", "Lamp", "Tail"};
    SCENE_TREE* tree = round->tree;
    SCENE_UNDO* undo = round->undo;
    YWORLD* world = tree->world;
    const COMPONENT_ID follow = type(tree, "FOLLOW"), burning = type(tree, "Burning");
    const ENTITY_HANDLE document = round->roots[any(3) == 0];
    const ENTITY_HANDLE entity = any_entity(tree, document), other = any_entity(tree, round->roots[any(3) == 0]);
    const f32 number = (f32)any(4);
    FOLLOW* value = yworld_get(world, entity, follow);
    switch (any(20)) {
        case 0: scene_undo_property_set(undo, entity, tree->point_light, yname_hash("range"), &number); break;
        case 1: scene_undo_property_set(undo, entity, follow, yname_hash("speed"), &number); break;
        case 2: scene_undo_property_set(undo, entity, follow, yname_hash("target"), &other); break;
        case 3: if (value && scene_undo_watch(undo, entity)) value->arm = (ARM){number, other}; break;
        case 4: if (value && scene_undo_watch(undo, entity)) value->friends.count = any(5); break;
        case 5: if (value && scene_undo_watch(undo, entity)) value->friends.items[any(4)] = other; break;
        case 6: scene_undo_component_add(undo, entity, any(2) ? burning : follow, 0); break;
        case 7: scene_undo_component_remove(undo, entity, any(2) ? burning : any(2) ? follow : tree->point_light); break;
        case 8: {
            const NAME_COMP name = {yname_create(names[any(4)])};
            if (any(4)) scene_undo_component_add(undo, entity, tree->name, &name);
            else scene_undo_component_remove(undo, entity, tree->name);
            break;
        }
        case 9: if (!is_root(round, entity)) scene_undo_parent_set(undo, entity, other); break;
        case 10: {
            const HIERARCHY_COMP* links = yworld_get(world, other, tree->hierarchy);
            if (links && !is_root(round, entity) && !is_root(round, other)) scene_undo_parent_set_before(undo, entity, links->parent, other);
            break;
        }
        case 11: if (!is_root(round, entity)) scene_undo_despawn(undo, entity); break;
        case 12: scene_undo_spawned(undo, spawn_named(tree, names[any(4)], entity)); break;
        case 13: if (count_of(tree, document) < 40) scene_undo_spawned(undo, scene_file_load(tree, any(2) ? ENEMY : BOSS, entity)); break;
        case 14:
        case 15: {
            const ENTITY_HANDLE instance = scene_instance_root(tree, document, entity);
            if (entity_handle_is_valid(instance)) return scene_undo_instance_revert(undo, document, instance);
            break;
        }
        case 16: scene_undo_property_revert(undo, document, entity, any(2) ? follow : tree->transform, yname_hash(any(2) ? "target" : "position")); break;
        case 17: scene_undo_component_revert(undo, document, entity, any(2) ? follow : any(2) ? burning : tree->point_light); break;
        case 18: if (scene_undo_watch(undo, entity)) yworld_remove(world, entity, any(2) ? follow : tree->transform); break;
        case 19: if (scene_undo_watch(undo, entity)) yworld_add(world, entity, any(2) ? tree->point_light : burning, 0); break;
    }
    return true;
}

typedef struct TEXTS {
    char* of[2];
} TEXTS;

static TEXTS texts_write(ROUND* round) {
    TEXTS texts;
    for (u32 i = 0; i < 2; ++i) texts.of[i] = scene_file_write(round->tree, round->roots[i], 0);
    return texts;
}

static void texts_free(TEXTS* texts) {
    for (u32 i = 0; i < 2; ++i) {
        if (texts->of[i]) yfree(texts->of[i]);
        texts->of[i] = 0;
    }
}

static b8 texts_are(ROUND* round, const TEXTS* expected, const char* when, u32 seed) {
    TEXTS now = texts_write(round);
    b8 ok = true;
    for (u32 i = 0; i < 2 && ok; ++i) {
        ok = now.of[i] && expected->of[i] && strcmp(now.of[i], expected->of[i]) == 0;
        if (!ok) printf("Not the same %s (seed %u, scene %u):\n%s\nexpected:\n%s\n", when, seed, i, now.of[i] ? now.of[i] : "", expected->of[i] ? expected->of[i] : "");
    }
    texts_free(&now);
    return ok;
}

// The state that the journal is in: the number of its last change is the label.
static u32 step_now(const ROUND* round) {
    const char* label = yundo_undo_label(round->journal);
    u32 step = 0;
    for (; label && *label; ++label) step = step * 10 + (u32)(*label - '0');
    return step;
}

// `writes`: 0: only at both ends, 1: after each change, 2: also saves files, and forgets the oldest changes.
static b8 random_round(u32 seed, u32 writes) {
    random_state = seed;
    put(ENEMY, enemy);
    put(BOSS, HEAD(BOSS_ID) EXT(ENEMY_ID, ENEMY) "\n[entity id=\"1\" instance=@ext(1) name=\"Boss\"]\n\n[entity id=\"1/2\"]\nPointLight = { range = 9.0 }\n\n[entity id=\"2\" name=\"Crown\" parent=\"1/4\"]\nFOLLOW = { target = @entity(1/5) }\n");
    ROUND round = {.tree = tree_create(), .journal = yundo_create(&(YUNDO_CONFIG){.max_bytes = writes == 2 ? 12000 : 0})};
    SCENE_TREE* tree = round.tree;
    round.undo = scene_undo_create(tree, round.journal);
    round.roots[0] = scene_file_read(tree, level_text, strlen(level_text), "test", NONE);
    round.roots[1] = spawn_named(tree, "Other", NONE);
    scene_file_load(tree, BOSS, round.roots[1]);
    TEXTS texts[STEPS + 1] = {texts_write(&round)};
    b8 ok = true;
    for (u32 step = 1; step <= STEPS && ok; ++step) {
        char label[16];
        snprintf(label, sizeof(label), "%u", step);
        yundo_group_begin(round.journal, label);
        for (u32 i = any(5) + 1; i && ok; --i) {
            const b8 is_inner = any(4) == 0;
            if (is_inner) yundo_group_begin(round.journal, 0);
            ok = change_anything(&round);
            if (is_inner && any(2)) ok = change_anything(&round) && ok;
            if (is_inner && any(2)) {
                const b8 is_lost = yundo_is_lost(round.journal);
                ok = ok && yundo_group_cancel(round.journal) == !is_lost;
            } else if (is_inner) {
                yundo_group_end(round.journal);
            }
        }
        const b8 is_lost = yundo_is_lost(round.journal);
        const b8 is_cancelled = !is_lost && any(5) == 0;
        if (is_cancelled) {
            ok = ok && yundo_group_cancel(round.journal);
        } else {
            yundo_group_end(round.journal);
        }
        if (!writes) continue;
        if (is_lost) {
            // From here on, this is the state without any changes.
            texts_free(&texts[0]);
            texts[0] = texts_write(&round);
            continue;
        }
        const u32 now = step_now(&round);
        // After the oldest changes were forgotten, the state before the first one is another one.
        if (is_cancelled || now != step) {
            if (now) ok = ok && texts_are(&round, &texts[now], "after a cancelled or empty group", seed);
        } else {
            texts[step] = texts_write(&round);
        }
        if (writes == 2 && any(4) == 0) {
            ok = ok && scene_file_save(tree, round.roots[0], LEVEL, 0);
            yundo_saved_set(round.journal);
            if (now) ok = ok && texts_are(&round, &texts[now], "after saving", seed) && yundo_is_saved(round.journal);
        }
        for (u32 i = any(8); i && ok; --i) {
            const b8 is_changed = any(2) ? yundo_undo(round.journal) : yundo_redo(round.journal);
            const u32 at = step_now(&round);
            if (at && is_changed) ok = texts_are(&round, &texts[at], "after undo or redo", seed);
        }
    }
    // All the way, twice. Without writing in between, the last state is only known now.
    while (yundo_redo(round.journal)) {}
    TEXTS end = texts_write(&round);
    const u32 last = step_now(&round);
    for (u32 i = 0; i < 2 && ok; ++i) {
        while (yundo_undo(round.journal)) {}
        if (writes != 2) ok = texts_are(&round, &texts[0], "after undoing all", seed);
        while (yundo_redo(round.journal)) {}
        // With a small limit, what undoing has to keep can push out the last ones that could be redone.
        const u32 at = step_now(&round);
        if (at == last) ok = ok && texts_are(&round, &end, "after redoing all", seed);
        else ok = ok && writes == 2 && (!at || texts_are(&round, &texts[at], "after redoing what is left", seed));
    }
    texts_free(&end);
    for (u32 i = 0; i <= STEPS; ++i) texts_free(&texts[i]);
    if (any(2)) {
        scene_tree_destroy(tree);
        yundo_destroy(round.journal);
    } else {
        scene_undo_destroy(round.undo);
        yundo_destroy(round.journal);
        scene_tree_destroy(tree);
    }
    clean();
    return ok;
}

static u8 anything(void) {
    expect_to_be_true(yname_system_init());  // Unless it runs already.
    const char* const names[] = {"Ann", "Bob"};
    for (u32 i = 0; i < 2; ++i) yname_create(names[i]);
    for (u32 i = RANDOM_FIRST; i < RANDOM_FIRST + RANDOM_ROUNDS; ++i) expect_to_be_true(random_round(i * 7919 + 1, i % 3));
    return true;
}

static u32 times_in(const char* text, const char* part) {
    u32 count = 0;
    for (const char* at = text; (at = strstr(at, part)); at += strlen(part)) ++count;
    return count;
}

// A scene with copies in it is the same after saving and loading it.
static b8 can_be_saved(SCENE* scene) {
    char* text = scene_file_write(scene->tree, scene->level, 0);
    SCENE_TREE* other = tree_create();
    const ENTITY_HANDLE level = scene_file_read(other, text, strlen(text), "saved", NONE);
    const b8 ok = entity_handle_is_valid(level) && is_written_as(other, level, text);
    scene_tree_destroy(other);
    yfree(text);
    return ok;
}

static u8 copies(void) {
    expect_to_be_true(yname_system_init());  // Unless it runs already.
    SCENE scene = scene_begin();
    SCENE_TREE* tree = scene.tree;
    const COMPONENT_ID follow = type(tree, "FOLLOW");
    const ENTITY_HANDLE guard = E("Guard"), house = E("House"), lamp = E("Lamp"), wood = E("Tree");
    ENTITY_HANDLE pasted[3];

    // Two that refer to each other. The door comes with its house, and the order is that of the scene.
    SCENE_COPY* copy = scene_copy_create(tree, scene.level, (ENTITY_HANDLE[]){E("Door"), house, guard}, 3);
    expect_should_be(2, scene_copy_count(copy));
    expect_to_be_true(is_written_as(tree, scene.level, level_text));
    for (u32 round = 0; round < 2; ++round) {
        yundo_group_begin(scene.journal, "Paste");
        expect_to_be_true(scene_copy_paste(copy, tree, scene.level, wood, pasted));
        expect_to_be_true(scene_undo_spawned(scene.undo, pasted[0]) && scene_undo_spawned(scene.undo, pasted[1]));
        yundo_group_end(scene.journal);
        const FOLLOW* follows = yworld_get(tree->world, pasted[1], follow);
        expect_to_be_true(entity_handle_equals(follows->target, pasted[0]) && follows->friends.count == 2);
        expect_to_be_true(!entity_handle_equals(follows->friends.items[0], lamp) && range_of(tree, follows->friends.items[0]) == 5.0f);
        expect_to_be_true(entity_handle_equals(((const HIERARCHY_COMP*)yworld_get(tree->world, pasted[1], tree->hierarchy))->next_sibling, wood));
    }
    char* text = scene_file_write(tree, scene.level, 0);
    // The other scene is still that, with what is different, and what nobody knows is there.
    expect_should_be(3, times_in(text, "instance=@ext(1)"));
    expect_should_be(3, times_in(text, "Plugin = { power = 3 }"));
    expect_should_be(3, times_in(text, "strange = 1"));
    // Also what it has for an entity that the other scene lost: "2/9", with the ID of each copy.
    expect_should_be(1, times_in(text, "id=\"2/9\""));
    expect_should_be(3, times_in(text, "/9\"]"));
    yfree(text);
    expect_to_be_true(can_be_saved(&scene));
    expect_to_be_true(yundo_undo(scene.journal) && goes_back(&scene, level_text));
    scene_copy_destroy(copy);

    // Only one of them: what it refers to stays, also after it was gone for a while.
    copy = scene_copy_create(tree, scene.level, &house, 1);
    expect_to_be_true(scene_undo_despawn(scene.undo, guard) && yundo_undo(scene.journal));
    expect_to_be_true(scene_copy_paste(copy, tree, scene.level, NONE, pasted));
    const FOLLOW* follows = yworld_get(tree->world, pasted[0], follow);
    expect_to_be_true(entity_handle_equals(follows->target, E("Guard")) && entity_handle_equals(follows->friends.items[0], E("Lamp")));
    expect_to_be_true(!entity_handle_equals(follows->friends.items[1], E("Door")) && yworld_is_alive(tree->world, follows->friends.items[1]));
    expect_to_be_true(can_be_saved(&scene));
    yworld_despawn(tree->world, pasted[0]);

    // A part of an instance is an entity of its own then.
    const ENTITY_HANDLE enemy_lamp = E("Lamp");
    SCENE_COPY* part = scene_copy_create(tree, scene.level, &enemy_lamp, 1);
    expect_to_be_true(is_written_as(tree, scene.level, level_text));
    expect_to_be_true(scene_copy_paste(part, tree, E("Door"), NONE, pasted) && range_of(tree, pasted[0]) == 5.0f);
    expect_to_be_true(can_be_saved(&scene));
    yworld_despawn(tree->world, pasted[0]);
    // All of the scene in itself.
    SCENE_COPY* all = scene_copy_create(tree, scene.level, &scene.level, 1);
    expect_to_be_true(scene_copy_paste(all, tree, E("Tree"), NONE, pasted) && can_be_saved(&scene));
    scene_copy_destroy(all);
    expect_to_be_true(!scene_copy_create(tree, scene.level, (ENTITY_HANDLE[]){NONE}, 1) && !scene_copy_create(tree, scene.level, 0, 0));

    // Into another tree, when this one is gone.
    scene_copy_tree_forget(copy);
    scene_copy_tree_forget(part);
    scene_end(&scene);
    put(ENEMY, enemy);
    SCENE other = {.tree = tree_create()};
    other.level = yworld_spawn(other.tree->world, 0, 0);
    expect_to_be_true(scene_copy_paste(copy, other.tree, other.level, NONE, pasted) && scene_copy_paste(part, other.tree, other.level, pasted[0], pasted + 1));
    follows = yworld_get(other.tree->world, pasted[0], type(other.tree, "FOLLOW"));
    expect_to_be_true(!entity_handle_is_valid(follows->target) && yworld_is_alive(other.tree->world, follows->friends.items[1]));
    expect_to_be_true(can_be_saved(&other));
    scene_copy_destroy(copy);
    scene_copy_destroy(part);
    scene_copy_destroy(0);
    scene_tree_destroy(other.tree);
    clean();
    return true;
}

void scene_undo_register_tests(void) {
    test_manager_register_test(copies, "Scene copies: pasting, references, other scenes and trees");
    test_manager_register_test(changes, "Scene undo: every kind of change");
    test_manager_register_test(removing, "Scene undo: removed entities come back");
    test_manager_register_test(other_scene, "Scene undo: things go to another scene and come back");
    test_manager_register_test(stays_small, "Scene undo: the memory stays the same");
    test_manager_register_test(too_large, "Scene undo: changes larger than the limit");
    test_manager_register_test(reloaded, "Scene undo: a component type gets other fields");
    test_manager_register_test(out_of_memory, "Scene undo: every allocation fails once");
    test_manager_register_test(anything, "Scene undo: whatever is done to two scenes, it goes back and forth");
}
