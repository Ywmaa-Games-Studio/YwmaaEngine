#include "yanim_clip_system.h"

#include "io/vfs.h"
#include "resources/loaders/loader_utils.h"
#include "systems/asset_system.h"
#include "systems/resource_system.h"

typedef struct ANIM_CLIP_LOADED {
    YANIM_CLIP_ASSET* clip;
} ANIM_CLIP_LOADED;

static u32 kind = INVALID_ID;

static b8 anim_clip_load(ASSET_LOAD* load) {
    ANIM_CLIP_LOADED* loaded = load->data;
    const RESOURCE_LOADER helper = {.type_path = "animations"};
    char path[VFS_PATH_MAX] = {0};
    if (!resource_path_find(&helper, load->name, ".y_anim", path)) {
        resource_sources_add(load, load->name, 0);
        return false;
    }
    resource_sources_add(load, path, 0);
    loaded->clip = yanim_clip_load(path);
    return loaded->clip != 0;
}

static void anim_clip_discard(void* data) {
    ANIM_CLIP_LOADED* loaded = data;
    yanim_clip_destroy(loaded->clip);
    loaded->clip = 0;
}

static void* anim_clip_finish(ASSET_LOAD* load, void* old_value) {
    (void)old_value;
    ANIM_CLIP_LOADED* loaded = load->data;
    YANIM_CLIP_ASSET* clip = loaded->clip;
    loaded->clip = 0;
    return clip;
}

static void anim_clip_value_destroy(void* value) {
    yanim_clip_destroy((YANIM_CLIP_ASSET*)value);
}

void anim_clip_system_init(void) {
    static const char* const extensions[] = {".y_anim", 0};
    kind = asset_system_kind_add(&(ASSET_KIND){
        .name = "anim_clip",
        .folder = "animations",
        .extensions = extensions,
        .data_size = sizeof(ANIM_CLIP_LOADED),
        .uses_gpu = false,
        .load = anim_clip_load,
        .finish = anim_clip_finish,
        .discard = anim_clip_discard,
        .destroy = anim_clip_value_destroy,
    });
}

ANIM_CLIP_HANDLE anim_clip_acquire(const char* name) {
    return (ANIM_CLIP_HANDLE){asset_system_acquire(kind, name)};
}

void anim_clip_release(ANIM_CLIP_HANDLE handle) {
    asset_system_release(handle.asset);
}

const YANIM_CLIP_ASSET* anim_clip_get(ANIM_CLIP_HANDLE handle) {
    return asset_system_value_get(handle.asset, kind);
}
