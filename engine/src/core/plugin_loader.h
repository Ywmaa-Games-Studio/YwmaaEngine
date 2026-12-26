#pragma once
// Finds plugins by name: renderers and UIs. A plugin named "foo" has an entry point foo_create, which
// fills an interface struct such as RENDERER_PLUGIN or UI_PLUGIN. It is either compiled into the program
// and registered here (web, tests), or in the dynamic library "foo", loaded when first asked for.
//
// Libraries stay loaded until the program ends: unloading a renderer while its driver still has threads
// or thread-local data corrupts memory.

#include "defines.h"

#define PLUGIN_NAME_MAX_LENGTH 64

// Fills the interface struct. The caller knows its type from the kind of plugin it asked for.
typedef b8 (*PFN_plugin_create)(void* out_interface);

struct DYNAMIC_LIBRARY;

// Frees the names kept about a library, which stays loaded.
YAPI void dynamic_library_names_free(struct DYNAMIC_LIBRARY* library);

// At the end of the program: frees the names of all plugins' libraries, which stay loaded.
YAPI void plugin_loader_shutdown(void);

// Makes a compiled-in plugin available. It is used instead of a library with the same name.
YAPI b8 plugin_builtin_register(const char* name, PFN_plugin_create create);

// Finds the plugin and loads its library if needed, without creating anything.
YAPI b8 plugin_load(const char* name);

// Loads the plugin if needed, clears the interface struct and has the plugin fill it.
YAPI b8 plugin_create_interface(const char* name, void* out_interface, u64 interface_size);
