#include "plugin_loader.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "data_structures/darray.h"
#include "platform/platform.h"

#define PLUGIN_MAX_COUNT 16

typedef struct PLUGIN_ENTRY {
    char name[PLUGIN_NAME_MAX_LENGTH];
    PFN_plugin_create create;
    DYNAMIC_LIBRARY library;  // empty for a compiled-in plugin
} PLUGIN_ENTRY;

// Not a system: the renderer is loaded before the engine starts.
static PLUGIN_ENTRY entries[PLUGIN_MAX_COUNT];
static u32 entry_count = 0;

static b8 name_is_valid(const char* name) {
    if (name && name[0] && string_length(name) < PLUGIN_NAME_MAX_LENGTH) return true;
    PRINT_ERROR("Plugin names must have 1 to %u characters.", PLUGIN_NAME_MAX_LENGTH - 1);
    return false;
}

static PLUGIN_ENTRY* entry_find(const char* name) {
    for (u32 i = 0; i < entry_count; ++i) {
        if (strings_equal(entries[i].name, name)) return &entries[i];
    }
    return 0;
}

static PLUGIN_ENTRY* entry_add(const char* name, PFN_plugin_create create) {
    if (entry_count >= PLUGIN_MAX_COUNT) {
        PRINT_ERROR("Can't add plugin '%s': more than %u plugins.", name, PLUGIN_MAX_COUNT);
        return 0;
    }
    PLUGIN_ENTRY* entry = &entries[entry_count++];
    yzero_memory(entry, sizeof(PLUGIN_ENTRY));
    string_ncopy(entry->name, name, PLUGIN_NAME_MAX_LENGTH - 1);
    entry->create = create;
    return entry;
}

static PLUGIN_ENTRY* entry_load(const char* name) {
    if (!name_is_valid(name)) return 0;
    PLUGIN_ENTRY* entry = entry_find(name);
    if (entry) return entry;
#ifdef YPLATFORM_WEB
    PRINT_ERROR("Plugin '%s' isn't compiled in.", name);
    return 0;
#else
    // The library keeps pointers to the names it is given, so they have to outlive it.
    entry = entry_add(name, 0);
    if (!entry) return 0;
    static char symbols[PLUGIN_MAX_COUNT][PLUGIN_NAME_MAX_LENGTH + 8];
    char* symbol = symbols[entry - entries];
    string_format(symbol, "%s_create", entry->name);
    if (!platform_dynamic_library_load(entry->name, &entry->library)) {
        PRINT_ERROR("Plugin '%s': its library could not be loaded.", name);
        entry_count--;
        return 0;
    }
    if (!platform_dynamic_library_load_function(symbol, &entry->library)) {
        PRINT_ERROR("Plugin '%s': its library has no function %s.", name, symbol);
        platform_dynamic_library_unload(&entry->library);  // none of its code has run yet
        entry_count--;
        return 0;
    }
    entry->create = (PFN_plugin_create)entry->library.functions[darray_length(entry->library.functions) - 1].pfn;
    return entry;
#endif
}

void dynamic_library_names_free(DYNAMIC_LIBRARY* library) {
    if (library->name) yfree((void*)library->name);
    if (library->filename) yfree((void*)library->filename);
    if (library->functions) {
        const u32 count = darray_length(library->functions);
        for (u32 i = 0; i < count; ++i) yfree((void*)library->functions[i].name);
        darray_destroy(library->functions);
    }
    library->name = 0;
    library->filename = 0;
    library->functions = 0;
}

void plugin_loader_shutdown(void) {
    for (u32 i = 0; i < entry_count; ++i) dynamic_library_names_free(&entries[i].library);
}

b8 plugin_builtin_register(const char* name, PFN_plugin_create create) {
    if (!create || !name_is_valid(name)) return false;
    PLUGIN_ENTRY* entry = entry_find(name);
    if (!entry) return entry_add(name, create) != 0;
    if (entry->library.internal_data) {
        PRINT_ERROR("Plugin '%s' is already loaded from a library.", name);
        return false;
    }
    entry->create = create;
    return true;
}

b8 plugin_load(const char* name) {
    return entry_load(name) != 0;
}

b8 plugin_create_interface(const char* name, void* out_interface, u64 interface_size) {
    if (!out_interface) return false;
    PLUGIN_ENTRY* entry = entry_load(name);
    if (!entry) return false;
    yzero_memory(out_interface, interface_size);
    if (!entry->create(out_interface)) {
        PRINT_ERROR("Plugin '%s' failed to create its interface.", name);
        return false;
    }
    return true;
}
