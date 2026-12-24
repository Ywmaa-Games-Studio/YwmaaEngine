#pragma once

#include "defines.h"

struct RENDERER_PLUGIN;

// Saves what a frame shows as a PNG file. Reading a picture back waits for the GPU, so it is for tests and
// screenshots, not for every frame. Only works if engine_pictures_set() was called before the renderer started.

/**
 * @brief Saves the next drawn frame. In VR, one picture per eye, with "_left" and "_right" added to the name.
 *
 * @param path The file to write, without ".png".
 * @return False if a picture is already waiting to be saved.
 */
YAPI b8 renderer_picture_save(const char* path);

/** @brief True until the picture asked for last is saved, or has failed, which is logged. */
YAPI b8 renderer_picture_is_pending(void);

// For the renderer frontend: after a frame, or an eye, was drawn, and after the frame was submitted.
void renderer_picture_on_drawn(struct RENDERER_PLUGIN* plugin, u8 attachment_index, u8 eye, u8 eye_count);
void renderer_picture_on_submitted(struct RENDERER_PLUGIN* plugin);
