/**
 * @file light_system.h
 * @brief This file contains the implementation of the light system, which
 * manages all lighting objects within the engine.
 *
 */
#pragma once

#include "defines.h"

#include "math/math_types.h"

typedef struct DIRECTIONAL_LIGHT_DATA {
    /** @brief The light color. */
    Vector4 color;
    /** @brief The direction of the light. The w component is ignored.*/
    Vector4 direction;
} DIRECTIONAL_LIGHT_DATA;

/**
 * @brief A directional light, typically used to emulate sun/moon light.

 */
typedef struct DIRECTIONAL_LIGHT {
    /** @brief The name of the directional light. */
    char* name;
    /** @brief The directional light shader data. */
    DIRECTIONAL_LIGHT_DATA data;
} DIRECTIONAL_LIGHT;

#define MAX_POINT_LIGHTS 256

typedef struct POINT_LIGHT_DATA {
    /** @brief The light color. */
    Vector4 color;
    /** @brief The position of the light in the world. The w component is ignored.*/
    Vector4 position;
    /** @brief Usually 1, make sure denominator never gets smaller than 1 */
    f32 constant_f;
    /** @brief Reduces light intensity linearly */
    f32 linear;
    /** @brief Makes the light fall off slower at longer distances. */
    f32 quadratic;
    /** @brief The light fades to nothing at this distance. A smaller range is faster to draw. 0: as far as it can be seen. */
    f32 range;
} POINT_LIGHT_DATA;

/**
 * @brief A point light, the most common light source, which radiates out from the
 * given position.
 */
typedef struct POINT_LIGHT {
    /** @brief The name of the light. */
    char* name;
    /** @brief The shader data for the point light. */
    POINT_LIGHT_DATA data;
} POINT_LIGHT;

/**
 * @brief Initializes the light system. As with most systems, this should be called
 * twice, the first time to obtain the memory requirement (where memory=0), and a
 * second time passing allocated memory the size of memory_requirement.
 *
 * @param memory_requirement A pointer to hold the memory requirement.
 * @param memory Block of allocated memory, or 0 if requesting memory requirement.
 * @param config Configuration for this system. Currently unused.
 * @return True on success; otherwise false.
 */
b8 light_system_init(u64* memory_requirement, void* memory, void* config);

/**
 * @brief Shuts down the light system, releasing all resources.
 *
 * @param state The state/memory block for the system.
 */
void light_system_shutdown(void* state);

/**
 * @brief Attempts to add a directional light to the system. Only one may be present
 * at once, and is overwritten when one is passed here.
 *
 * @param light A pointer to the light to be added.
 * @return True on success; otherwise false.
 */
YAPI b8 light_system_directional_add(DIRECTIONAL_LIGHT* light);

/**
 * @brief Attempts to add a point light to the system.
 *
 * @param light A pointer to the light to be added.
 * @return True on success; otherwise false.
 */
YAPI b8 light_system_point_add(POINT_LIGHT* light);

/**
 * @brief Attempts to remove the given light from the system. A pointer comparison
 * is done, meaning the light to be removed must be the original that was added.
 *
 * @param light A pointer to the light to be removed.
 * @return True on successful removal; otherwise false.
 */
YAPI b8 light_system_directional_remove(DIRECTIONAL_LIGHT* light);

/**
 * @brief Attempts to remove the given light from the system. A pointer comparison
 * is done, meaning the light to be removed must be the original that was added.
 *
 * @param light A pointer to the light to be removed.
 * @return True on successful removal; otherwise false.
 */
YAPI b8 light_system_point_remove(POINT_LIGHT* light);

/**
 * @brief Obtains a pointer to the current directional light. Can be NULL if one
 * has not been added.
 *
 * @return A pointer to the current directional light.
 */
YAPI DIRECTIONAL_LIGHT* light_system_directional_light_get(void);

/**
 * @brief Returns the total number of point lights currently in the system.
 *
 * @return The total number of point lights currently in the system.
 */
YAPI u32 light_system_point_light_count(void);

/**
 * @brief Copies the data of all point lights to out_lights, which needs space for MAX_POINT_LIGHTS.
 *
 * @return The number of lights.
 */
YAPI u32 light_system_point_lights_get(POINT_LIGHT_DATA* out_lights);

/** @brief How far a light reaches: its range, or where it gets too dark to see if it has none. */
YAPI f32 light_system_point_range(const POINT_LIGHT_DATA* light);

struct RENDER_EXTRACT_LIGHT_SNAPSHOT;
/** @brief Captures the current directional and point lights into a double-buffered extract snapshot. */
YAPI void light_system_extract_snapshot(struct RENDER_EXTRACT_LIGHT_SNAPSHOT* dst);
