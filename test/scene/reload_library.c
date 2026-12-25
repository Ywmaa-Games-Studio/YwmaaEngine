// A game's library with one component type, built twice: RELOAD_VERSION 1, and 2 with other fields. reload_tests.c loads
// one after the other while entities have the component. It is built with stricter flags than the engine, and without
// -Wno-gnu, to see that the macros of core/yreflect.h have no warnings in other people's libraries.

#include <scene/yworld.h>

#ifndef RELOAD_FUNCTION
#define RELOAD_FUNCTION turret_desc
#endif

#if RELOAD_VERSION == 1

typedef enum TEAM { TEAM_RED, TEAM_BLUE } TEAM;

typedef struct SLOT {
    u8 item;
    u32 amount;
} SLOT;

typedef struct TURRET {
    f32 reach;
    i32 ammo;
    TEAM team;
    char title[8];
    YLIST(SLOT, 4) slots;
    ENTITY_HANDLE target;
    u32 last_shot;
} TURRET;
#define TURRET_DEFAULT ((TURRET){.reach = 10.0f, .title = "Turret"})

static const YENUM_VALUE team_values[] = {YENUM("red", TEAM_RED), YENUM("blue", TEAM_BLUE)};
YPROPERTY_STRUCT(SLOT, ((SLOT){0}),
    YPROPERTY_ENUM(SLOT, item, team_values, YPROP_ALL),
    YPROPERTY_U32(SLOT, amount, YPROP_ALL));
YPROPERTY_STRUCT(TURRET, TURRET_DEFAULT,
    YPROPERTY_F32(TURRET, reach, YPROP_ALL, .min = 0.0, .max = 100.0),
    YPROPERTY_I32(TURRET, ammo, YPROP_ALL),
    YPROPERTY_ENUM(TURRET, team, team_values, YPROP_ALL),
    YPROPERTY_STRING(TURRET, title, YPROP_ALL),
    YPROPERTY_LIST(TURRET, slots, YPROPERTY_NESTED(TURRET, slots.items[0], SLOT, 0), YPROP_ALL),
    YPROPERTY_ENTITY_HANDLE(TURRET, target, YPROP_ALL));

#else

typedef enum TEAM { TEAM_NONE, TEAM_BLUE, TEAM_CRIMSON } TEAM;

typedef struct SLOT {
    f32 amount;
    f32 wear;
    u16 item;
} SLOT;

typedef struct TURRET {
    f64 cooldown;
    YLIST(SLOT, 6) slots;
    char title[24];
    ENTITY_HANDLE target;
    f32 ammo;
    f32 range;
    TEAM team;
} TURRET;
#define TURRET_DEFAULT ((TURRET){.range = 20.0f, .cooldown = 0.5, .title = "New turret"})

static const YENUM_VALUE team_values[] = {YENUM("none", TEAM_NONE), YENUM("blue", TEAM_BLUE), YENUM("crimson", TEAM_CRIMSON, .old_name = "red")};
YPROPERTY_STRUCT(SLOT, ((SLOT){.wear = 1.0f}),
    YPROPERTY_ENUM(SLOT, item, team_values, YPROP_ALL),
    YPROPERTY_F32(SLOT, amount, YPROP_ALL),
    YPROPERTY_F32(SLOT, wear, YPROP_ALL));
YPROPERTY_STRUCT(TURRET, TURRET_DEFAULT,
    YPROPERTY_F64(TURRET, cooldown, YPROP_ALL, .tooltip = "Seconds between shots"),
    YPROPERTY_F32(TURRET, range, YPROP_ALL, .old_name = "reach"),
    YPROPERTY_F32(TURRET, ammo, YPROP_ALL),
    YPROPERTY_ENUM(TURRET, team, team_values, YPROP_ALL),
    YPROPERTY_STRING(TURRET, title, YPROP_ALL),
    YPROPERTY_LIST(TURRET, slots, YPROPERTY_NESTED(TURRET, slots.items[0], SLOT, 0), YPROP_ALL),
    YPROPERTY_ENTITY_HANDLE(TURRET, target, YPROP_ALL));

#endif

// The desc too is only in the library.
__attribute__((visibility("default"))) const COMPONENT_DESC* RELOAD_FUNCTION(void);
const COMPONENT_DESC* RELOAD_FUNCTION(void) {
    static COMPONENT_DESC desc;
    desc = COMPONENT_DESC_OF(TURRET, .properties = YSTRUCT_OF(TURRET));
    return &desc;
}
