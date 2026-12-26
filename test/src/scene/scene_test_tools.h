#pragma once
// For tests of scenes that refer to other scenes. FOLDER is the name of their files' folder: each test file has its own.

#include <core/ymemory.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <memory/allocator.h>
#include <scene/scene_file.h>
#include <stdio.h>
#include <string.h>

#define NONE ENTITY_HANDLE_INVALID
#define ENEMY FOLDER "://enemy.y_scene"
#define BOSS FOLDER "://boss.y_scene"
#define LEVEL FOLDER "://level.y_scene"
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

static inline void folder_make(void) {
    if (!folder[0]) {
        snprintf(folder, sizeof(folder), ".zig-cache/" FOLDER "-%016llx", (unsigned long long)asset_id_generate().lo);
        vfs_mount(FOLDER, folder, false);
    }
}

static inline SCENE_TREE* tree_create(void) {
    folder_make();
    SCENE_TREE* tree = scene_tree_create(0);
    yworld_component_register(tree->world, &COMPONENT_DESC_OF(FOLLOW, .properties = YSTRUCT_OF(FOLLOW)));
    yworld_component_register(tree->world, &COMPONENT_DESC_TAG(Burning));
    return tree;
}

static inline COMPONENT_ID type(const SCENE_TREE* tree, const char* name) {
    return yworld_component_find(tree->world, yname_hash(name));
}

static inline void put(const char* path, const char* text) {
    folder_make();
    filesystem_write_file(path, text, strlen(text));
}

static inline void clean(void) {
    const char* const paths[] = {ENEMY, BOSS, LEVEL};
    for (u32 i = 0; i < 3; ++i) {
        if (filesystem_exists(paths[i])) filesystem_remove(paths[i]);
    }
    if (folder[0]) remove(folder);  // It is empty now.
}

static inline b8 is_written_as(SCENE_TREE* tree, ENTITY_HANDLE root, const char* expected) {
    u64 length = 0;
    char* text = scene_file_write(tree, root, &length);
    const b8 ok = text && length == strlen(expected) && memcmp(text, expected, length) == 0;
    if (!ok) printf("expected:\n%s\nwritten:\n%.*s\n", expected, (int)length, text ? text : "");
    if (text) yfree(text);
    return ok;
}

// Loads a text and compares what is saved.
static inline b8 stays(const char* text) {
    SCENE_TREE* tree = tree_create();
    const ENTITY_HANDLE root = scene_file_read(tree, text, strlen(text), "test", NONE);
    const b8 ok = entity_handle_is_valid(root) && is_written_as(tree, root, text) && is_written_as(tree, root, text);
    scene_tree_destroy(tree);
    return ok;
}

static inline ENTITY_HANDLE named(const SCENE_TREE* tree, ENTITY_HANDLE root, const char* name) {
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) {
        const NAME_COMP* there = yworld_get(tree->world, entity, tree->name);
        if (there && strcmp(yname_string(there->name), name) == 0) return entity;
    }
    return NONE;
}

// The names of everything: "Enemy(Lamp Arm(Hand) Tail)".
static inline void names_write(const SCENE_TREE* tree, ENTITY_HANDLE entity, char* out) {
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

static inline b8 has_names(const SCENE_TREE* tree, ENTITY_HANDLE root, const char* expected) {
    char names[1024] = "";
    if (yworld_is_alive(tree->world, root)) names_write(tree, root, names);
    if (strcmp(names, expected) != 0) printf("expected: %s\nthere:    %s\n", expected, names);
    return strcmp(names, expected) == 0;
}

static inline b8 same(ENTITY_HANDLE a, ENTITY_HANDLE b) {
    return entity_handle_equals(a, b) && entity_handle_is_valid(a);
}

static inline f32 range_of(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    const POINT_LIGHT_COMP* light = yworld_get(tree->world, entity, tree->point_light);
    return light ? light->range : -1.0f;
}

static inline ENTITY_HANDLE spawn_named(SCENE_TREE* tree, const char* name, ENTITY_HANDLE parent) {
    const ENTITY_HANDLE entity = yworld_spawn(tree->world, &(COMPONENT_VALUE){tree->name, &(NAME_COMP){yname_create(name)}}, 1);
    scene_tree_parent_set(tree, entity, parent);
    return entity;
}

// An allocator without memory after `left` allocations. -1: never.
typedef struct LIMITED_MEMORY {
    u32 blocks;
    i32 left;
} LIMITED_MEMORY;

static inline void* limited_allocate(void* context, u64 size, u64 alignment, u8 tag) {
    LIMITED_MEMORY* memory = context;
    if (memory->left == 0) return 0;
    --memory->left;
    ++memory->blocks;
    return yallocate_aligned(size, (u16)alignment, (E_MEMORY_TAG)tag);
}

static inline void limited_free(void* context, void* block, u64 size) {
    (void)size;
    --((LIMITED_MEMORY*)context)->blocks;
    yfree(block);
}

// ---- Random numbers ----

static u32 random_state;

static inline u32 any(u32 count) {
    random_state = random_state * 1664525U + 1013904223U;
    return (random_state >> 8) % count;
}

static inline u32 count_of(const SCENE_TREE* tree, ENTITY_HANDLE root) {
    u32 count = 0;
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) ++count;
    return count;
}

static inline ENTITY_HANDLE any_entity(const SCENE_TREE* tree, ENTITY_HANDLE root) {
    ENTITY_HANDLE entity = root;
    for (u32 i = any(count_of(tree, root)); i; --i) entity = scene_tree_next(tree, root, entity);
    return entity;
}
