// A project's library (core/game_lib.h) in several versions, for test/src/editor/editor_file_tests.c.
#include <core/game_lib.h>
#include <core/yreflect.h>
#include <scene/yworld.h>

#include <stdlib.h>

#define VERSION_FIRST 1
#define VERSION_FIELD_ADDED 2
#define VERSION_FIELD_REMOVED 3
#define VERSION_TYPE_REMOVED 4
#define VERSION_OWNS_MEMORY 5
#define VERSION_OTHER_API 6
#define VERSION_ENGINE_NAME 7
#define VERSION_NO_CREATE 8
#define VERSION_OTHER_DEFAULT 9

typedef struct ENEMY {
#if VERSION != VERSION_FIELD_REMOVED
    f32 health;
#endif
    char title[24];
#if VERSION == VERSION_FIELD_ADDED
    i32 armor;
#endif
#if VERSION == VERSION_OWNS_MEMORY
    void* block;
#endif
} ENEMY;

#if VERSION == VERSION_OTHER_DEFAULT
#define ENEMY_DEFAULT ((ENEMY){.title = "Enemy", .health = 15.0f})
#else
#define ENEMY_DEFAULT ((ENEMY){.title = "Enemy"})
#endif

#if VERSION != VERSION_FIELD_REMOVED
#define HEALTH YPROPERTY_F32(ENEMY, health, YPROP_ALL, .min = 0.0, .max = 1000.0),
#else
#define HEALTH
#endif
#if VERSION == VERSION_FIELD_ADDED
#define ARMOR YPROPERTY_I32(ENEMY, armor, YPROP_ALL),
#else
#define ARMOR
#endif
YPROPERTY_STRUCT(ENEMY, ENEMY_DEFAULT, HEALTH ARMOR YPROPERTY_STRING(ENEMY, title, YPROP_ALL));

typedef struct TURRET {
    f32 range;
} TURRET;
#define TURRET_DEFAULT ((TURRET){.range = 10.0f})
YPROPERTY_STRUCT(TURRET, TURRET_DEFAULT, YPROPERTY_F32(TURRET, range, YPROP_ALL));

#if VERSION == VERSION_OWNS_MEMORY
static void enemy_init(void* components, u32 count, void* user_data) {
    (void)user_data;
    for (u32 i = 0; i < count; ++i) ((ENEMY*)components)[i].block = malloc(64);
}
static void enemy_drop(void* components, u32 count, void* user_data) {
    (void)user_data;
    for (u32 i = 0; i < count; ++i) free(((ENEMY*)components)[i].block);
}
#endif

static b8 types_register(struct YWORLD* world) {
    COMPONENT_DESC enemy = COMPONENT_DESC_OF(ENEMY, .properties = YSTRUCT_OF(ENEMY));
#if VERSION == VERSION_OWNS_MEMORY
    enemy.init = enemy_init;
    enemy.drop = enemy_drop;
#endif
    b8 ok = yworld_component_register(world, &enemy) != COMPONENT_ID_INVALID;
#if VERSION != VERSION_TYPE_REMOVED
    ok = ok && yworld_component_register(world, &COMPONENT_DESC_OF(TURRET, .properties = YSTRUCT_OF(TURRET))) != COMPONENT_ID_INVALID;
#endif
#if VERSION == VERSION_ENGINE_NAME
    ok = ok && yworld_component_register(world, &(COMPONENT_DESC){.name = "Transform", .size = 4, .alignment = 4}) != COMPONENT_ID_INVALID;
#endif
    return ok;
}

#if VERSION != VERSION_NO_CREATE
GAME_LIB_EXPORT b8 test_game_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = VERSION == VERSION_OTHER_API ? 1000 : GAME_LIB_API_VERSION, .types_register = types_register};
    return true;
}
#else
GAME_LIB_EXPORT void* test_game_something(void) {
    return (void*)types_register;
}
#endif
