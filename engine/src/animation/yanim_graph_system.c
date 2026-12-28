#include "yanim_graph_system.h"

#include "core/logger.h"
#include "io/vfs.h"
#include "resources/loaders/loader_utils.h"
#include "systems/asset_system.h"
#include "systems/resource_system.h"

typedef struct ANIM_GRAPH_LOADED {
    YANIM_GRAPH* graph;
} ANIM_GRAPH_LOADED;

static u32 kind = INVALID_ID;

static b8 anim_graph_load(ASSET_LOAD* load) {
    ANIM_GRAPH_LOADED* loaded = load->data;
    const RESOURCE_LOADER helper = {.type_path = "animations"};
    char path[VFS_PATH_MAX] = {0};
    if (!resource_path_find(&helper, load->name, ".y_anim_graph", path)) {
        resource_sources_add(load, load->name, 0);
        return false;
    }
    resource_sources_add(load, path, 0);
    loaded->graph = yanim_graph_load(path);
    return loaded->graph != 0;
}

static void anim_graph_discard(void* data) {
    ANIM_GRAPH_LOADED* loaded = data;
    yanim_graph_destroy(loaded->graph);
    loaded->graph = 0;
}

static void* anim_graph_finish(ASSET_LOAD* load, void* old_value) {
    (void)old_value;
    ANIM_GRAPH_LOADED* loaded = load->data;
    YANIM_GRAPH* graph = loaded->graph;
    loaded->graph = 0;
    return graph;
}

static void anim_graph_value_destroy(void* value) {
    yanim_graph_destroy((YANIM_GRAPH*)value);
}

void anim_graph_system_init(void) {
    static const char* const extensions[] = {".y_anim_graph", 0};
    kind = asset_system_kind_add(&(ASSET_KIND){
        .name = "anim_graph",
        .folder = "animations",
        .extensions = extensions,
        .data_size = sizeof(ANIM_GRAPH_LOADED),
        .uses_gpu = false,
        .load = anim_graph_load,
        .finish = anim_graph_finish,
        .discard = anim_graph_discard,
        .destroy = anim_graph_value_destroy,
    });
}

ANIM_GRAPH_HANDLE anim_graph_acquire(const char* name) {
    return (ANIM_GRAPH_HANDLE){asset_system_acquire(kind, name)};
}

void anim_graph_release(ANIM_GRAPH_HANDLE handle) {
    asset_system_release(handle.asset);
}

const YANIM_GRAPH* anim_graph_get(ANIM_GRAPH_HANDLE handle) {
    return asset_system_value_get(handle.asset, kind);
}
