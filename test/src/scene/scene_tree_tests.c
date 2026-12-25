// The scene tree without anything drawn: parents, and moving with them. They run with the engine, and in the small
// programs of `zig build test-scene`. What is drawn is tested in test/scene/scene_sync_tests.c.

#include "scene_tree_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <math.h>
#include <math/transform.h>
#include <memory/yheap.h>
#include <renderer/camera.h>
#include <scene/scene_tree.h>
#include <string.h>

static const ENTITY_HANDLE NONE = {0, 0};

static ENTITY_HANDLE spawn_at(SCENE_TREE* tree, f32 x, f32 y, f32 z) {
    TRANSFORM_COMP transform = TRANSFORM_COMP_DEFAULT;
    transform.position = (Vector3){{{x, y, z}}};
    return yworld_spawn(tree->world, &(COMPONENT_VALUE){tree->transform, &transform}, 1);
}

static ENTITY_HANDLE spawn_below(SCENE_TREE* tree, ENTITY_HANDLE parent, f32 x) {
    const ENTITY_HANDLE entity = spawn_at(tree, x, 0, 0);
    scene_tree_parent_set(tree, entity, parent);
    return entity;
}

static const HIERARCHY_COMP* links_of(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    return yworld_get(tree->world, entity, tree->hierarchy);
}

static u32 depth_of(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    const HIERARCHY_COMP* links = links_of(tree, entity);
    return links ? links->depth : 0;
}

static f32 world_x(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    const WORLD_TRANSFORM_COMP* place = yworld_get(tree->world, entity, tree->world_transform);
    return place ? place->matrix.data[12] : NAN;
}

static b8 same(ENTITY_HANDLE a, ENTITY_HANDLE b) {
    return entity_handle_equals(a, b);
}

// Every link has its counterpart, and the depths are right.
static b8 links_are_right(SCENE_TREE* tree) {
    b8 ok = true;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->hierarchy}});
    while (yquery_next(&query)) {
        const HIERARCHY_COMP* links = yquery_column(&query, tree->hierarchy);
        for (u32 i = 0; i < query.count; ++i) {
            const HIERARCHY_COMP* parent = links_of(tree, links[i].parent);
            const HIERARCHY_COMP* next = links_of(tree, links[i].next_sibling);
            const HIERARCHY_COMP* prev = links_of(tree, links[i].prev_sibling);
            const HIERARCHY_COMP* first = links_of(tree, links[i].first_child);
            const HIERARCHY_COMP* last = links_of(tree, links[i].last_child);
            const ENTITY_HANDLE self = query.entities[i];
            ok = ok && (parent != 0) == entity_handle_is_valid(links[i].parent);
            ok = ok && links[i].depth == (parent ? parent->depth + 1 : 0);
            ok = ok && (next ? same(next->prev_sibling, self) && same(next->parent, links[i].parent) : !links[i].next_sibling.generation);
            ok = ok && (prev ? same(prev->next_sibling, self) && same(prev->parent, links[i].parent) : !links[i].prev_sibling.generation);
            ok = ok && (first ? same(first->parent, self) && !first->prev_sibling.generation : !links[i].first_child.generation);
            ok = ok && (last ? same(last->parent, self) && !last->next_sibling.generation : !links[i].last_child.generation);
            ok = ok && (first != 0) == (last != 0) && (parent || (!next && !prev));
        }
    }
    return ok;
}

// ---- The tree ----

static u8 parents_and_order(void) {
    SCENE_TREE* tree = scene_tree_create(0);
    expect_to_be_true(tree != 0);
    const ENTITY_HANDLE root = spawn_at(tree, 1, 0, 0);
    const ENTITY_HANDLE a = spawn_below(tree, root, 1), c = spawn_below(tree, root, 3), b = spawn_at(tree, 2, 0, 0);
    expect_to_be_true(scene_tree_parent_set_before(tree, b, root, c));
    const ENTITY_HANDLE below = spawn_below(tree, a, 4);
    expect_to_be_true(links_are_right(tree));

    const ENTITY_HANDLE order[] = {root, a, below, b, c};
    u32 count = 0;
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) {
        expect_to_be_true(count < 5 && same(entity, order[count]));
        ++count;
    }
    expect_should_be(5, count);
    // Only what is below, not the siblings.
    expect_to_be_true(same(scene_tree_next(tree, a, a), below));
    expect_to_be_false(entity_handle_is_valid(scene_tree_next(tree, a, below)));
    const ENTITY_HANDLE alone = spawn_at(tree, 0, 0, 0);
    expect_to_be_false(entity_handle_is_valid(scene_tree_next(tree, alone, alone)));

    // To the front, to the end, and before itself.
    expect_to_be_true(scene_tree_parent_set_before(tree, c, root, a));
    expect_to_be_true(same(links_of(tree, root)->first_child, c));
    expect_to_be_true(scene_tree_parent_set(tree, c, root));
    expect_to_be_true(same(links_of(tree, root)->last_child, c) && same(links_of(tree, root)->first_child, a));
    expect_to_be_true(scene_tree_parent_set_before(tree, b, root, b));
    expect_to_be_true(links_are_right(tree));
    // Not a child of that parent.
    expect_to_be_false(scene_tree_parent_set_before(tree, b, root, below));
    expect_to_be_false(scene_tree_parent_set_before(tree, b, NONE, a));

    // A root that never had anything to do with the tree stays without the component.
    expect_to_be_true(scene_tree_parent_set(tree, alone, NONE));
    expect_to_be_false(yworld_has(tree->world, alone, tree->hierarchy));
    expect_to_be_true(scene_tree_parent_set(tree, a, NONE));
    expect_should_be(0, depth_of(tree, a));
    expect_should_be(1, depth_of(tree, below));
    expect_to_be_true(links_are_right(tree));
    scene_tree_destroy(tree);
    return true;
}

static u8 no_circles(void) {
    SCENE_TREE* tree = scene_tree_create(0);
    ENTITY_HANDLE chain[50];
    chain[0] = spawn_at(tree, 1, 0, 0);
    for (u32 i = 1; i < 50; ++i) chain[i] = spawn_below(tree, chain[i - 1], 1);
    expect_should_be(49, depth_of(tree, chain[49]));
    expect_to_be_false(scene_tree_parent_set(tree, chain[3], chain[3]));
    expect_to_be_false(scene_tree_parent_set(tree, chain[0], chain[49]));
    expect_to_be_false(scene_tree_parent_set(tree, chain[10], chain[11]));
    expect_to_be_true(links_are_right(tree));
    expect_should_be(49, depth_of(tree, chain[49]));

    // Two changes that only make a circle together.
    const ENTITY_HANDLE a = spawn_at(tree, 0, 0, 0), b = spawn_at(tree, 0, 0, 0);
    expect_to_be_true(scene_tree_cmd_parent_set(tree, a, b));
    expect_to_be_true(scene_tree_cmd_parent_set(tree, b, a));
    yworld_flush(tree->world);
    expect_to_be_true(same(links_of(tree, a)->parent, b));
    expect_to_be_false(entity_handle_is_valid(links_of(tree, b)->parent));

    // With everything below it.
    expect_to_be_true(scene_tree_parent_set(tree, chain[25], chain[5]));
    expect_should_be(6 + 24, depth_of(tree, chain[49]));
    expect_should_be(24, depth_of(tree, chain[24]));
    expect_to_be_true(links_are_right(tree));
    scene_tree_destroy(tree);
    return true;
}

static u8 children_go_with_parent(void) {
    SCENE_TREE* tree = scene_tree_create(0);
    YWORLD* world = tree->world;
    for (u32 way = 0; way < 4; ++way) {
        const ENTITY_HANDLE root = spawn_at(tree, 0, 0, 0), a = spawn_below(tree, root, 0), b = spawn_below(tree, root, 0);
        const ENTITY_HANDLE below_a = spawn_below(tree, a, 0), below_b = spawn_below(tree, b, 0), other = spawn_at(tree, 0, 0, 0);
        const ENTITY_HANDLE late = spawn_at(tree, 0, 0, 0);
        if (way == 0) {
            expect_to_be_true(yworld_despawn(world, a));
        } else if (way == 1) {
            expect_to_be_true(yworld_despawn_now(world, a));
        } else if (way == 2) {
            YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {tree->hierarchy}});
            expect_to_be_true(yworld_despawn(world, a));
            // Too late for both: their parent is gone before.
            scene_tree_parent_set(tree, below_a, other);
            scene_tree_parent_set(tree, late, below_a);
            expect_to_be_true(yworld_is_alive(world, a) && yworld_is_alive(world, below_a));
            yquery_end(&query);
        } else {
            expect_to_be_true(yworld_cmd_despawn(world, a));
            scene_tree_cmd_parent_set(tree, below_a, other);
            scene_tree_cmd_parent_set(tree, late, below_a);
            expect_to_be_true(yworld_is_alive(world, below_a));
            expect_to_be_true(yworld_flush(world));
        }
        expect_to_be_false(yworld_is_alive(world, a));
        expect_to_be_false(yworld_is_alive(world, below_a));
        expect_to_be_true(yworld_is_alive(world, late) && depth_of(tree, late) == 0);
        expect_to_be_true(yworld_is_alive(world, b) && yworld_is_alive(world, below_b));
        expect_to_be_true(same(links_of(tree, root)->first_child, b) && same(links_of(tree, root)->last_child, b));
        expect_to_be_true(links_are_right(tree));

        // Another parent before: it stays.
        YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {tree->hierarchy}});
        scene_tree_parent_set(tree, below_b, other);
        yworld_despawn(world, root);
        yquery_end(&query);
        expect_to_be_false(yworld_is_alive(world, b));
        expect_to_be_true(yworld_is_alive(world, below_b) && same(links_of(tree, below_b)->parent, other));
        expect_to_be_true(links_are_right(tree));
    }

    // Without the component, but the entity stays.
    const ENTITY_HANDLE root = spawn_at(tree, 10, 0, 0), middle = spawn_below(tree, root, 1), leaf = spawn_below(tree, middle, 2);
    spawn_below(tree, leaf, 0);
    scene_tree_update(tree);
    expect_float_to_be(13.0f, world_x(tree, leaf));
    expect_to_be_true(yworld_remove(world, middle, tree->hierarchy));
    expect_to_be_true(yworld_is_alive(world, leaf) && depth_of(tree, leaf) == 0);
    expect_to_be_false(entity_handle_is_valid(links_of(tree, root)->first_child));
    expect_to_be_true(links_are_right(tree));
    scene_tree_update(tree);
    expect_float_to_be(2.0f, world_x(tree, leaf));
    expect_float_to_be(1.0f, world_x(tree, middle));

    // Many levels must not need a deep stack. Built from below, so that nobody has to go through all of them each time.
    ENTITY_HANDLE top = spawn_at(tree, 1, 0, 0);
    const ENTITY_HANDLE bottom = top;
    for (u32 i = 0; i < 3000; ++i) {
        const ENTITY_HANDLE next = spawn_at(tree, 1, 0, 0);
        expect_to_be_true(scene_tree_parent_set(tree, top, next));
        top = next;
    }
    scene_tree_update(tree);
    expect_should_be(3000, depth_of(tree, bottom));
    expect_float_to_be(3001.0f, world_x(tree, bottom));
    expect_to_be_true(yworld_despawn(world, top));
    expect_to_be_false(yworld_is_alive(world, bottom));
    scene_tree_destroy(tree);
    return true;
}

static u8 changes_in_queries(void) {
    SCENE_TREE* tree = scene_tree_create(0);
    YWORLD* world = tree->world;
    const ENTITY_HANDLE old = spawn_at(tree, 5, 0, 0);
    YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {tree->transform}});
    // Neither is alive yet.
    const ENTITY_HANDLE parent = spawn_at(tree, 1, 0, 0), child = spawn_at(tree, 2, 0, 0);
    expect_to_be_true(scene_tree_parent_set(tree, child, parent));
    expect_to_be_true(scene_tree_parent_set(tree, parent, old));
    expect_to_be_false(yworld_has(world, old, tree->hierarchy));
    scene_tree_update(tree);  // An error.
    expect_to_be_true(isnan(world_x(tree, old)));
    yquery_end(&query);
    expect_should_be(2, depth_of(tree, child));
    scene_tree_update(tree);
    expect_float_to_be(8.0f, world_x(tree, child));

    // One waits for the flush, so the change does too, and comes after both are there.
    const ENTITY_HANDLE late = yworld_cmd_spawn(world, &(COMPONENT_VALUE){tree->transform, 0}, 1);
    expect_to_be_true(scene_tree_parent_set(tree, late, child));
    expect_to_be_true(scene_tree_parent_set(tree, old, late));
    yworld_flush(world);
    expect_should_be(3, depth_of(tree, late));  // The second one would have been a circle.
    expect_should_be(0, depth_of(tree, old));

    expect_to_be_false(scene_tree_parent_set(tree, NONE, old));
    yworld_despawn(world, late);
    expect_to_be_false(scene_tree_parent_set(tree, late, old));
    expect_to_be_false(scene_tree_parent_set(tree, old, late));
    expect_to_be_true(links_are_right(tree));
    scene_tree_destroy(tree);
    return true;
}

// ---- Moving ----

static b8 matrices_equal(const Matrice4* a, const Matrice4* b) {
    for (u32 i = 0; i < 16; ++i) {
        if (fabsf(a->data[i] - b->data[i]) > 0.001f * (1.0f + fabsf(a->data[i]))) return false;
    }
    return true;
}

static u8 same_as_transform(void) {
    SCENE_TREE* tree = scene_tree_create(0);
    Transform expected[4];
    ENTITY_HANDLE entity = NONE;
    for (u32 i = 0; i < 4; ++i) {
        const f32 n = (f32)i;
        const TRANSFORM_COMP place = {
            .position = {{{1.0f + n, -2.0f, 3.0f * n}}},
            .rotation = {{{0.1f * n, 0.5f, -0.3f, 0.7f}}},  // Not of length 1.
            .scale = {{{1.0f, 2.0f + n, 0.5f}}},
        };
        expected[i] = transform_from_position_rotation_scale(place.position, place.rotation, place.scale);
        if (i) transform_parent_set(&expected[i], &expected[i - 1]);
        const ENTITY_HANDLE next = yworld_spawn(tree->world, &(COMPONENT_VALUE){tree->transform, &place}, 1);
        if (i) scene_tree_parent_set(tree, next, entity);
        entity = next;
        scene_tree_update(tree);
        const Matrice4 matrix = transform_world_get(&expected[i]);
        expect_to_be_true(matrices_equal(&matrix, &((WORLD_TRANSFORM_COMP*)yworld_get(tree->world, entity, tree->world_transform))->matrix));
    }
    scene_tree_destroy(tree);
    return true;
}

static void x_set(SCENE_TREE* tree, ENTITY_HANDLE entity, f32 x) {
    ((TRANSFORM_COMP*)yworld_get(tree->world, entity, tree->transform))->position.x = x;
    yworld_add(tree->world, entity, tree->dirty, 0);
}

static u8 moving(void) {
    SCENE_TREE* tree = scene_tree_create(0);
    YWORLD* world = tree->world;
    const ENTITY_HANDLE root = spawn_at(tree, 1, 0, 0), middle = spawn_below(tree, root, 10), leaf = spawn_below(tree, middle, 100);
    const ENTITY_HANDLE alone = spawn_at(tree, 7, 0, 0);
    scene_tree_update(tree);
    expect_float_to_be(111.0f, world_x(tree, leaf));
    expect_float_to_be(7.0f, world_x(tree, alone));
    expect_to_be_false(yworld_has(world, leaf, tree->dirty));

    x_set(tree, root, 2);
    x_set(tree, alone, 8);
    scene_tree_update(tree);
    expect_float_to_be(112.0f, world_x(tree, leaf));
    expect_float_to_be(8.0f, world_x(tree, alone));
    // Without the tag nobody notices.
    ((TRANSFORM_COMP*)yworld_get(world, root, tree->transform))->position.x = 50;
    scene_tree_update(tree);
    expect_float_to_be(112.0f, world_x(tree, leaf));
    // With another value it isn't needed.
    TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
    place.position.x = 3;
    yworld_add(world, root, tree->transform, &place);
    scene_tree_update(tree);
    expect_float_to_be(113.0f, world_x(tree, leaf));

    // Without a Transform in the middle, and with it again.
    yworld_remove(world, middle, tree->transform);
    scene_tree_update(tree);
    expect_to_be_true(isnan(world_x(tree, middle)));
    expect_float_to_be(103.0f, world_x(tree, leaf));
    x_set(tree, root, 4);
    scene_tree_update(tree);
    expect_float_to_be(104.0f, world_x(tree, leaf));
    place.position.x = 20;
    yworld_add(world, middle, tree->transform, &place);
    scene_tree_update(tree);
    expect_float_to_be(124.0f, world_x(tree, leaf));

    // To another parent. The Transform stays.
    scene_tree_parent_set(tree, leaf, alone);
    scene_tree_update(tree);
    expect_float_to_be(108.0f, world_x(tree, leaf));

    // Spawned with it, and a whole group at once.
    const ENTITY_HANDLE ready = yworld_spawn(world, (COMPONENT_VALUE[]){{tree->transform, &place}, {tree->world_transform, 0}}, 2);
    scene_tree_update(tree);
    expect_float_to_be(20.0f, world_x(tree, ready));
    YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {tree->transform}});
    while (yquery_next(&query)) {
        TRANSFORM_COMP* places = yquery_column(&query, tree->transform);
        for (u32 i = 0; i < query.count; ++i) places[i].position.x += 1;
        yquery_tag_add(&query, tree->dirty);
    }
    scene_tree_update(tree);
    expect_float_to_be(21.0f, world_x(tree, ready));
    expect_float_to_be(9.0f + 101.0f, world_x(tree, leaf));
    scene_tree_destroy(tree);
    return true;
}

#define RANDOM_COUNT 150

// Every update has to give what working out each entity from its root would.
static u8 random_changes(void) {
    SCENE_TREE* tree = scene_tree_create(0);
    YWORLD* world = tree->world;
    static ENTITY_HANDLE entities[RANDOM_COUNT];
    memset(entities, 0, sizeof(entities));
    u32 seed = 7;
#define RANDOM(n) (seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5, seed % (n))
    for (u32 round = 0; round < 1500; ++round) {
        const b8 in_query = RANDOM(4) == 0;
        YQUERY query = {0};
        if (in_query) query = yquery_begin(world, &(YQUERY_DESC){.with = {tree->transform}});
        for (u32 change = RANDOM(8); change > 0; --change) {
            const u32 at = RANDOM(RANDOM_COUNT);
            const ENTITY_HANDLE entity = entities[at], other = entities[RANDOM(RANDOM_COUNT)];
            const b8 is_alive = yworld_is_alive(world, entity);
            if (!is_alive) {
                if (!in_query) entities[at] = spawn_at(tree, (f32)RANDOM(100), 0, 0);
                continue;
            }
            switch (RANDOM(8)) {
                case 0: yworld_despawn(world, entity); break;
                case 1: scene_tree_parent_set(tree, entity, NONE); break;
                case 2: yworld_remove(world, entity, tree->transform); break;
                case 3: {
                    TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
                    place.position.x = (f32)RANDOM(100);
                    yworld_add(world, entity, tree->transform, &place);
                } break;
                case 4:
                    if (yworld_has(world, entity, tree->transform)) x_set(tree, entity, (f32)RANDOM(100));
                    break;
                default: scene_tree_parent_set(tree, entity, other); break;
            }
        }
        if (in_query) yquery_end(&query);
        expect_to_be_true(links_are_right(tree));
        scene_tree_update(tree);
        for (u32 i = 0; i < RANDOM_COUNT; ++i) {
            const TRANSFORM_COMP* place = yworld_get(world, entities[i], tree->transform);
            if (!place) {
                expect_to_be_true(isnan(world_x(tree, entities[i])));
                continue;
            }
            f32 x = place->position.x;
            const HIERARCHY_COMP* links = links_of(tree, entities[i]);
            for (ENTITY_HANDLE above = links ? links->parent : NONE; entity_handle_is_valid(above); above = links_of(tree, above)->parent) {
                const TRANSFORM_COMP* above_place = yworld_get(world, above, tree->transform);
                if (above_place) x += above_place->position.x;
            }
            expect_float_to_be(x, world_x(tree, entities[i]));
        }
    }
    scene_tree_destroy(tree);
    return true;
}

// ---- Cameras ----

static u8 camera_follows(void) {
    Camera camera = camera_create(), expected = camera_create();
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.camera = &camera});
    camera_position_set(&camera, (Vector3){{{9, 9, 9}}});
    scene_tree_update(tree);
    expect_float_to_be(9.0f, camera.position.x);  // Nothing to follow.

    const ENTITY_HANDLE car = spawn_at(tree, 10, 0, 0);
    CAMERA_COMP lens = CAMERA_COMP_DEFAULT;
    lens.fov_degrees = 60.0f;
    const ENTITY_HANDLE entity = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->camera, &lens}}, 2);
    scene_tree_parent_set(tree, entity, car);
    // The view has to be the inverse of where the entity is, whatever the angles, also straight up and down.
    for (u32 i = 0; i < 9 * 9; ++i) {
        const f32 x = ((f32)(i % 9) - 4.0f) * 0.39269908f, y = ((f32)(i / 9) - 4.0f) * 0.39269908f;
        TRANSFORM_COMP* place = yworld_get(tree->world, entity, tree->transform);
        place->position = (Vector3){{{1, 2, 3}}};
        place->rotation = Quaternion_multiply(Quaternion_from_axis_angle((Vector3){{{1, 0, 0}}}, x, false), Quaternion_from_axis_angle((Vector3){{{0, 1, 0}}}, y, false));
        yworld_add(tree->world, entity, tree->dirty, 0);
        scene_tree_update(tree);
        const Matrice4 view = camera_view_get(&camera);
        const Matrice4 both = Matrice4_multiply(((WORLD_TRANSFORM_COMP*)yworld_get(tree->world, entity, tree->world_transform))->matrix, view);
        const Matrice4 identity = Matrice4_identity();
        expect_to_be_true(matrices_equal(&identity, &both));
    }
    expect_float_to_be(11.0f, camera.position.x);
    expect_float_to_be(deg_to_rad(60.0f), camera.fov);
    // As it was before cameras had a lens.
    const Matrice4 projection = camera_projection_get(&expected, 1.5f), before = Matrice4_perspective(deg_to_rad(45.0f), 1.5f, 0.1f, 1000.0f);
    expect_to_be_true(memcmp(&projection, &before, sizeof(before)) == 0);

    // The program can move it as long as the entity stays where it is.
    camera_position_set(&camera, (Vector3){{{0, 0, 0}}});
    scene_tree_update(tree);
    expect_float_to_be(0.0f, camera.position.x);
    x_set(tree, car, 20);
    scene_tree_update(tree);
    expect_float_to_be(21.0f, camera.position.x);

    // A second one takes over when the first isn't active.
    const ENTITY_HANDLE second = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->camera, 0}}, 2);
    scene_tree_update(tree);
    expect_float_to_be(21.0f, camera.position.x);
    lens.is_active = false;
    yworld_add(tree->world, entity, tree->camera, &lens);
    scene_tree_update(tree);
    expect_float_to_be(0.0f, camera.position.x);
    expect_float_to_be(deg_to_rad(45.0f), camera.fov);
    yworld_despawn(tree->world, second);
    scene_tree_update(tree);
    scene_tree_destroy(tree);
    return true;
}

// ---- Memory ----

static u8 steady_and_separate(void) {
    YHEAP heaps[2];
    SCENE_TREE* trees[2];
    ENTITY_HANDLE roots[2], leaves[2];
    for (u32 i = 0; i < 2; ++i) {
        expect_to_be_true(yheap_create(&(YHEAP_CONFIG){.name = "tree", .initial_size = MEBIBYTES(4)}, &heaps[i]));
        trees[i] = scene_tree_create(&(SCENE_TREE_CONFIG){.allocator = allocator_yheap(&heaps[i], 0)});
        expect_to_be_true(trees[i] != 0);
        roots[i] = spawn_at(trees[i], (f32)i * 100.0f, 0, 0);
        ENTITY_HANDLE parent = roots[i];
        for (u32 k = 0; k < 2000; ++k) {
            leaves[i] = spawn_below(trees[i], parent, 1);
            if (k % 100 == 0) parent = leaves[i];
        }
    }
    for (u32 round = 0; round < 20; ++round) {
        if (round == 4) {
            yheap_lock(&heaps[0], true);
            yheap_lock(&heaps[1], true);
        }
        for (u32 i = 0; i < 2; ++i) {
            SCENE_TREE* tree = trees[i];
            x_set(tree, roots[i], (f32)i * 100.0f + (f32)round);
            // Something new, something gone, another parent.
            const ENTITY_HANDLE entity = spawn_below(tree, leaves[i], 1);
            scene_tree_update(tree);
            expect_float_to_be((f32)i * 100.0f + (f32)round + 21.0f, world_x(tree, leaves[i]));
            scene_tree_parent_set(tree, entity, roots[i]);
            scene_tree_update(tree);
            expect_float_to_be((f32)i * 100.0f + (f32)round + 1.0f, world_x(tree, entity));
            yworld_despawn(tree->world, entity);
        }
    }
    for (u32 i = 0; i < 2; ++i) {
        YHEAP_STATS stats;
        yheap_lock(&heaps[i], false);
        scene_tree_destroy(trees[i]);
        yheap_stats(&heaps[i], &stats);
        expect_should_be(0, stats.used);
        yheap_destroy(&heaps[i]);
    }
    return true;
}

typedef struct LIMITED_MEMORY {
    u32 blocks;
    i32 left;
} LIMITED_MEMORY;

static void* limited_allocate(void* context, u64 size, u64 alignment, u8 tag) {
    LIMITED_MEMORY* memory = context;
    if (memory->left == 0) return 0;
    --memory->left;
    void* block = yallocate_aligned(size, (u16)alignment, (E_MEMORY_TAG)tag);
    if (block) ++memory->blocks;
    return block;
}

static void limited_free(void* context, void* block, u64 size) {
    (void)size;
    --((LIMITED_MEMORY*)context)->blocks;
    yfree(block);
}

// Each allocation fails once. Afterwards there is enough again, and everything has to be right.
static u8 out_of_memory(void) {
    static const ALLOCATOR_VTABLE vtable = {.allocate = limited_allocate, .free = limited_free};
    b8 is_finished = false;
    for (i32 allowed = 0; !is_finished; ++allowed) {
        expect_to_be_true(allowed < 1000);
        LIMITED_MEMORY memory = {.left = allowed};
        SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.allocator = {.vtable = &vtable, .context = &memory}});
        if (tree) {
            ENTITY_HANDLE root = spawn_at(tree, 1, 0, 0), entities[40];
            for (u32 i = 0; i < 40; ++i) entities[i] = spawn_below(tree, i ? entities[i - 1] : root, 1);
            scene_tree_update(tree);
            yworld_despawn(tree->world, entities[20]);
            is_finished = memory.left > 0;
            memory.left = -1;
            expect_to_be_true(links_are_right(tree));
            scene_tree_update(tree);
            YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->hierarchy, tree->transform}});
            while (yquery_next(&query)) {
                const HIERARCHY_COMP* links = yquery_column(&query, tree->hierarchy);
                for (u32 i = 0; i < query.count; ++i) {
                    if (links_of(tree, root) && same(query.entities[i], root)) expect_float_to_be(1.0f, world_x(tree, root));
                    const f32 x = world_x(tree, query.entities[i]), above = links[i].depth ? world_x(tree, links[i].parent) : 0.0f;
                    expect_float_to_be(above + 1.0f, x);
                }
            }
            scene_tree_destroy(tree);
        }
        expect_should_be(0, memory.blocks);
    }
    return true;
}

void scene_tree_register_tests(void) {
    test_manager_register_test(parents_and_order, "Scene tree: parents and the order of children");
    test_manager_register_test(no_circles, "Scene tree: nothing can be below itself, and depths follow");
    test_manager_register_test(children_go_with_parent, "Scene tree: children are removed with their parent, also in queries and with yworld_cmd_");
    test_manager_register_test(changes_in_queries, "Scene tree: parents for entities that aren't alive yet");
    test_manager_register_test(same_as_transform, "Scene tree: matrices are those of Transform");
    test_manager_register_test(moving, "Scene tree: what moves, and what moves with it");
    test_manager_register_test(random_changes, "Scene tree: random changes");
    test_manager_register_test(camera_follows, "Scene tree: a camera follows its entity");
    test_manager_register_test(steady_and_separate, "Scene tree: nothing is allocated in steady use, two trees don't disturb each other");
    test_manager_register_test(out_of_memory, "Scene tree: running out of memory leaves the tree whole");
}
