#pragma once
// Named mixer buses with gain ramping, mute/solo hierarchy semantics, and lock-free peak/RMS meters.
//
// Everything here is called by the thread that owns the context. Meter reads are lock-free atomics written
// by the audio thread. Built-in buses ("Master", "Music", "SFX", "Voice", "UI") exist immediately after yaudio_create.

#include "yaudio.h"

#define YAUDIO_BUS_MASTER "Master"
#define YAUDIO_BUS_MUSIC "Music"
#define YAUDIO_BUS_SFX "SFX"
#define YAUDIO_BUS_VOICE "Voice"
#define YAUDIO_BUS_UI "UI"

/** @brief Returns the handle to the built-in Master bus (index 0). */
YAPI YAUDIO_BUS_HANDLE yaudio_bus_master(const YAUDIO_CONTEXT* context);
/** @brief Finds an active bus by exact name. Returns YAUDIO_INVALID_BUS if not found. */
YAPI YAUDIO_BUS_HANDLE yaudio_bus_find(const YAUDIO_CONTEXT* context, const char* name);

/**
 * @brief Creates a named mixer bus routed into `parent` (YAUDIO_INVALID_BUS defaults to Master).
 * If the context is currently using the default graph, rebuilds and hot-swaps it automatically.
 */
YAPI b8 yaudio_bus_create(YAUDIO_CONTEXT* context, const char* name, YAUDIO_BUS_HANDLE parent, YAUDIO_BUS_HANDLE* out_bus);
/**
 * @brief Destroys a user-created mixer bus. Built-in buses cannot be destroyed.
 * Children are reparented to the destroyed bus's parent; playing voices safely fall back to Master.
 */
YAPI b8 yaudio_bus_destroy(YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus);

YAPI b8 yaudio_bus_is_valid(const YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus);
YAPI const char* yaudio_bus_name(const YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus);
YAPI u32 yaudio_bus_count(const YAUDIO_CONTEXT* context);
/** @brief Returns the bus handle at slot_index (0..YAUDIO_MAX_BUSES-1), or YAUDIO_INVALID_BUS if unused. */
YAPI YAUDIO_BUS_HANDLE yaudio_bus_at(const YAUDIO_CONTEXT* context, u32 slot_index);

YAPI b8 yaudio_bus_gain_set(YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus, f32 gain);
YAPI f32 yaudio_bus_gain_get(const YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus);
YAPI b8 yaudio_bus_mute_set(YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus, b8 muted);
YAPI b8 yaudio_bus_mute_get(const YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus);
YAPI b8 yaudio_bus_solo_set(YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus, b8 solo);
YAPI b8 yaudio_bus_solo_get(const YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus);

/** @brief Reads the latest peak/RMS telemetry and cumulative clip count for the bus. */
YAPI b8 yaudio_bus_meter(const YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus, YAUDIO_BUS_METER* out_meter);
