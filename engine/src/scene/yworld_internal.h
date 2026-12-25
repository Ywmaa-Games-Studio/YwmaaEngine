#pragma once
// What the scene tree needs from a world besides yworld.h. Only for the files in this folder and their tests.

#include "yecs.h"

#define YWORLD_CALL_ENTITIES 3

/** @brief A change that is more than adding or removing a component, such as another parent. */
typedef struct YWORLD_CALL {
    /** @brief False if it couldn't be done. Entities can be gone by now, except the first one. In it, changes happen at once. */
    b8 (*run)(const struct YWORLD_CALL* call);
    void* context;
    ENTITY_HANDLE entities[YWORLD_CALL_ENTITIES];  // Unused ones are ENTITY_HANDLE_INVALID.
} YWORLD_CALL;

/**
 * @brief Runs it at once, or in order with the other changes when they are applied: after the queries, or in yworld_flush
 * if waits_for_flush or an entity is only alive after that.
 * @returns False if an entity is gone, there is no memory or it couldn't be done. If it waits, that is only known later.
 */
b8 yworld_call(YWORLD* world, const YWORLD_CALL* call, b8 waits_for_flush);

/** @brief Whether a query, a callback or waiting changes are going on. */
b8 yworld_is_busy(const YWORLD* world);

/**
 * @brief In init and drop: whose component it is. ENTITY_HANDLE_INVALID for a value that was never added, and while the
 * world is destroyed.
 */
ENTITY_HANDLE yworld_callback_entity(const YWORLD* world, b8* out_is_despawning);

ECS_STORAGE* yworld_storage(YWORLD* world);
