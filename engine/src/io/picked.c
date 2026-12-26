#include "io/picked.h"

#include "core/event.h"
#include "core/logger.h"
#include "core/ymutex.h"
#include "platform/platform.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define PREFIX PICKED_PREFIX
#define PREFIX_LENGTH (sizeof(PREFIX) - 1)
#define SAVE_WAIT_SECONDS 10.0  // at the end of the program

// Memory comes from malloc: other threads use it, also while the engine's own memory goes away.
typedef struct NODE {
    char* name;  // 0: free, or released
    u32 parent;  // 0: chosen itself
    u32 first_child, next;
    u64 reference;
    u64 size;
    i64 modified;
    b8 is_folder, is_writable, is_listed;
} NODE;

typedef struct ENDED_SAVE {
    u32 node;
    E_FILE_SAVE_RESULT result;
} ENDED_SAVE;

static struct {
    YMUTEX mutex;
    b8 is_started;
    const PICKED_BACKEND* backend;
    NODE* nodes;  // the first one is never used
    u32 count, capacity;
    ENDED_SAVE* ended;
    u32 ended_count, ended_capacity;
    _Atomic u32 has_ended;
    _Atomic u32 open_saves;
    const char* saved_path;  // during EVENT_CODE_FILE_SAVED
} picked;

static void lock(void) { ymutex_lock(&picked.mutex); }
static void unlock(void) { ymutex_unlock(&picked.mutex); }

//START Nodes. All with the lock held
static u32 child_find(u32 parent, const char* name, u64 length) {
    for (u32 at = picked.nodes[parent].first_child; at; at = picked.nodes[at].next) {
        const char* its = picked.nodes[at].name;
        if (its && strlen(its) == length && memcmp(its, name, length) == 0) return at;
    }
    return 0;
}

static u32 node_add(u32 parent, const PICKED_ITEM* item) {
    if (picked.count + 1 >= picked.capacity) {
        const u32 capacity = picked.capacity ? picked.capacity * 2 : 16;
        NODE* nodes = realloc(picked.nodes, sizeof(NODE) * capacity);
        if (!nodes) return 0;
        if (!picked.capacity) {
            memset(nodes, 0, sizeof(NODE));
            picked.count = 1;
        }
        picked.nodes = nodes;
        picked.capacity = capacity;
    }
    const u64 length = strlen(item->name);
    char* name = malloc(length + 1);
    if (!name) return 0;
    memcpy(name, item->name, length + 1);
    for (char* c = name; *c; ++c) {
        if (*c == '/') *c = '_';  // some of Android's names have it
    }
    const u32 node = picked.count++;
    picked.nodes[node] = (NODE){.name = name, .parent = parent, .reference = item->reference, .size = item->size, .modified = item->modified,
                                .is_folder = item->is_folder, .is_writable = parent ? picked.nodes[parent].is_writable : item->is_writable,
                                .is_listed = item->is_listed};
    if (parent) {
        picked.nodes[node].next = picked.nodes[parent].first_child;
        picked.nodes[parent].first_child = node;
    }
    return node;
}

typedef struct FOUND {
    u32 node;       // 0: there is none
    u32 parent;     // the folder that has it or would have it. 0: none
    const char* name;  // in the path: what is missing, up to its next / or end
    u64 name_length;
    b8 is_last;     // only the last part is missing
    u32 unlisted;   // a folder on the way that has to be read first
} FOUND;

static FOUND node_find(const char* path) {
    FOUND found = {0};
    if (!picked.is_started || !filesystem_is_picked(path)) return found;
    char* end;
    const u64 root = strtoull(path + PREFIX_LENGTH, &end, 10);
    if (end == path + PREFIX_LENGTH || *end != '/' || root == 0 || root >= picked.count) return found;
    const NODE* node = &picked.nodes[root];
    const char* at = end + 1;
    u64 length = strcspn(at, "/");
    if (!node->name || node->parent || strlen(node->name) != length || memcmp(node->name, at, length) != 0) return found;
    found.node = (u32)root;
    for (at += length; *at; at += length) {
        while (*at == '/') at++;
        length = strcspn(at, "/");
        if (!length) break;
        if (!picked.nodes[found.node].is_folder || (length == 2 && memcmp(at, "..", 2) == 0)) return (FOUND){0};
        if (length == 1 && *at == '.') continue;
        const u32 child = child_find(found.node, at, length);
        if (child) {
            found.node = child;
            continue;
        }
        found.parent = found.node;
        found.unlisted = picked.nodes[found.node].is_listed ? 0 : found.node;
        found.node = 0;
        found.name = at;
        found.name_length = length;
        at += length;
        while (*at == '/') at++;
        found.is_last = !*at;
        return found;
    }
    found.parent = picked.nodes[found.node].parent;
    return found;
}
//END Nodes

// Reads a folder that wasn't read when it was chosen. False: it can't, such as on the web's main thread.
static b8 folder_list(u32 node) {
    lock();
    const b8 is_listed = picked.nodes[node].is_listed;
    const u64 reference = picked.nodes[node].reference;
    unlock();
    if (is_listed) return true;
    if (!picked.backend->list(node, reference)) return false;
    lock();
    picked.nodes[node].is_listed = true;
    unlock();
    return true;
}

// As node_find, and reads the folders on the way. The lock is held when it returns.
static FOUND node_reach(const char* path) {
    if (!picked.is_started) return (FOUND){0};
    lock();
    for (;;) {
        const FOUND found = node_find(path);
        if (!found.unlisted) return found;
        unlock();
        const b8 is_listed = folder_list(found.unlisted);
        lock();
        if (!is_listed) return found;
    }
}
// node_reach took the lock only if there is one.
static void reached(void) {
    if (picked.is_started) unlock();
}

u32 picked_add(u32 parent, const PICKED_ITEM* item) {
    lock();
    u32 node = parent ? child_find(parent, item->name, strlen(item->name)) : 0;
    if (node) {
        // Made or changed by the program meanwhile, or read by two threads.
        const u64 reference = item->reference;
        unlock();
        if (picked.backend->release) picked.backend->release(reference);
        return node;
    }
    node = node_add(parent, item);
    unlock();
    return node;
}

static u32 path_write(u32 node, char* out, u32 size) {
    char number[32];
    u32 length = 0;
    for (u32 at = node; at; at = picked.nodes[at].parent) {
        length += (u32)strlen(picked.nodes[at].name) + 1;
        if (!picked.nodes[at].parent) length += PREFIX_LENGTH + (u32)snprintf(number, sizeof(number), "%u", at);
    }
    if (!out || length >= size) return length;
    u32 end = length;
    out[end] = 0;
    for (u32 at = node; at; at = picked.nodes[at].parent) {
        const u32 name = (u32)strlen(picked.nodes[at].name);
        memcpy(out + end - name, picked.nodes[at].name, name);
        end -= name + 1;
        out[end] = '/';
    }
    memcpy(out, PREFIX, PREFIX_LENGTH);
    memcpy(out + PREFIX_LENGTH, number, end - PREFIX_LENGTH);
    return length;
}

u32 picked_path_get(u32 node, char* out, u32 size) {
    if (!picked.is_started) return 0;
    lock();
    const u32 length = node && node < picked.count && picked.nodes[node].name ? path_write(node, out, size) : 0;
    unlock();
    return length;
}

u64 picked_reference_get(const char* path) {
    const FOUND found = node_reach(path);
    const u64 reference = found.node ? picked.nodes[found.node].reference : 0;
    reached();
    return reference;
}

static b8 picked_info(const char* path, FILESYSTEM_ENTRY* out_entry) {
    const FOUND found = node_reach(path);
    if (found.node && out_entry) {
        const NODE* node = &picked.nodes[found.node];
        *out_entry = (FILESYSTEM_ENTRY){.is_folder = node->is_folder, .is_hidden = node->name[0] == '.', .size = node->size, .modified = node->modified};
    }
    reached();
    return found.node != 0;
}

static b8 picked_is_writable(const char* path) {
    const FOUND found = node_reach(path);
    const u32 node = found.node ? found.node : found.parent;
    const b8 is_writable = node && picked.nodes[node].is_writable;
    reached();
    return is_writable;
}

static b8 picked_visit(const char* path, PFN_filesystem_visit function, void* user) {
    FOUND found = node_reach(path);
    const b8 is_folder = found.node && picked.nodes[found.node].is_folder;
    reached();
    if (!is_folder) return false;
    if (!folder_list(found.node)) return false;
    // A copy: the function may use the files, and other threads too.
    lock();
    u32 count = 0;
    u64 bytes = 0;
    for (u32 at = picked.nodes[found.node].first_child; at; at = picked.nodes[at].next) {
        if (!picked.nodes[at].name) continue;
        count++;
        bytes += strlen(picked.nodes[at].name) + 1;
    }
    FILESYSTEM_ENTRY* entries = malloc(sizeof(FILESYSTEM_ENTRY) * count + bytes + 1);
    if (entries) {
        char* names = (char*)(entries + count);
        // The newest is first in the list.
        u32 i = count;
        for (u32 at = picked.nodes[found.node].first_child; at; at = picked.nodes[at].next) {
            const NODE* node = &picked.nodes[at];
            if (!node->name) continue;
            const u64 length = strlen(node->name) + 1;
            memcpy(names, node->name, length);
            entries[--i] = (FILESYSTEM_ENTRY){names, node->is_folder, names[0] == '.', node->size, node->modified};
            names += length;
        }
    }
    unlock();
    for (u32 i = 0; entries && i < count && function(&entries[i], user); ++i) {}
    free(entries);
    return entries != 0;
}

// Makes what is missing at the end of a path. The lock isn't held.
static u32 child_create(const FOUND* found, b8 is_folder) {
    char* name = malloc(found->name_length + 1);
    if (!name) return 0;
    memcpy(name, found->name, found->name_length);
    name[found->name_length] = 0;
    lock();
    const u64 parent = picked.nodes[found->parent].reference;
    const b8 is_writable = picked.nodes[found->parent].is_writable;
    unlock();
    PICKED_ITEM item = {.name = name, .is_folder = is_folder, .is_listed = is_folder};
    u32 node = 0;
    if (is_writable && picked.backend->create(parent, name, is_folder, &item.reference)) node = picked_add(found->parent, &item);
    free(name);
    return node;
}

static b8 picked_folder_create(const char* path) {
    const FOUND found = node_reach(path);
    reached();
    return !found.node && found.parent && found.is_last && !found.unlisted && child_create(&found, true) != 0;
}

static b8 picked_remove(const char* path) {
    const FOUND found = node_reach(path);
    // Not what was chosen itself: a browser can't, and the user chose the file, not that it goes.
    const b8 can = found.node && found.parent && picked.nodes[found.node].is_writable && !(picked.nodes[found.node].is_folder && picked.nodes[found.node].first_child);
    const u64 reference = can ? picked.nodes[found.node].reference : 0;
    reached();
    if (!can || !picked.backend->remove(reference)) return false;
    lock();
    for (u32* at = &picked.nodes[found.parent].first_child; *at; at = &picked.nodes[*at].next) {
        if (*at != found.node) continue;
        *at = picked.nodes[found.node].next;
        break;
    }
    free(picked.nodes[found.node].name);
    picked.nodes[found.node].name = 0;
    unlock();
    return true;
}

static void* picked_open(const char* path, b8 for_writing) {
    FOUND found = node_reach(path);
    const b8 is_folder = found.node && picked.nodes[found.node].is_folder;
    u64 reference = found.node ? picked.nodes[found.node].reference : 0;
    const b8 is_writable = found.node && picked.nodes[found.node].is_writable;
    reached();
    if (is_folder) return 0;
    if (!for_writing) return found.node ? picked.backend->read(reference, path) : 0;
    while (!found.node && found.parent && !found.unlisted) {
        const b8 is_last = found.is_last;
        if (!child_create(&found, !is_last)) return 0;
        found = node_reach(path);
        reference = found.node ? picked.nodes[found.node].reference : 0;
        reached();
        if (is_last) break;
    }
    if (!found.node) return 0;
    if (!is_writable && !picked_is_writable(path)) {
        PRINT_ERROR("'%s' can only be read.", path);
        return 0;
    }
    atomic_fetch_add(&picked.open_saves, 1);
    void* file = picked.backend->write(found.node, reference, path);
    if (!file) atomic_fetch_sub(&picked.open_saves, 1);
    return file;
}

// The lock is held.
static void node_release(u32 node, u64* references, u32* count) {
    for (u32 at = picked.nodes[node].first_child; at; at = picked.nodes[at].next) node_release(at, references, count);
    if (!picked.nodes[node].name) return;
    free(picked.nodes[node].name);
    references[(*count)++] = picked.nodes[node].reference;
    picked.nodes[node] = (NODE){.next = picked.nodes[node].next};
}

static void picked_release(const char* path) {
    const FOUND found = node_reach(path);
    u64* references = found.node && !found.parent ? malloc(sizeof(u64) * picked.count) : 0;
    u32 count = 0;
    if (references) node_release(found.node, references, &count);
    reached();
    for (u32 i = 0; i < count; ++i) picked.backend->release(references[i]);
    free(references);
}

static const PICKED_FILES files = {picked_visit, picked_info, picked_is_writable, picked_folder_create, picked_remove, picked_open, picked_release};

void picked_start(const PICKED_BACKEND* backend) {
    if (!picked.is_started) picked.is_started = ymutex_create(&picked.mutex);
    picked.backend = backend;
    filesystem_picked_set(&files);
}

//START Saves
void picked_save_ended(u32 node, E_FILE_SAVE_RESULT result, u64 size) {
    lock();
    if (node < picked.count && result != FILE_SAVE_FAILED) {
        picked.nodes[node].size = size;
        picked.nodes[node].modified = (i64)time(0);
    }
    if (picked.ended_count == picked.ended_capacity) {
        const u32 capacity = picked.ended_capacity ? picked.ended_capacity * 2 : 8;
        ENDED_SAVE* ended = realloc(picked.ended, sizeof(ENDED_SAVE) * capacity);
        if (ended) {
            picked.ended = ended;
            picked.ended_capacity = capacity;
        }
    }
    if (picked.ended_count < picked.ended_capacity) picked.ended[picked.ended_count++] = (ENDED_SAVE){node, result};
    atomic_store(&picked.has_ended, 1);
    unlock();
    atomic_fetch_sub(&picked.open_saves, 1);
}

const char* filesystem_saved_path_get(void) {
    return picked.saved_path;
}

void picked_update(void) {
    if (!atomic_load_explicit(&picked.has_ended, memory_order_relaxed)) return;
    lock();
    ENDED_SAVE* ended = picked.ended;
    const u32 count = picked.ended_count;
    picked.ended = 0;
    picked.ended_count = picked.ended_capacity = 0;
    atomic_store(&picked.has_ended, 0);
    unlock();
    for (u32 i = 0; i < count; ++i) {
        const u32 length = picked_path_get(ended[i].node, 0, 0);
        char* path = length ? malloc(length + 1) : 0;
        if (!path) continue;  // the program was done with it before the save was
        picked_path_get(ended[i].node, path, length + 1);
        if (ended[i].result == FILE_SAVE_FAILED) PRINT_ERROR("'%s' couldn't be saved.", path);
        EVENT_CONTEXT context = {0};
        context.data.u32[0] = ended[i].result;
        picked.saved_path = path;
        event_fire(EVENT_CODE_FILE_SAVED, 0, context);
        picked.saved_path = 0;
        free(path);
    }
    free(ended);
}

void picked_stop(void) {
    if (!picked.is_started) return;
#ifndef YPLATFORM_WEB  // where the page goes on with them, and nothing could while this waits
    const f64 start = platform_get_absolute_time();
    while (atomic_load(&picked.open_saves) && platform_get_absolute_time() - start < SAVE_WAIT_SECONDS) platform_sleep(5);
    if (atomic_load(&picked.open_saves)) PRINT_ERROR("The program ended before its files were saved.");
#endif
    lock();
    for (u32 i = 1; i < picked.count; ++i) free(picked.nodes[i].name);
    free(picked.nodes);
    free(picked.ended);
    picked.nodes = 0;
    picked.ended = 0;
    picked.count = picked.capacity = picked.ended_count = picked.ended_capacity = 0;
    atomic_store(&picked.has_ended, 0);
    unlock();
}
//END Saves
