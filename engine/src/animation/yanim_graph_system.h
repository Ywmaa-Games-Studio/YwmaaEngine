#pragma once

// Manages .y_anim_graph assets through asset_system (background load + hot-reload).

#include "animation/yanim_graph.h"
#include "assets/asset_handle.h"

YAPI void anim_graph_system_init(void);
YAPI ANIM_GRAPH_HANDLE anim_graph_acquire(const char* name);
YAPI void anim_graph_release(ANIM_GRAPH_HANDLE handle);
/** @brief Returns the compiled graph, or 0 while loading / if invalid. */
YAPI const YANIM_GRAPH* anim_graph_get(ANIM_GRAPH_HANDLE handle);
