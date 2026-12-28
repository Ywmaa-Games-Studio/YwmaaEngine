#include "gem_run.h"

#include "core/yname.h"
#include "math/ymath.h"
#include "scene/scene_audio.h"

GAME_COMPONENTS components;

YPROPERTY_STRUCT(PLAYER, ((PLAYER){.speed = 5.0f, .jump_speed = 6.0f, .camera_distance = 6.0f}),
    YPROPERTY_F32(PLAYER, speed, YPROP_ALL, .tooltip = YHELP("In meters per second"), .min = 0.0, .max = 20.0),
    YPROPERTY_F32(PLAYER, jump_speed, YPROP_ALL, .tooltip = YHELP("In meters per second, upwards"), .min = 0.0, .max = 20.0),
    YPROPERTY_ENTITY_HANDLE(PLAYER, figure, YPROP_ALL, .tooltip = YHELP("The entity with the Animator, below this one")),
    YPROPERTY_ENTITY_HANDLE(PLAYER, camera, YPROP_ALL, .tooltip = YHELP("The camera that follows, below this one")),
    YPROPERTY_F32(PLAYER, camera_distance, YPROP_ALL, .tooltip = YHELP("In meters, if no wall is in the way"), .min = 1.0, .max = 20.0));
YPROPERTY_STRUCT(GEM, ((GEM){.points = 100}),
    YPROPERTY_I32(GEM, points, YPROP_ALL, .min = 0.0));
YPROPERTY_STRUCT(HAZARD, ((HAZARD){.push = 7.0f}),
    YPROPERTY_F32(HAZARD, push, YPROP_ALL, .tooltip = YHELP("How fast it throws the player away, in meters per second"), .min = 0.0));
YPROPERTY_STRUCT(MOVER, ((MOVER){.way = {{{3.0f, 0.0f, 0.0f}}}, .seconds = 4.0f}),
    YPROPERTY_VEC3(MOVER, way, YPROP_ALL | YPROP_WAY, .tooltip = YHELP("How far it goes from where it was put, in meters")),
    YPROPERTY_F32(MOVER, seconds, YPROP_ALL, .tooltip = YHELP("For the way there and back"), .min = 0.1),
    YPROPERTY_F32(MOVER, start, YPROP_ALL, .tooltip = YHELP("Where in this time it begins. 0.5: at the other end"), .min = 0.0, .max = 1.0));
YPROPERTY_STRUCT(SPINNER, ((SPINNER){.speed = 90.0f}),
    YPROPERTY_F32(SPINNER, speed, YPROP_ALL, .tooltip = YHELP("Degrees per second, around the upright axis"), .min = -720.0, .max = 720.0));

b8 components_register(struct YWORLD* world) {
    typedef struct GOAL GOAL;
    typedef struct CHECKPOINT CHECKPOINT;
    components.player = yworld_component_register(world, &COMPONENT_DESC_OF(PLAYER, .description = YHELP("The character that is played. It needs a CharacterController."), .properties = YSTRUCT_OF(PLAYER)));
    components.gem = yworld_component_register(world, &COMPONENT_DESC_OF(GEM, .description = YHELP("Has to be collected. It needs a TriggerArea, and is heard with its AudioSource."), .properties = YSTRUCT_OF(GEM)));
    components.hazard = yworld_component_register(world, &COMPONENT_DESC_OF(HAZARD, .description = YHELP("Costs a life. It needs a TriggerArea."), .properties = YSTRUCT_OF(HAZARD)));
    components.mover = yworld_component_register(world, &COMPONENT_DESC_OF(MOVER, .description = YHELP("Moves the entity to and fro. To stand on it, it needs a kinematic RigidBody."), .properties = YSTRUCT_OF(MOVER)));
    components.spinner = yworld_component_register(world, &COMPONENT_DESC_OF(SPINNER, .description = YHELP("Turns the entity around."), .properties = YSTRUCT_OF(SPINNER)));
    components.goal = yworld_component_register(world, &COMPONENT_DESC_TAG(GOAL));
    components.checkpoint = yworld_component_register(world, &COMPONENT_DESC_TAG(CHECKPOINT));
    return components.player != COMPONENT_ID_INVALID && components.gem != COMPONENT_ID_INVALID && components.hazard != COMPONENT_ID_INVALID && components.mover != COMPONENT_ID_INVALID &&
           components.spinner != COMPONENT_ID_INVALID && components.goal != COMPONENT_ID_INVALID && components.checkpoint != COMPONENT_ID_INVALID;
}

u32 gems_count(const GAME* game) {
    u32 count = 0;
    YQUERY query = yquery_begin(game->tree->world, &(YQUERY_DESC){.with = {components.gem}});
    while (yquery_next(&query)) count += query.count;
    return count;
}

ENTITY_HANDLE entity_with(const GAME* game, COMPONENT_ID component) {
    for (ENTITY_HANDLE entity = game->scene; entity_handle_is_valid(entity); entity = scene_tree_next(game->tree, game->scene, entity)) {
        if (yworld_has(game->tree->world, entity, component)) return entity;
    }
    return ENTITY_HANDLE_INVALID;
}

Vector3 place_get(const GAME* game, ENTITY_HANDLE entity) {
    const WORLD_TRANSFORM_COMP* place = yworld_get(game->tree->world, entity, game->tree->world_transform);
    if (!place) return (Vector3){0};
    return (Vector3){{{place->matrix.data[12], place->matrix.data[13], place->matrix.data[14]}}};
}

void sound_play(GAME* game, const char* name) {
    const yname wanted = yname_create(name);
    for (ENTITY_HANDLE entity = game->scene; entity_handle_is_valid(entity); entity = scene_tree_next(game->tree, game->scene, entity)) {
        const NAME_COMP* found = yworld_get(game->tree->world, entity, game->tree->name);
        if (!found || found->name != wanted) continue;
        scene_audio_play(game->audio, entity);
        return;
    }
}

void level_move(GAME* game) {
    const SCENE_TREE* tree = game->tree;
    const f32 seconds = ((GEM_RUN*)game->state)->seconds;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {components.mover, tree->transform}});
    while (yquery_next(&query)) {
        MOVER* movers = yquery_column(&query, components.mover);
        TRANSFORM_COMP* transforms = yquery_column(&query, tree->transform);
        for (u32 i = 0; i < query.count; ++i) {
            MOVER* mover = &movers[i];
            if (!mover->has_origin) mover->origin = transforms[i].position;
            mover->has_origin = true;
            // Slower at both ends.
            const f32 part = 0.5f - 0.5f * ycos((seconds / YMAX(mover->seconds, 0.1f) + mover->start) * Y_2PI);
            transforms[i].position = Vector3_add(mover->origin, Vector3_multiply_scalar(mover->way, part));
        }
        yquery_tag_add(&query, tree->dirty);
    }
    query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {components.spinner, tree->transform}});
    while (yquery_next(&query)) {
        const SPINNER* spinners = yquery_column(&query, components.spinner);
        TRANSFORM_COMP* transforms = yquery_column(&query, tree->transform);
        for (u32 i = 0; i < query.count; ++i) {
            const Quaternion turn = Quaternion_from_axis_angle(Vector3_up(), deg_to_rad(spinners[i].speed * game->delta_time), true);
            transforms[i].rotation = Quaternion_normalize(Quaternion_multiply(turn, transforms[i].rotation));
        }
        yquery_tag_add(&query, tree->dirty);
    }
}
