#include "scene_switch.h"

#include "core/logger.h"
#include "math/ymath.h"
#include "scene_physics.h"

#define BODIES_MAX 64

typedef struct FOUND {
    AREA_SWITCH_COMP targets;
    b8 is_inside;
} FOUND;

static b8 is_same(ENTITY_HANDLE a, ENTITY_HANDLE b) {
    return a.index == b.index && a.generation == b.generation;
}

static b8 has_character(const SCENE_TREE* tree) {
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->character_controller}});
    const b8 result = yquery_next(&query);
    if (result) yquery_end(&query);
    return result;
}

static b8 character_is_inside(const SCENE_TREE* tree, const struct SCENE_PHYSICS* physics, ENTITY_HANDLE area) {
    ENTITY_HANDLE bodies[BODIES_MAX];
    const u32 count = scene_physics_area_bodies(physics, area, bodies, BODIES_MAX);
    for (u32 i = 0; i < count && i < BODIES_MAX; ++i) {
        if (yworld_has(tree->world, bodies[i], tree->character_controller)) return true;
    }
    return false;
}

static u32 switches_find(const SCENE_TREE* tree, const struct SCENE_PHYSICS* physics, FOUND found[SCENE_SWITCHES_MAX]) {
    static b8 has_warned = false;
    u32 count = 0;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->area_switch}});
    while (yquery_next(&query)) {
        const AREA_SWITCH_COMP* switches = yquery_column(&query, tree->area_switch);
        for (u32 i = 0; i < query.count; ++i) {
            if (count == SCENE_SWITCHES_MAX) {
                if (!has_warned) PRINT_WARNING("A scene has more than %u AreaSwitches. The others do nothing.", SCENE_SWITCHES_MAX);
                has_warned = true;
                continue;
            }
            found[count++] = (FOUND){switches[i], character_is_inside(tree, physics, query.entities[i])};
        }
    }
    return count;
}

static void target_switch(SCENE_TREE* tree, ENTITY_HANDLE target, const FOUND* found, u32 count) {
    if (!yworld_is_alive(tree->world, target)) return;
    b8 has_on = false, is_in_any = false, is_off = false;
    for (u32 i = 0; i < count; ++i) {
        if (is_same(found[i].targets.on_inside, target)) {
            has_on = true;
            is_in_any |= found[i].is_inside;
        }
        if (is_same(found[i].targets.off_inside, target)) is_off |= found[i].is_inside;
    }
    is_off |= has_on && !is_in_any;
    scene_tree_off_set(tree, target, is_off);
    if (is_off) yworld_add(tree->world, target, tree->switched_off, 0);
    else yworld_remove(tree->world, target, tree->switched_off);
}

// Those whose switch is gone, or names another one now. What the game's code switched off itself stays off.
static void left_ones_switch(SCENE_TREE* tree, const FOUND* found, u32 count) {
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->switched_off}});
    while (yquery_next(&query)) {
        for (u32 i = 0; i < query.count; ++i) {
            const ENTITY_HANDLE entity = query.entities[i];
            b8 is_target = false;
            for (u32 k = 0; k < count && !is_target; ++k) is_target = is_same(found[k].targets.on_inside, entity) || is_same(found[k].targets.off_inside, entity);
            if (is_target) continue;
            // Both wait until the query ends.
            scene_tree_off_set(tree, entity, false);
            yworld_remove(tree->world, entity, tree->switched_off);
        }
    }
}

static void all_switch(SCENE_TREE* tree, const FOUND* found, u32 count) {
    left_ones_switch(tree, found, count);
    for (u32 i = 0; i < count; ++i) {
        target_switch(tree, found[i].targets.on_inside, found, count);
        target_switch(tree, found[i].targets.off_inside, found, count);
    }
}

void scene_switches_update(SCENE_TREE* tree, const struct SCENE_PHYSICS* physics) {
    // Before the first step, nobody is in any area.
    if (!tree || !physics || !scene_physics_step_count(physics)) return;
    FOUND found[SCENE_SWITCHES_MAX];
    all_switch(tree, found, has_character(tree) ? switches_find(tree, physics, found) : 0);
}

// By its Collider, as nothing of the physics is there in an editor. Round shapes count as the box around them.
static b8 is_in_area(const SCENE_TREE* tree, ENTITY_HANDLE area, Vector3 point) {
    const COLLIDER_COMP* collider = yworld_get(tree->world, area, tree->collider);
    Matrice4 place;
    if (!collider || !scene_tree_world_matrix_get(tree, area, &place)) return false;
    Vector3 half = Vector3_multiply_scalar(collider->size, 0.5f);
    if (collider->shape != COLLIDER_BOX) half = (Vector3){{{collider->radius, collider->shape == COLLIDER_SPHERE ? collider->radius : collider->height * 0.5f, collider->radius}}};
    const Vector3 local = Vector3_sub(Vector3_transform(point, Matrice4_inverse(place)), collider->center);
    return yabs(local.x) <= half.x && yabs(local.y) <= half.y && yabs(local.z) <= half.z;
}

void scene_switches_effects_update(SCENE_TREE* tree, Vector3 eye) {
    if (!tree) return;
    FOUND found[SCENE_SWITCHES_MAX];
    u32 count = 0;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->area_switch, tree->trigger_area}});
    while (yquery_next(&query)) {
        const AREA_SWITCH_COMP* switches = yquery_column(&query, tree->area_switch);
        for (u32 i = 0; i < query.count; ++i) {
            FOUND one = {switches[i], is_in_area(tree, query.entities[i], eye)};
            if (!yworld_has(tree->world, one.targets.on_inside, tree->picture_effect)) one.targets.on_inside = ENTITY_HANDLE_INVALID;
            if (!yworld_has(tree->world, one.targets.off_inside, tree->picture_effect)) one.targets.off_inside = ENTITY_HANDLE_INVALID;
            if (count < SCENE_SWITCHES_MAX) found[count++] = one;
        }
    }
    all_switch(tree, found, count);
}
