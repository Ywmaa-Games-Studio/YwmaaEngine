#pragma once
// Work for the GPU from the main thread that doesn't make it wait for the Render Thread: what is made, and what goes.

#include "defines.h"

/** @brief How many bytes a function can get. Larger things are given by pointer. */
#define RENDER_COMMAND_MAX_SIZE 64u

typedef void (*PFN_RENDER_COMMAND)(const void* data);

/**
 * @brief Runs a function before the next picture is drawn, on the thread that draws it. In the order in which they were added.
 * What pictures that are already under way use must not be changed by it.
 */
YAPI void render_command_add(PFN_RENDER_COMMAND function, const void* data, u32 size);

/**
 * @brief Runs a function on the main thread once no picture uses something any more that nothing new is drawn with from now
 * on: neither the Render Thread nor the GPU.
 */
YAPI void render_retire_add(PFN_RENDER_COMMAND function, const void* data, u32 size);

/** @brief On the thread that draws, or on the main thread while that one has nothing to do. Doesn't call itself. */
YAPI void render_commands_run(void);
YAPI b8 render_commands_are_waiting(void);

/** @brief A picture was given to the GPU. */
YAPI void render_commands_picture_drawn(void);

/** @brief Once per turn of the main loop. @returns Whether something still waits for pictures to be drawn. */
YAPI b8 render_retired_update(void);

/** @brief Everything that waits, now. The Render Thread and the GPU must have nothing to do. */
YAPI void render_retired_run_all(void);

/** @brief Frees the memory of the lists. Nothing may be waiting. */
YAPI void render_commands_shutdown(void);

/**
 * @brief For the few things that both threads read or change: what a TEXTURE holds, the samplers, and the numbers of textures.
 * Only for a moment, and never one lock inside the other.
 */
YAPI void render_resources_lock(void);
YAPI void render_resources_unlock(void);
