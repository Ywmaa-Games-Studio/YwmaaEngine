#pragma once

// Background loading & hot-reload of .y_anim clip assets (ASSET_TYPE_ANIM_CLIP) through asset_system.

#include "animation/yanim_clip.h"
#include "assets/asset_handle.h"

/** @brief Registers ASSET_TYPE_ANIM_CLIP (.y_anim) with asset_system. Call after asset_system_init(). */
YAPI void anim_clip_system_init(void);

YAPI ANIM_CLIP_HANDLE anim_clip_acquire(const char* name);
YAPI void anim_clip_release(ANIM_CLIP_HANDLE handle);
YAPI const YANIM_CLIP_ASSET* anim_clip_get(ANIM_CLIP_HANDLE handle);
