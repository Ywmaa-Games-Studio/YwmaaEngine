#pragma once
#include <physics/yphysics_types.h>

// Every shape of the physics, falling onto a wavy mesh and a moving platform, and a ray that looks for the nearest one.
// Drawn as lines only. Sizes fit Sponza, which is about ten times as large as it should be.
// In the console: physics_demo.

typedef struct PHYSICS_DEMO {
    YPHYSICS_WORLD world;  // all zero while there is none
    YPHYS_BODY_HANDLE platform;
    Vector3 center;
    f32 leftover;  // seconds that were too short for a step
    u32 step_count;
    b8 overlay;  // drawn over everything, instead of hidden by what is in front
} PHYSICS_DEMO;

/** @brief Starts again if it runs already. False without a physics library. */
b8 physics_demo_start(PHYSICS_DEMO* demo, Vector3 center, b8 overlay);
void physics_demo_stop(PHYSICS_DEMO* demo);
b8 physics_demo_is_running(const PHYSICS_DEMO* demo);
void physics_demo_steps_run(PHYSICS_DEMO* demo, u32 count);
/** @brief Runs as many steps as fit into the time, and draws it. */
void physics_demo_update(PHYSICS_DEMO* demo, f32 delta_time);
