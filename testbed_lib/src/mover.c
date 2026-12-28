#include "mover.h"

#include <core/yreflect.h>
#include <math/ymath.h>
#include <scene/scene_tree.h>

typedef struct MOVER_COMP {
    Vector3 way;
    f32 seconds;
    f32 pause;
    f32 turning;
    //START While it runs: where it was in the scene
    b8 has_started;
    Vector3 middle;
    Quaternion rotation;
    //END While it runs
} MOVER_COMP;

#define MOVER_COMP_DEFAULT ((MOVER_COMP){.seconds = 10.0f})
YPROPERTY_STRUCT(MOVER_COMP, MOVER_COMP_DEFAULT,
    YPROPERTY_VEC3(MOVER_COMP, way, YPROP_ALL | YPROP_WAY, .tooltip = "How far it goes from where it is, first in this direction and then as far in the other one"),
    YPROPERTY_F32(MOVER_COMP, seconds, YPROP_ALL, .min = 0.1, .max = 1000.0, .tooltip = "How long it takes to go there, to the other end and back"),
    YPROPERTY_F32(MOVER_COMP, pause, YPROP_ALL, .min = 0.0, .max = 10.0, .tooltip = "With 0 it turns around at once. The higher, the longer it waits at both ends"),
    YPROPERTY_F32(MOVER_COMP, turning, YPROP_ALL, .min = -360.0, .max = 360.0, .tooltip = "In degrees per second, around its Y axis"));

static COMPONENT_ID mover_component;

b8 mover_type_register(struct YWORLD* world) {
    mover_component = yworld_component_register(world, &(COMPONENT_DESC){.name = "Mover", .size = sizeof(MOVER_COMP), .alignment = _Alignof(MOVER_COMP), .properties = YSTRUCT_OF(MOVER_COMP),
        .description = "Moves or turns an entity while the game runs, such as a lift. With a kinematic RigidBody, others can stand on it."});
    return mover_component != COMPONENT_ID_INVALID;
}

void movers_step(const GAME* game, f32 time) {
    const SCENE_TREE* tree = game->tree;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {mover_component, tree->transform}});
    while (yquery_next(&query)) {
        MOVER_COMP* movers = yquery_column(&query, mover_component);
        TRANSFORM_COMP* places = yquery_column(&query, tree->transform);
        for (u32 i = 0; i < query.count; ++i) {
            MOVER_COMP* mover = &movers[i];
            if (!mover->has_started) {
                mover->has_started = true;
                mover->middle = places[i].position;
                mover->rotation = places[i].rotation;
            }
            f32 swing = ysin(time * 2.0f * Y_PI / YMAX(mover->seconds, 0.1f)) * (1.0f + mover->pause);
            swing = YCLAMP(swing, -1.0f, 1.0f);
            places[i].position = Vector3_add(mover->middle, Vector3_multiply_scalar(mover->way, swing));
            if (mover->turning != 0.0f) places[i].rotation = Quaternion_multiply(mover->rotation, Quaternion_from_axis_angle(Vector3_up(), deg_to_rad(mover->turning) * time, true));
        }
        yquery_tag_add(&query, tree->dirty);
    }
}
