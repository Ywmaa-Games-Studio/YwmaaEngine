#include "asset_system.h"

#include "assets/asset_cooked.h"
#include "assets/asset_cooker.h"
#include "assets/asset_registry.h"
#include "core/engine.h"
#include "core/event.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "data_structures/darray.h"
#include "io/file_watch.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "systems/job_system.h"
#include "systems/resource_system.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#if !defined(YASSETS_COOKED_ONLY) && !defined(YPLATFORM_ANDROID) && !defined(YPLATFORM_WEB)
#define ASSETS_CAN_CHANGE 1
#endif

#define KINDS_MAX 32u
#define BUCKET_COUNT 4096u  // A power of two.
#define NONE 0xFFFFFFFFu

/** @brief A text that leads to an asset. There can be several. */
typedef struct NAME {
    struct NAME* next_in_bucket;
    struct NAME* next_of_entry;
    u64 hash;
    u32 kind;
    u32 entry;
    char text[];
} NAME;

/** @brief A file that assets were made of. */
typedef struct SOURCE {
    char* path;  // 0: free
    u64 hash;
    u32 watch;
    u32 use_count;
    b8 has_changed;
} SOURCE;

/** @brief A run of loading, with what only this file needs. */
typedef struct RUN {
    ASSET_LOAD load;  // First, so that one is the other.
    const ASSET_KIND* kind;
    char* name;
    char** sources;  // darray
    struct RUN* next;
    u32 entry;
    b8 is_wanted;  // Its asset is still there.
    b8 is_preview_taken;
    atomic_bool has_preview;
} RUN;

/** @brief A look at all files, on a worker thread. */
typedef struct LOOK {
    ASSET_REGISTRY* registry;
    ASSET_SCAN* scan;  // 0 until it is done
    u64 revision;      // Of the registry when it began.
    b8 write_ids;
} LOOK;

/** @brief An asset that is imported again, or for the first time. */
typedef struct IMPORT {
    ASSET_COOKER* cooker;
    ASSET_ID id;
    E_ASSET_IMPORT state;
    b8 is_reload;
    b8 is_again;  // Somebody asked while it was running.
} IMPORT;

typedef struct ENTRY {
    u32 generation;
    u32 kind;
    b8 is_used;
    b8 is_unloaded;      // The renderer is being started again.
    b8 needs_reload;
    b8 is_in_release_list;
    b8 has_preview;
    u32 reference_count;
    E_ASSET_STATE state;
    ASSET_ID id;
    b8 is_id_registered;  // Or else it comes from the path.
    u32 next_in_bucket;
    NAME* names;
    char* name;  // The first one that it was asked for by.
    char* path;  // "" if it isn't known.
    void* value;
    void* next_value;  // Complete, but not usable yet.
    void* preview;
    RUN* run;
    u32* sources;  // darray of places in the list of sources
} ENTRY;

typedef struct ASSET_SYSTEM_STATE {
    ASSET_KIND kinds[KINDS_MAX];
    u32 kind_count;
    ENTRY** entries;     // darray. They don't move.
    u32* free_entries;   // darray
    u32* release_list;   // darray: nobody uses them any more, or did for a moment
    NAME* name_buckets[BUCKET_COUNT];
    u32 id_buckets[BUCKET_COUNT];
    SOURCE* sources;     // darray
    RUN* runs;
    u32 run_count;
    u32 waiting_count;   // entries with a next_value
    u64 revision;
    u64 registry_revision;
    b8 have_sources_changed;
    b8 needs_scan;
    b8 needs_reloads;
    b8 needs_old_free;
    b8 needs_ids;       // The next look gives new files their IDs.
    LOOK* look;         // 0 if none is running
    IMPORT** imports;   // darray. They stay, with how it went
    atomic_uint previews_shown;
    u32 previews_seen;
} ASSET_SYSTEM_STATE;

static ASSET_SYSTEM_STATE* state_ptr;

//START Small parts
static char* text_copy(const char* text) {
    const u64 size = strlen(text) + 1;
    char* copy = yallocate(size, MEMORY_TAG_STRING);
    memcpy(copy, text, size);
    return copy;
}

static u64 text_hash(const char* text) {
    u64 hash = 14695981039346656037ULL;
    for (; *text; ++text) hash = (hash ^ (u8)*text) * 1099511628211ULL;
    return hash ^ (hash >> 32);
}

static void revision_bump(void) {
    ++state_ptr->revision;
    engine_request_redraw();
}

static ENTRY* entry_get(ASSET_HANDLE handle) {
    if (!state_ptr || !handle.generation || handle.index >= darray_length(state_ptr->entries)) return 0;
    ENTRY* entry = state_ptr->entries[handle.index];
    return entry->is_used && entry->generation == handle.generation ? entry : 0;
}

static ASSET_HANDLE handle_of(u32 index) {
    return (ASSET_HANDLE){index, state_ptr->entries[index]->generation};
}

b8 asset_system_is_watching(void) {
#ifdef ASSETS_CAN_CHANGE
    return !resource_system_assets_are_final();
#else
    return false;
#endif
}
//END Small parts

//START Names and IDs
static u32 name_find(u32 kind, const char* text, u64 hash) {
    for (const NAME* name = state_ptr->name_buckets[hash % BUCKET_COUNT]; name; name = name->next_in_bucket) {
        if (name->hash == hash && name->kind == kind && strcmp(name->text, text) == 0) return name->entry;
    }
    return NONE;
}

static void name_add(u32 index, const char* text, u64 hash) {
    ENTRY* entry = state_ptr->entries[index];
    const u64 size = strlen(text) + 1;
    NAME* name = yallocate_aligned(sizeof(NAME) + size, 8, MEMORY_TAG_RESOURCE);
    NAME** bucket = &state_ptr->name_buckets[hash % BUCKET_COUNT];
    *name = (NAME){.next_in_bucket = *bucket, .next_of_entry = entry->names, .hash = hash, .kind = entry->kind, .entry = index};
    memcpy(name->text, text, size);
    *bucket = name;
    entry->names = name;
}

static void names_remove(ENTRY* entry) {
    for (NAME* name = entry->names; name;) {
        NAME** link = &state_ptr->name_buckets[name->hash % BUCKET_COUNT];
        while (*link != name) link = &(*link)->next_in_bucket;
        *link = name->next_in_bucket;
        NAME* next = name->next_of_entry;
        yfree(name);
        name = next;
    }
    entry->names = 0;
}

static u32* id_bucket(ASSET_ID id) {
    return &state_ptr->id_buckets[asset_id_hash(id) % BUCKET_COUNT];
}

static u32 id_find(u32 kind, ASSET_ID id) {
    u32 index = *id_bucket(id);
    while (index != NONE && (state_ptr->entries[index]->kind != kind || !asset_id_equal(state_ptr->entries[index]->id, id))) index = state_ptr->entries[index]->next_in_bucket;
    return index;
}

static void id_set(u32 index, ASSET_ID id) {
    ENTRY* entry = state_ptr->entries[index];
    entry->id = id;
    entry->next_in_bucket = *id_bucket(id);
    *id_bucket(id) = index;
}

static void id_clear(u32 index) {
    u32* link = id_bucket(state_ptr->entries[index]->id);
    while (*link != index) link = &state_ptr->entries[*link]->next_in_bucket;
    *link = state_ptr->entries[index]->next_in_bucket;
}

/** @brief What is known of an asset without loading it. */
typedef struct IDENTITY {
    ASSET_ID id;
    b8 is_registered;
    char path[VFS_PATH_MAX];  // "" if there is no such file
} IDENTITY;

static b8 registry_get(ASSET_ID id, IDENTITY* out) {
    ASSET_INFO info;
    ASSET_REGISTRY* registry = resource_system_registry();
    if (!registry || !asset_registry_get(registry, id, &info)) return false;
    *out = (IDENTITY){.id = id, .is_registered = true};
    // Parts of a model are loaded by their name.
    if (!info.key[0]) snprintf(out->path, sizeof(out->path), "%s", info.path);
    return true;
}

static b8 path_try(const char* mount, const char* folder, const char* name, const char* extension, IDENTITY* out) {
    char path[VFS_PATH_MAX], normal[VFS_PATH_MAX];
    const u64 name_length = strlen(name), extension_length = strlen(extension);
    // A whole path has its end already.
    if (!mount && name_length > extension_length && strcmp(name + name_length - extension_length, extension) == 0) extension = "";
    const i32 length = mount ? snprintf(path, sizeof(path), "%s://%s/%s%s", mount, folder, name, extension) : snprintf(path, sizeof(path), "%s%s", name, extension);
    if (length < 0 || length >= (i32)sizeof(path) || !vfs_path_normalize(path, normal, sizeof(normal))) return false;
    ASSET_INFO info;
    ASSET_REGISTRY* registry = resource_system_registry();
    if (registry && asset_registry_find(registry, normal, "", &info)) {
        *out = (IDENTITY){.id = info.id, .is_registered = true};
    } else if (filesystem_exists(normal)) {
        *out = (IDENTITY){.id = asset_id_from_text(ASSET_ID_NONE, normal)};
    } else {
        return false;
    }
    memcpy(out->path, normal, sizeof(normal));
    return true;
}

static void identify(u32 kind_index, const char* name, IDENTITY* out) {
    static const char by_id[] = "asset://", cooked[] = ASSET_COOKED_MOUNT "://", made[] = "builtin.";
    static const char* const no_extension[] = {"", 0};
    const ASSET_KIND* kind = &state_ptr->kinds[kind_index];
    *out = (IDENTITY){0};
    // Made by code, and what follows can be any text.
    if (strncmp(name, made, sizeof(made) - 1) == 0) {
        out->id = asset_id_from_text(ASSET_ID_NONE, name);
        return;
    }
    if (strncmp(name, by_id, sizeof(by_id) - 1) == 0 && asset_id_from_string(name + sizeof(by_id) - 1, &out->id)) {
        registry_get(out->id, out);
        return;
    }
    if (strncmp(name, cooked, sizeof(cooked) - 1) == 0) {
        // What follows is for which device it is.
        char id[UUID_TEXT_SIZE];
        snprintf(id, sizeof(id), "%s", name + sizeof(cooked) - 1);
        if (asset_id_from_string(id, &out->id)) {
            registry_get(out->id, out);
            out->path[0] = 0;
            return;
        }
    }
    const char* const* extensions = kind->extensions ? kind->extensions : no_extension;
    if (vfs_path_is(name) || !kind->folder) {
        for (u32 i = 0; extensions[i]; ++i) {
            if (path_try(0, 0, name, extensions[i], out)) return;
        }
    } else {
        for (u32 i = 0; extensions[i]; ++i) {
            if (path_try("res", kind->folder, name, extensions[i], out)) return;
        }
        for (u32 i = 0; extensions[i]; ++i) {
            if (path_try("engine", kind->folder, name, extensions[i], out)) return;
        }
    }
    // Something made by code, or a mistake that loading it will tell.
    out->id = asset_id_from_text(ASSET_ID_NONE, name);
}
//END Names and IDs

//START Sources
static u32 source_use(const char* path) {
    const u64 hash = text_hash(path);
    u32 place = NONE;
    const u32 count = (u32)darray_length(state_ptr->sources);
    for (u32 i = 0; i < count; ++i) {
        SOURCE* source = &state_ptr->sources[i];
        if (!source->path) {
            place = i;
        } else if (source->hash == hash && strcmp(source->path, path) == 0) {
            ++source->use_count;
            return i;
        }
    }
    const SOURCE added = {.path = text_copy(path), .hash = hash, .watch = file_watch_add(path), .use_count = 1};
    if (place == NONE) {
        place = count;
        darray_push(state_ptr->sources, added);
    } else {
        state_ptr->sources[place] = added;
    }
    return place;
}

static void sources_drop(u32* places) {
    const u32 count = places ? (u32)darray_length(places) : 0;
    for (u32 i = 0; i < count; ++i) {
        SOURCE* source = &state_ptr->sources[places[i]];
        if (--source->use_count) continue;
        file_watch_remove(source->watch);
        yfree(source->path);
        *source = (SOURCE){0};
    }
    if (places) darray_destroy(places);
}

static void sources_set(ENTRY* entry, const RUN* run) {
    if (!asset_system_is_watching()) return;
    // The new ones first, so that what stays the same is watched without a gap.
    u32* places = darray_create(u32);
    if (entry->path[0]) {
        const u32 place = source_use(entry->path);
        darray_push(places, place);
    }
    const u32 count = (u32)darray_length(run->sources);
    for (u32 i = 0; i < count; ++i) {
        const u32 place = source_use(run->sources[i]);
        darray_push(places, place);
    }
    sources_drop(entry->sources);
    entry->sources = places;
}

static b8 on_file_changed(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    (void)code;
    (void)sender;
    (void)listener;
    const u32 count = state_ptr ? (u32)darray_length(state_ptr->sources) : 0;
    for (u32 i = 0; i < count; ++i) {
        SOURCE* source = &state_ptr->sources[i];
        if (!source->path || source->watch != context.data.u32[0]) continue;
        source->has_changed = true;
        state_ptr->have_sources_changed = true;
        // It may be at another place now.
        if (!filesystem_exists(source->path)) state_ptr->needs_scan = true;
    }
    return false;  // Others may watch the same file.
}
//END Sources

//START Loading
void asset_load_source_add(ASSET_LOAD* load, const char* path) {
    RUN* run = (RUN*)load;
    char* copy = text_copy(path);
    darray_push(run->sources, copy);
}

void asset_load_preview_show(ASSET_LOAD* load) {
    RUN* run = (RUN*)load;
    atomic_store_explicit(&run->has_preview, true, memory_order_release);
    atomic_fetch_add_explicit(&state_ptr->previews_shown, 1u, memory_order_release);
}

static void run_free(RUN* run) {
    RUN** link = &state_ptr->runs;
    while (*link != run) link = &(*link)->next;
    *link = run->next;
    --state_ptr->run_count;
    if (run->kind->discard) run->kind->discard(run->load.data);
    const u32 count = (u32)darray_length(run->sources);
    for (u32 i = 0; i < count; ++i) yfree(run->sources[i]);
    darray_destroy(run->sources);
    yfree(run->name);
    if (run->load.data) yfree(run->load.data);
    if (run->load.preview) yfree(run->load.preview);
    yfree(run);
}

static void next_value_drop(ENTRY* entry) {
    if (!entry->next_value) return;
    state_ptr->kinds[entry->kind].destroy(entry->next_value);
    entry->next_value = 0;
    --state_ptr->waiting_count;
}

static void value_replace(ENTRY* entry, void* value) {
    void* old = entry->value;
    entry->value = value;
    if (old && old != value) state_ptr->kinds[entry->kind].destroy(old);
}

static void preview_take(ENTRY* entry, RUN* run) {
    if (run->is_preview_taken || !atomic_load_explicit(&run->has_preview, memory_order_acquire)) return;
    run->is_preview_taken = true;
    memcpy(entry->preview, run->load.preview, state_ptr->kinds[entry->kind].preview_size);
    entry->has_preview = true;
}

static void load_start(u32 index);

static void load_ended(RUN* run, b8 is_loaded) {
    if (!run->is_wanted) {
        run_free(run);
        return;
    }
    ENTRY* entry = state_ptr->entries[run->entry];
    const u32 index = run->entry;
    const ASSET_KIND* kind = &state_ptr->kinds[entry->kind];
    const b8 was_ready = entry->state == ASSET_STATE_READY;
    preview_take(entry, run);
    sources_set(entry, run);
    void* value = is_loaded ? kind->finish(&run->load, entry->value) : 0;
    const E_ASSET_USABLE usable = value && was_ready && value != entry->value && kind->usable ? kind->usable(value) : ASSET_USABLE_YES;
    if (usable == ASSET_USABLE_NEVER) {
        kind->destroy(value);
        value = 0;
    }
    entry->run = 0;
    if (!value) {
        entry->state = was_ready ? ASSET_STATE_READY : ASSET_STATE_FAILED;
        if (was_ready) PRINT_WARNING("The %s '%s' stays as it was before.", kind->name, entry->path[0] ? entry->path : entry->name);
    } else if (usable == ASSET_USABLE_LATER) {
        next_value_drop(entry);
        entry->next_value = value;
        ++state_ptr->waiting_count;
    } else {
        next_value_drop(entry);
        value_replace(entry, value);
        entry->state = ASSET_STATE_READY;
        if (was_ready) PRINT_INFO("The %s '%s' has changed.", kind->name, entry->path[0] ? entry->path : entry->name);
    }
    run_free(run);
    // Its file has changed again meanwhile.
    if (entry->needs_reload && !state_ptr->needs_scan && !state_ptr->look) load_start(index);
    revision_bump();
}

static void on_job_success(void* params) {
    if (state_ptr) load_ended(*(RUN**)params, true);
}

static void on_job_fail(void* params) {
    if (state_ptr) load_ended(*(RUN**)params, false);
}

static b8 job_run(void* params, void* result) {
    RUN* run = *(RUN**)params;
    *(RUN**)result = run;
    return run->kind->load(&run->load);
}

static void load_start(u32 index) {
    ENTRY* entry = state_ptr->entries[index];
    if (entry->run) {
        entry->needs_reload = true;
        state_ptr->needs_reloads = true;
        return;
    }
    entry->needs_reload = false;
    const ASSET_KIND* kind = &state_ptr->kinds[entry->kind];
    RUN* run = yallocate_aligned(sizeof(RUN), 8, MEMORY_TAG_RESOURCE);
    yzero_memory(run, sizeof(RUN));
    run->kind = kind;
    run->name = text_copy(entry->path[0] ? entry->path : entry->name);
    run->sources = darray_create(char*);
    run->entry = index;
    run->is_wanted = true;
    run->load.name = run->name;
    run->load.id = entry->id;
    if (kind->data_size) {
        run->load.data = yallocate_aligned(kind->data_size, 16, MEMORY_TAG_RESOURCE);
        yzero_memory(run->load.data, kind->data_size);
    }
    if (kind->preview_size) {
        run->load.preview = yallocate_aligned(kind->preview_size, 16, MEMORY_TAG_RESOURCE);
        yzero_memory(run->load.preview, kind->preview_size);
    }
    run->next = state_ptr->runs;
    state_ptr->runs = run;
    ++state_ptr->run_count;
    entry->run = run;
    if (entry->state != ASSET_STATE_READY) entry->state = ASSET_STATE_LOADING;
    // The jobs of a program that ends are dropped without a word, so the run belongs to this file and not to the job.
    job_system_submit(job_create(job_run, on_job_success, on_job_fail, &run, sizeof(run), sizeof(run)));
}
//END Loading

//START Entries
static u32 entry_create(u32 kind_index, const char* name, const IDENTITY* identity) {
    const ASSET_KIND* kind = &state_ptr->kinds[kind_index];
    u32 index;
    ENTRY* entry;
    if (darray_length(state_ptr->free_entries)) {
        darray_pop(state_ptr->free_entries, &index);
        entry = state_ptr->entries[index];
    } else {
        index = (u32)darray_length(state_ptr->entries);
        entry = yallocate_aligned(sizeof(ENTRY), 8, MEMORY_TAG_RESOURCE);
        yzero_memory(entry, sizeof(ENTRY));
        darray_push(state_ptr->entries, entry);
    }
    const u32 generation = entry->generation + 1 ? entry->generation + 1 : 1;
    *entry = (ENTRY){.generation = generation, .kind = kind_index, .is_used = true, .is_id_registered = identity->is_registered,
                     .name = text_copy(name), .path = text_copy(identity->path)};
    id_set(index, identity->id);
    if (kind->preview_size) {
        entry->preview = yallocate_aligned(kind->preview_size, 16, MEMORY_TAG_RESOURCE);
        yzero_memory(entry->preview, kind->preview_size);
    }
    if (kind->create) entry->value = kind->create(name);
    return index;
}

static void entry_free(u32 index) {
    ENTRY* entry = state_ptr->entries[index];
    const ASSET_KIND* kind = &state_ptr->kinds[entry->kind];
    if (entry->run) entry->run->is_wanted = false;
    entry->run = 0;
    names_remove(entry);
    id_clear(index);
    sources_drop(entry->sources);
    entry->sources = 0;
    entry->is_used = false;
    next_value_drop(entry);
    void* value = entry->value;
    entry->value = 0;
    // This can release others.
    if (value) kind->destroy(value);
    yfree(entry->name);
    yfree(entry->path);
    if (entry->preview) yfree(entry->preview);
    entry->name = entry->path = 0;
    entry->preview = 0;
    darray_push(state_ptr->free_entries, index);
}

// Also what those had that go here.
static void released_free(void) {
    for (u32 i = 0; i < darray_length(state_ptr->release_list); ++i) {
        const u32 index = state_ptr->release_list[i];
        ENTRY* entry = state_ptr->entries[index];
        entry->is_in_release_list = false;
        if (entry->is_used && !entry->reference_count) entry_free(index);
    }
    darray_length_set(state_ptr->release_list, 0);
}
//END Entries

//START Using assets
u32 asset_system_kind_add(const ASSET_KIND* kind) {
    if (!state_ptr) return INVALID_ID;
    u32 index = 0;
    while (index < state_ptr->kind_count && strcmp(state_ptr->kinds[index].name, kind->name) != 0) ++index;
    if (index == KINDS_MAX) {
        PRINT_ERROR("There are too many kinds of assets for '%s'.", kind->name);
        return INVALID_ID;
    }
    state_ptr->kinds[index] = *kind;
    if (index == state_ptr->kind_count) ++state_ptr->kind_count;
    return index;
}

ASSET_HANDLE asset_system_acquire(u32 kind, const char* name) {
    if (!state_ptr || kind >= state_ptr->kind_count || !name || !name[0]) return (ASSET_HANDLE){0};
    const u64 hash = text_hash(name);
    u32 index = name_find(kind, name, hash);
    if (index == NONE) {
        IDENTITY identity;
        identify(kind, name, &identity);
        index = id_find(kind, identity.id);
        const b8 is_new = index == NONE;
        if (is_new) index = entry_create(kind, name, &identity);
        name_add(index, name, hash);
        if (is_new) load_start(index);
    }
    ++state_ptr->entries[index]->reference_count;
    return handle_of(index);
}

ASSET_HANDLE asset_system_acquire_id(u32 kind, ASSET_ID id) {
    char name[8 + UUID_TEXT_SIZE] = "asset://";
    asset_id_to_string(id, name + 8);
    return asset_id_is_valid(id) ? asset_system_acquire(kind, name) : (ASSET_HANDLE){0};
}

b8 asset_system_reference_add(ASSET_HANDLE handle) {
    ENTRY* entry = entry_get(handle);
    if (entry) ++entry->reference_count;
    return entry != 0;
}

void asset_system_release(ASSET_HANDLE handle) {
    if (!state_ptr || !handle.generation) return;
    ENTRY* entry = entry_get(handle);
    if (!entry || !entry->reference_count) {
        PRINT_WARNING("An asset was released that is gone already (place %u, generation %u).", handle.index, handle.generation);
        return;
    }
    if (--entry->reference_count || entry->is_in_release_list) return;
    entry->is_in_release_list = true;
    darray_push(state_ptr->release_list, handle.index);
}

ASSET_HANDLE asset_system_find(u32 kind, const char* name) {
    if (!state_ptr || kind >= state_ptr->kind_count || !name || !name[0]) return (ASSET_HANDLE){0};
    u32 index = name_find(kind, name, text_hash(name));
    if (index == NONE) {
        IDENTITY identity;
        identify(kind, name, &identity);
        index = id_find(kind, identity.id);
    }
    return index == NONE ? (ASSET_HANDLE){0} : handle_of(index);
}

void* asset_system_value_get(ASSET_HANDLE handle, u32 kind) {
    const ENTRY* entry = entry_get(handle);
    return entry && entry->kind == kind ? entry->value : 0;
}

E_ASSET_STATE asset_system_state_get(ASSET_HANDLE handle) {
    const ENTRY* entry = entry_get(handle);
    return entry ? entry->state : ASSET_STATE_NONE;
}

const void* asset_system_preview_get(ASSET_HANDLE handle) {
    const ENTRY* entry = entry_get(handle);
    return entry && entry->has_preview ? entry->preview : 0;
}

void asset_system_wait(ASSET_HANDLE handle) {
    const ENTRY* entry = entry_get(handle);
    if (entry && entry->run) job_system_drain();
}

u64 asset_system_revision_get(void) {
    return state_ptr ? state_ptr->revision : 0;
}

void asset_system_reload(ASSET_HANDLE handle) {
    if (entry_get(handle)) load_start(handle.index);
}

void asset_system_part_reload(ASSET_HANDLE handle) {
    static const char cooked[] = ASSET_COOKED_MOUNT "://";
    const ENTRY* entry = entry_get(handle);
    if (!entry || strncmp(entry->name, cooked, sizeof(cooked) - 1) != 0) return;
    if (!entry->run || entry->state == ASSET_STATE_LOADING) load_start(handle.index);
}

u32 asset_system_place_count(void) {
    return state_ptr ? (u32)darray_length(state_ptr->entries) : 0;
}

b8 asset_system_place_get(u32 place, ASSET_USE* out_use) {
    if (place >= asset_system_place_count() || !state_ptr->entries[place]->is_used) return false;
    const ENTRY* entry = state_ptr->entries[place];
    *out_use = (ASSET_USE){.handle = {place, entry->generation}, .kind = entry->kind, .kind_name = state_ptr->kinds[entry->kind].name, .id = entry->id, .path = entry->path,
                           .reference_count = entry->reference_count, .state = entry->state};
    return true;
}
//END Using assets

//START Looking for files, and importing
static void look_start(b8 write_ids);

static b8 look_run(void* params, void* result) {
    LOOK* look = *(LOOK**)params;
    *(LOOK**)result = look;
    look->scan = asset_registry_scan_prepare(look->registry, look->write_ids);
    return true;
}

static void look_ended(void* params) {
    LOOK* look = *(LOOK**)params;
    if (!state_ptr || state_ptr->look != look) return;
    state_ptr->look = 0;
    const u64 revision = asset_registry_revision_get(look->registry);
    if (!asset_registry_scan_apply(look->scan, 0) && revision != look->revision) {
        // Something else changed the list meanwhile.
        state_ptr->needs_scan = true;
        state_ptr->needs_ids = state_ptr->needs_ids || look->write_ids;
    }
    state_ptr->needs_old_free = true;
    engine_request_redraw();
    yfree(look);
}

static void look_start(b8 write_ids) {
    ASSET_REGISTRY* registry = resource_system_registry();
    if (!registry) return;
    LOOK* look = yallocate_aligned(sizeof(LOOK), 8, MEMORY_TAG_RESOURCE);
    *look = (LOOK){.registry = registry, .revision = asset_registry_revision_get(registry), .write_ids = write_ids};
    state_ptr->look = look;
    job_system_submit(job_create(look_run, look_ended, look_ended, &look, sizeof(look), sizeof(look)));
}

void asset_system_look(b8 write_ids) {
    if (!state_ptr || !asset_system_is_watching()) return;
    state_ptr->needs_scan = true;
    state_ptr->needs_ids = state_ptr->needs_ids || write_ids;
    engine_request_redraw();  // it starts with the next update
}

b8 asset_system_is_looking(void) {
    return state_ptr && (state_ptr->look || state_ptr->needs_scan);
}

static IMPORT* import_find(ASSET_ID id) {
    const u32 count = state_ptr ? (u32)darray_length(state_ptr->imports) : 0;
    for (u32 i = 0; i < count; ++i) {
        if (asset_id_equal(state_ptr->imports[i]->id, id)) return state_ptr->imports[i];
    }
    return 0;
}

static void import_start(IMPORT* import);

static b8 import_run(void* params, void* result) {
    IMPORT* import = *(IMPORT**)params;
    *(IMPORT**)result = import;
#ifdef YASSETS_COOKED_ONLY
    return false;
#else
    return asset_cook(import->cooker, import->id, 0);
#endif
}

static void import_ended(IMPORT* import, b8 is_done) {
    if (!state_ptr) return;
    import->state = is_done ? ASSET_IMPORT_DONE : ASSET_IMPORT_FAILED;
    if (import->is_again) {
        import_start(import);
        return;
    }
    const u32 count = is_done && import->is_reload ? (u32)darray_length(state_ptr->entries) : 0;
    for (u32 i = 0; i < count; ++i) {
        const ENTRY* entry = state_ptr->entries[i];
        if (entry->is_used && !entry->is_unloaded && asset_id_equal(entry->id, import->id)) load_start(i);
    }
    import->is_reload = false;
    engine_request_redraw();
}

static void on_import_success(void* params) {
    import_ended(*(IMPORT**)params, true);
}

static void on_import_fail(void* params) {
    import_ended(*(IMPORT**)params, false);
}

static void import_start(IMPORT* import) {
    import->state = ASSET_IMPORT_RUNNING;
    import->is_again = false;
    job_system_submit(job_create(import_run, on_import_success, on_import_fail, &import, sizeof(import), sizeof(import)));
}

b8 asset_system_import(ASSET_ID id, b8 is_reload) {
    ASSET_COOKER* cooker = resource_system_cooker();
    ASSET_INFO info;
    if (!state_ptr || !cooker || !asset_registry_get(resource_system_registry(), id, &info)) return false;
    if (info.key[0]) id = info.file_id;
    if (info.key[0] ? !asset_registry_get(resource_system_registry(), id, &info) : false) return false;
    if (info.type != ASSET_TYPE_MODEL && info.type != ASSET_TYPE_TEXTURE) {
        // Those are read as they are.
        const u32 count = is_reload ? (u32)darray_length(state_ptr->entries) : 0;
        for (u32 i = 0; i < count; ++i) {
            const ENTRY* entry = state_ptr->entries[i];
            if (entry->is_used && !entry->is_unloaded && asset_id_equal(entry->id, id)) load_start(i);
        }
        return is_reload;
    }
    IMPORT* import = import_find(id);
    if (!import) {
        import = yallocate_aligned(sizeof(IMPORT), 8, MEMORY_TAG_RESOURCE);
        *import = (IMPORT){.id = id};
        darray_push(state_ptr->imports, import);
    }
    import->cooker = cooker;
    import->is_reload = import->is_reload || is_reload;
    if (import->state == ASSET_IMPORT_RUNNING) {
        import->is_again = true;
    } else {
        import_start(import);
    }
    return true;
}

E_ASSET_IMPORT asset_system_import_state(ASSET_ID id) {
    const IMPORT* import = import_find(id);
    return import ? import->state : ASSET_IMPORT_NONE;
}
//END Looking for files, and importing

//START Changes
// Files have other places, or IDs that weren't known before.
static void entries_refresh(void) {
    const u32 count = (u32)darray_length(state_ptr->entries);
    for (u32 i = 0; i < count; ++i) {
        ENTRY* entry = state_ptr->entries[i];
        if (!entry->is_used) continue;
        IDENTITY now = {0};
        const b8 is_known = registry_get(entry->id, &now);
        if (!is_known && (!entry->is_id_registered || !entry->path[0])) identify(entry->kind, entry->name, &now);
        // Without its file it stays as it is.
        if (!asset_id_is_valid(now.id) || (!now.path[0] && entry->path[0])) continue;
        if (!asset_id_equal(now.id, entry->id)) {
            if (id_find(entry->kind, now.id) != NONE) continue;
            id_clear(i);
            id_set(i, now.id);
        }
        entry->is_id_registered = now.is_registered;
        const b8 is_moved = strcmp(now.path, entry->path) != 0;
        if (is_moved) {
            if (entry->path[0]) PRINT_INFO("'%s' is '%s' now.", entry->path, now.path);
            yfree(entry->path);
            entry->path = text_copy(now.path);
        }
        if (is_moved || entry->state == ASSET_STATE_FAILED) entry->needs_reload = state_ptr->needs_reloads = true;
    }
}

static void changed_sources_find(void) {
    const u32 count = (u32)darray_length(state_ptr->entries);
    for (u32 i = 0; i < count; ++i) {
        ENTRY* entry = state_ptr->entries[i];
        const u32 source_count = entry->is_used && entry->sources ? (u32)darray_length(entry->sources) : 0;
        for (u32 s = 0; s < source_count; ++s) {
            if (state_ptr->sources[entry->sources[s]].has_changed) entry->needs_reload = state_ptr->needs_reloads = true;
        }
    }
    const u32 source_count = (u32)darray_length(state_ptr->sources);
    for (u32 i = 0; i < source_count; ++i) state_ptr->sources[i].has_changed = false;
}

static void reloads_start(void) {
    state_ptr->needs_reloads = false;
    const u32 count = (u32)darray_length(state_ptr->entries);
    for (u32 i = 0; i < count; ++i) {
        ENTRY* entry = state_ptr->entries[i];
        if (!entry->is_used || !entry->needs_reload || entry->is_unloaded) continue;
        if (entry->path[0] && !filesystem_exists(entry->path) && entry->state == ASSET_STATE_READY && asset_system_is_watching()) {
            entry->needs_reload = false;
            PRINT_WARNING("The file '%s' is gone. What was loaded of it stays.", entry->path);
            continue;
        }
        load_start(i);
    }
}

static void waiting_look(void) {
    const u32 count = (u32)darray_length(state_ptr->entries);
    for (u32 i = 0; i < count && state_ptr->waiting_count; ++i) {
        ENTRY* entry = state_ptr->entries[i];
        if (!entry->is_used || !entry->next_value) continue;
        const ASSET_KIND* kind = &state_ptr->kinds[entry->kind];
        const E_ASSET_USABLE usable = kind->usable(entry->next_value);
        if (usable == ASSET_USABLE_LATER) continue;
        if (usable == ASSET_USABLE_NEVER) {
            next_value_drop(entry);
            PRINT_WARNING("The %s '%s' stays as it was before.", kind->name, entry->path[0] ? entry->path : entry->name);
            continue;
        }
        void* value = entry->next_value;
        entry->next_value = 0;
        --state_ptr->waiting_count;
        value_replace(entry, value);
        PRINT_INFO("The %s '%s' has changed.", kind->name, entry->path[0] ? entry->path : entry->name);
        revision_bump();
    }
}

static void previews_look(void) {
    const u32 shown = atomic_load_explicit(&state_ptr->previews_shown, memory_order_acquire);
    if (shown == state_ptr->previews_seen) return;
    state_ptr->previews_seen = shown;
    for (RUN* run = state_ptr->runs; run; run = run->next) {
        if (run->is_wanted) preview_take(state_ptr->entries[run->entry], run);
    }
    revision_bump();
}

void asset_system_update(void) {
    if (!state_ptr) return;
    released_free();
    previews_look();
    if (state_ptr->waiting_count) waiting_look();
    if (state_ptr->have_sources_changed) {
        state_ptr->have_sources_changed = false;
        changed_sources_find();
    }
    ASSET_REGISTRY* registry = resource_system_registry();
    if (state_ptr->needs_scan && !state_ptr->look) {
        const b8 needs_ids = state_ptr->needs_ids;
        state_ptr->needs_scan = state_ptr->needs_ids = false;
        look_start(needs_ids);
    }
    const u64 registry_revision = registry ? asset_registry_revision_get(registry) : 0;
    if (registry_revision != state_ptr->registry_revision) {
        state_ptr->registry_revision = registry_revision;
        state_ptr->needs_old_free = true;
        entries_refresh();
    }
    if (state_ptr->needs_reloads && !asset_system_is_looking()) reloads_start();
    // Jobs may still read texts of the lists from before.
    if (state_ptr->needs_old_free && registry && job_system_is_idle()) {
        state_ptr->needs_old_free = false;
        asset_registry_old_free(registry);
    }
}
//END Changes

//START Start and end
b8 asset_system_init(u64* memory_requirement, void* memory, void* config) {
    (void)config;
    *memory_requirement = sizeof(ASSET_SYSTEM_STATE);
    if (!memory) return true;
    yzero_memory(memory, sizeof(ASSET_SYSTEM_STATE));
    state_ptr = memory;
    state_ptr->entries = darray_create(ENTRY*);
    state_ptr->free_entries = darray_create(u32);
    state_ptr->release_list = darray_create(u32);
    state_ptr->sources = darray_create(SOURCE);
    state_ptr->imports = darray_create(IMPORT*);
    state_ptr->revision = 1;
    for (u32 i = 0; i < BUCKET_COUNT; ++i) state_ptr->id_buckets[i] = NONE;
    ASSET_REGISTRY* registry = resource_system_registry();
    state_ptr->registry_revision = registry ? asset_registry_revision_get(registry) : 0;
    event_register(EVENT_CODE_FILE_CHANGED, state_ptr, on_file_changed);
    return true;
}

void asset_system_shutdown(void* memory) {
    (void)memory;
    if (!state_ptr) return;
    event_unregister(EVENT_CODE_FILE_CHANGED, state_ptr, on_file_changed);
    // Those that use others first: they were added after them.
    for (u32 kind = state_ptr->kind_count; kind-- > 0;) {
        for (u32 i = 0; i < darray_length(state_ptr->entries); ++i) {
            if (state_ptr->entries[i]->is_used && state_ptr->entries[i]->kind == kind) entry_free(i);
        }
    }
    while (state_ptr->runs) run_free(state_ptr->runs);
    for (u32 i = 0; i < darray_length(state_ptr->entries); ++i) yfree(state_ptr->entries[i]);
    darray_destroy(state_ptr->entries);
    darray_destroy(state_ptr->free_entries);
    darray_destroy(state_ptr->release_list);
    darray_destroy(state_ptr->sources);
    if (state_ptr->look) {
        if (state_ptr->look->scan) asset_registry_scan_apply(state_ptr->look->scan, 0);
        yfree(state_ptr->look);
    }
    for (u32 i = 0; i < darray_length(state_ptr->imports); ++i) yfree(state_ptr->imports[i]);
    darray_destroy(state_ptr->imports);
    state_ptr = 0;
}

void asset_system_gpu_release(void) {
    if (!state_ptr) return;
    for (u32 kind = state_ptr->kind_count; kind-- > 0;) {
        if (!state_ptr->kinds[kind].uses_gpu) continue;
        for (u32 i = 0; i < darray_length(state_ptr->entries); ++i) {
            ENTRY* entry = state_ptr->entries[i];
            if (!entry->is_used || entry->kind != kind) continue;
            next_value_drop(entry);
            void* value = entry->value;
            entry->value = 0;
            entry->state = ASSET_STATE_LOADING;
            entry->is_unloaded = true;
            if (value) state_ptr->kinds[kind].destroy(value);
        }
    }
    released_free();
    ++state_ptr->revision;
}

void asset_system_gpu_restore(void) {
    if (!state_ptr) return;
    // Only what is there now: those can bring others with them.
    const u32 count = (u32)darray_length(state_ptr->entries);
    for (u32 pass = 0; pass < 2; ++pass) {
        for (u32 i = 0; i < count; ++i) {
            ENTRY* entry = state_ptr->entries[i];
            if (!entry->is_used || !entry->is_unloaded) continue;
            if (!pass && state_ptr->kinds[entry->kind].create) entry->value = state_ptr->kinds[entry->kind].create(entry->name);
            if (!pass) continue;
            entry->is_unloaded = false;
            load_start(i);
        }
    }
}
//END Start and end
