#include "io/folder_view.h"

#include "core/ythread.h"
#include "io/file_filter.h"
#include "io/filesystem.h"

#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#endif

#define SORT_ON_THREAD_COUNT 3000  // from here on, sorting could be felt in a frame
#define SEARCH_MAX 128
#define PATTERNS_MAX 256

typedef enum E_JOB { FOLDER_JOB_READ = 0, FOLDER_JOB_PLACES, FOLDER_JOB_CREATE, FOLDER_JOB_SORT } E_JOB;

// What a thread does. It is freed by whoever is done with it last: the view may be gone while a disk still doesn't answer.
// So nothing in it comes from the engine's memory, which could be gone too.
typedef struct JOB {
    _Atomic u32 owners;
    _Atomic u32 state;  // E_FOLDER_STATE
    _Atomic u32 is_stopped;
    E_JOB kind;
    char path[FOLDER_PATH_MAX];
    FOLDER_ENTRY* entries;
    u32 count, capacity;
    char* names;  // entries hold where in it their name is, until all are read
    u64 names_size, names_capacity;
    // FOLDER_JOB_SORT
    struct JOB* source;
    FOLDER_ENTRY** order;
    E_FOLDER_SORT sort;
    b8 is_descending;
} JOB;

struct FOLDER_VIEW {
    JOB* read;
    JOB* sort;  // of what was read
    JOB* places;
    JOB* create;
    FOLDER_ENTRY** place_pointers;
    FOLDER_ENTRY** shown;  // the sorted ones that fit
    u32 shown_count;
    b8 is_shown;
    // What `shown` was made for.
    u32 refresh;
    char search[SEARCH_MAX], patterns[PATTERNS_MAX];
    b8 shows_hidden, only_folders;
};

//START Jobs
static JOB* job_new(E_JOB kind, const char* path) {
    JOB* job = calloc(1, sizeof(JOB));
    if (!job) return 0;
    job->kind = kind;
    job->owners = 1;
    job->state = FOLDER_LOADING;
    if (path && snprintf(job->path, sizeof(job->path), "%s", path) >= (i32)sizeof(job->path)) job->state = FOLDER_FAILED;
    return job;
}

static void job_release(JOB* job) {
    if (!job || atomic_fetch_sub(&job->owners, 1) != 1) return;
    job_release(job->source);
    free(job->entries);
    free(job->names);
    free(job->order);
    free(job);
}

static void job_drop(JOB** job) {
    if (*job) atomic_store(&(*job)->is_stopped, true);
    job_release(*job);
    *job = 0;
}

static E_FOLDER_STATE job_state(const JOB* job) {
    return job ? (E_FOLDER_STATE)atomic_load(&job->state) : FOLDER_FAILED;
}

static void* grown(void* memory, u64* capacity, u64 needed, u64 item_size) {
    if (needed <= *capacity) return memory;
    u64 bigger = *capacity ? *capacity * 2 : 64;
    while (bigger < needed) bigger *= 2;
    void* moved = realloc(memory, bigger * item_size);
    if (moved) *capacity = bigger;
    return moved;
}

static b8 entry_add(JOB* job, const char* name, FOLDER_ENTRY entry) {
    u64 capacity = job->capacity;
    FOLDER_ENTRY* entries = grown(job->entries, &capacity, (u64)job->count + 1, sizeof(FOLDER_ENTRY));
    if (!entries) return false;
    job->entries = entries;
    job->capacity = (u32)capacity;
    const u64 length = strlen(name) + 1;
    char* names = grown(job->names, &job->names_capacity, job->names_size + length, 1);
    if (!names) return false;
    job->names = names;
    memcpy(names + job->names_size, name, length);
    entry.name = (const char*)(uintptr_t)job->names_size;
    job->names_size += length;
    job->entries[job->count++] = entry;
    return true;
}

static void names_finish(JOB* job) {
    for (u32 i = 0; i < job->count; ++i) job->entries[i].name = job->names + (uintptr_t)job->entries[i].name;
}
//END Jobs

//START Reading a folder
static b8 on_entry(const FILESYSTEM_ENTRY* found, void* user) {
    JOB* job = user;
    FOLDER_ENTRY entry = {.size = found->size, .modified = found->modified, .kind = found->is_folder ? FOLDER_ENTRY_FOLDER : FOLDER_ENTRY_FILE, .is_hidden = found->is_hidden};
    const time_t seconds = (time_t)found->modified;
    struct tm local = {0};
#ifdef _WIN32
    const b8 is_known = localtime_s(&local, &seconds) == 0;
#else
    const b8 is_known = localtime_r(&seconds, &local) != 0;
#endif
    if (is_known) {
        entry.year = (u16)(local.tm_year + 1900);
        entry.month = (u8)(local.tm_mon + 1);
        entry.day = (u8)local.tm_mday;
        entry.hour = (u8)local.tm_hour;
        entry.minute = (u8)local.tm_min;
    }
    return entry_add(job, found->name, entry) && !atomic_load(&job->is_stopped);
}
//END Reading a folder

//START Places
static void place_add(JOB* job, E_FOLDER_ENTRY kind, const char* path) {
    if (*path && filesystem_exists(path)) entry_add(job, path, (FOLDER_ENTRY){.kind = (u8)kind});
}

#ifdef _WIN32
static void slashes_turn(char* path) {
    for (; *path; ++path) {
        if (*path == '\\') *path = '/';
    }
}

static b8 known_folder_get(const GUID* id, char out_path[FOLDER_PATH_MAX]) {
    PWSTR wide = 0;
    out_path[0] = 0;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, 0, &wide)) && !WideCharToMultiByte(CP_UTF8, 0, wide, -1, out_path, FOLDER_PATH_MAX, 0, 0)) out_path[0] = 0;
    CoTaskMemFree(wide);
    slashes_turn(out_path);
    return out_path[0] != 0;
}

static const GUID HOME_ID = {0x5e6c858f, 0x0e22, 0x4760, {0x9a, 0xfe, 0xea, 0x33, 0x17, 0xb6, 0x71, 0x73}};

void folder_home_get(char out_path[FOLDER_PATH_MAX]) {
    known_folder_get(&HOME_ID, out_path);
}

static void places_read(JOB* job) {
    static const struct { E_FOLDER_ENTRY kind; GUID id; } folders[] = {
        {FOLDER_ENTRY_DESKTOP, {0xb4bfcc3a, 0xdb2c, 0x424c, {0xb0, 0x29, 0x7f, 0xe9, 0x9a, 0x87, 0xc6, 0x41}}},
        {FOLDER_ENTRY_DOCUMENTS, {0xfdd39ad0, 0x238f, 0x46af, {0xad, 0xb4, 0x6c, 0x85, 0x48, 0x03, 0x69, 0xc7}}},
        {FOLDER_ENTRY_DOWNLOADS, {0x374de290, 0x123f, 0x4565, {0x91, 0x64, 0x39, 0xc4, 0x92, 0x5e, 0x46, 0x7b}}},
        {FOLDER_ENTRY_PICTURES, {0x33e28130, 0x4e1e, 0x4676, {0x83, 0x5a, 0x98, 0x39, 0x5c, 0x3b, 0xc3, 0xbb}}},
        {FOLDER_ENTRY_MUSIC, {0x4bd8d571, 0x6d19, 0x48d3, {0xbe, 0x97, 0x42, 0x22, 0x20, 0x08, 0x0e, 0x43}}},
        {FOLDER_ENTRY_VIDEOS, {0x18989b1d, 0x99b5, 0x455b, {0x84, 0x1c, 0xab, 0x7c, 0x74, 0xe4, 0xdd, 0xfc}}},
    };
    char path[FOLDER_PATH_MAX];
    folder_home_get(path);
    place_add(job, FOLDER_ENTRY_HOME, path);
    for (u32 i = 0; i < sizeof(folders) / sizeof(folders[0]); ++i) {
        if (known_folder_get(&folders[i].id, path)) place_add(job, folders[i].kind, path);
    }
    const DWORD drives = GetLogicalDrives();
    for (u32 i = 0; i < 26; ++i) {
        const char drive[] = {(char)('A' + i), ':', '/', 0};
        if (drives & (1u << i)) entry_add(job, drive, (FOLDER_ENTRY){.kind = FOLDER_ENTRY_DRIVE});  // an empty one can take long to answer
    }
}
#else
void folder_home_get(char out_path[FOLDER_PATH_MAX]) {
    const char* home = getenv("HOME");
    if (!home || snprintf(out_path, FOLDER_PATH_MAX, "%s", home) >= FOLDER_PATH_MAX) out_path[0] = 0;
}

// Each drive that is plugged in is a folder in one of these.
typedef struct DRIVES {
    JOB* job;
    const char* folder;
} DRIVES;

static b8 on_drive(const FILESYSTEM_ENTRY* entry, void* user) {
    const DRIVES* drives = user;
    char path[FOLDER_PATH_MAX];
    if (entry->is_folder && !entry->is_hidden && snprintf(path, sizeof(path), "%s/%s", drives->folder, entry->name) < (i32)sizeof(path)) {
        entry_add(drives->job, path, (FOLDER_ENTRY){.kind = FOLDER_ENTRY_DRIVE});
    }
    return true;
}

typedef struct USER_FOLDER {
    E_FOLDER_ENTRY kind;
    const char* key;   // in user-dirs.dirs
    const char* name;  // where there is no such file
    char path[FOLDER_PATH_MAX];
} USER_FOLDER;

// The desktop's own file about them. Its folders have names in the user's language. Lines are XDG_MUSIC_DIR="$HOME/Music".
static void user_folders_read(const char* home, USER_FOLDER* folders, u32 count) {
    char path[FOLDER_PATH_MAX + 32], line[FOLDER_PATH_MAX + 64];
    const char* config = getenv("XDG_CONFIG_HOME");
    if (config && *config) snprintf(path, sizeof(path), "%.500s/user-dirs.dirs", config);
    else snprintf(path, sizeof(path), "%.500s/.config/user-dirs.dirs", home);
    FILE* file = fopen(path, "r");
    if (!file) return;
    while (fgets(line, sizeof(line), file)) {
        for (u32 i = 0; i < count; ++i) {
            const u64 length = strlen(folders[i].key);
            if (strncmp(line, folders[i].key, length) != 0 || strncmp(line + length, "=\"", 2) != 0) continue;
            const char* value = line + length + 2;
            const b8 is_in_home = strncmp(value, "$HOME", 5) == 0;
            if (is_in_home) value += 5;
            const u32 value_length = (u32)strcspn(value, "\"");
            const i32 written = snprintf(folders[i].path, FOLDER_PATH_MAX, "%s%.*s", is_in_home ? home : "", (i32)value_length, value);
            if (written >= FOLDER_PATH_MAX) folders[i].path[0] = 0;
            u64 end = strlen(folders[i].path);
            while (end > 1 && folders[i].path[end - 1] == '/') folders[i].path[--end] = 0;
        }
    }
    fclose(file);
}

static void places_read(JOB* job) {
    USER_FOLDER folders[] = {
        {FOLDER_ENTRY_DESKTOP, "XDG_DESKTOP_DIR", "Desktop", {0}},    {FOLDER_ENTRY_DOCUMENTS, "XDG_DOCUMENTS_DIR", "Documents", {0}},
        {FOLDER_ENTRY_DOWNLOADS, "XDG_DOWNLOAD_DIR", "Downloads", {0}}, {FOLDER_ENTRY_PICTURES, "XDG_PICTURES_DIR", "Pictures", {0}},
        {FOLDER_ENTRY_MUSIC, "XDG_MUSIC_DIR", "Music", {0}},
#ifdef __APPLE__
        {FOLDER_ENTRY_VIDEOS, "XDG_VIDEOS_DIR", "Movies", {0}},
#else
        {FOLDER_ENTRY_VIDEOS, "XDG_VIDEOS_DIR", "Videos", {0}},
#endif
    };
    const u32 count = sizeof(folders) / sizeof(folders[0]);
    char home[FOLDER_PATH_MAX];
    folder_home_get(home);
    if (home[0]) {
        place_add(job, FOLDER_ENTRY_HOME, home);
        user_folders_read(home, folders, count);
    }
    for (u32 i = 0; i < count && home[0]; ++i) {
        if (!folders[i].path[0]) snprintf(folders[i].path, FOLDER_PATH_MAX, "%.400s/%s", home, folders[i].name);
        if (strcmp(folders[i].path, home) != 0) place_add(job, folders[i].kind, folders[i].path);  // the home folder: there is none
    }
    entry_add(job, "/", (FOLDER_ENTRY){.kind = FOLDER_ENTRY_DRIVE});
#ifdef __APPLE__
    filesystem_visit("/Volumes", on_drive, &(DRIVES){job, "/Volumes"});
#else
    const char* user = getenv("USER");
    static const char* const parents[] = {"/run/media", "/media"};
    for (u32 i = 0; i < 2 && user && *user; ++i) {
        char folder[FOLDER_PATH_MAX];
        snprintf(folder, sizeof(folder), "%s/%.200s", parents[i], user);
        filesystem_visit(folder, on_drive, &(DRIVES){job, folder});
    }
#endif
}
#endif
//END Places

//START Sorting
static b8 is_digit(char c) { return c >= '0' && c <= '9'; }

// "a2" is before "a10".
static i32 names_compare(const char* a, const char* b) {
    const char *first = a, *second = b;
    while (*a && *b) {
        if (is_digit(*a) && is_digit(*b)) {
            while (*a == '0') a++;
            while (*b == '0') b++;
            u32 length_a = 0, length_b = 0;
            while (is_digit(a[length_a])) length_a++;
            while (is_digit(b[length_b])) length_b++;
            if (length_a != length_b) return length_a < length_b ? -1 : 1;
            const i32 digits = memcmp(a, b, length_a);
            if (digits) return digits;
            a += length_a;
            b += length_b;
            continue;
        }
        const u8 x = (u8)file_filter_lower(*a), y = (u8)file_filter_lower(*b);
        if (x != y) return x < y ? -1 : 1;
        a++;
        b++;
    }
    if (*a || *b) return *a ? 1 : -1;
    return strcmp(first, second);
}

static const FOLDER_ENTRY* entry_at(const void* pointer) { return *(FOLDER_ENTRY* const*)pointer; }

static i32 by_name(const void* a, const void* b) {
    const FOLDER_ENTRY *x = entry_at(a), *y = entry_at(b);
    if (x->kind != y->kind) return x->kind == FOLDER_ENTRY_FOLDER ? -1 : 1;
    return names_compare(x->name, y->name);
}

static i32 by_size(const void* a, const void* b) {
    const FOLDER_ENTRY *x = entry_at(a), *y = entry_at(b);
    if (x->kind == y->kind && x->size != y->size) return x->size < y->size ? -1 : 1;
    return by_name(a, b);
}

static i32 by_time(const void* a, const void* b) {
    const FOLDER_ENTRY *x = entry_at(a), *y = entry_at(b);
    if (x->kind == y->kind && x->modified != y->modified) return x->modified < y->modified ? -1 : 1;
    return by_name(a, b);
}

static void entries_reverse(FOLDER_ENTRY** entries, u32 count) {
    for (u32 i = 0; i < count / 2; ++i) {
        FOLDER_ENTRY* other = entries[i];
        entries[i] = entries[count - 1 - i];
        entries[count - 1 - i] = other;
    }
}

static b8 sort_do(JOB* job) {
    const JOB* source = job->source;
    job->order = malloc(sizeof(FOLDER_ENTRY*) * (source->count + 1));
    if (!job->order) return false;
    for (u32 i = 0; i < source->count; ++i) job->order[i] = &source->entries[i];
    qsort(job->order, source->count, sizeof(FOLDER_ENTRY*), job->sort == FOLDER_SORT_SIZE ? by_size : job->sort == FOLDER_SORT_MODIFIED ? by_time : by_name);
    if (!job->is_descending) return true;
    u32 folders = 0;
    while (folders < source->count && job->order[folders]->kind == FOLDER_ENTRY_FOLDER) folders++;
    entries_reverse(job->order, folders);
    entries_reverse(job->order + folders, source->count - folders);
    return true;
}
//END Sorting

//START Running a job
static void job_do(JOB* job) {
    b8 is_done = false;
    switch (job->kind) {
        case FOLDER_JOB_READ:
            is_done = filesystem_visit(job->path, on_entry, job);
            names_finish(job);
            break;
        case FOLDER_JOB_PLACES:
            places_read(job);
            names_finish(job);
            is_done = true;
            break;
        case FOLDER_JOB_CREATE: is_done = filesystem_folder_create(job->path); break;
        case FOLDER_JOB_SORT: is_done = sort_do(job); break;
    }
    atomic_store(&job->state, is_done ? FOLDER_READY : FOLDER_FAILED);
}

static u32 job_thread(void* parameter) {
    JOB* job = parameter;
    job_do(job);
    job_release(job);
    return 0;
}

static void job_start(JOB* job) {
    if (!job || job_state(job) == FOLDER_FAILED) return;
    atomic_fetch_add(&job->owners, 1);
    YTHREAD thread = {0};
    if (ythread_create(job_thread, job, false, &thread)) {
        ythread_detach(&thread);
        return;
    }
    atomic_fetch_sub(&job->owners, 1);
    atomic_store(&job->state, FOLDER_FAILED);
}
//END Running a job

FOLDER_VIEW* folder_view_create(void) {
    return calloc(1, sizeof(FOLDER_VIEW));
}

void folder_view_destroy(FOLDER_VIEW* view) {
    if (!view) return;
    job_drop(&view->sort);
    job_drop(&view->read);
    job_drop(&view->places);
    job_drop(&view->create);
    free(view->place_pointers);
    free(view->shown);
    free(view);
}

//START The view
static b8 name_contains(const char* name, const char* search) {
    for (; *name; ++name) {
        u32 i = 0;
        while (search[i] && file_filter_lower(name[i]) == file_filter_lower(search[i])) i++;
        if (!search[i]) return true;
    }
    return false;
}

static void shown_make(FOLDER_VIEW* view) {
    const JOB* sort = view->sort;
    const u32 count = sort->source->count;
    free(view->shown);
    view->shown_count = 0;
    view->shown = malloc(sizeof(FOLDER_ENTRY*) * (count + 1));
    for (u32 i = 0; i < count && view->shown; ++i) {
        FOLDER_ENTRY* entry = sort->order[i];
        const b8 is_folder = entry->kind == FOLDER_ENTRY_FOLDER;
        if (entry->is_hidden && !view->shows_hidden) continue;
        if (!is_folder && (view->only_folders || !file_filter_matches(view->patterns, entry->name))) continue;
        if (view->search[0] && !name_contains(entry->name, view->search)) continue;
        view->shown[view->shown_count++] = entry;
    }
    view->is_shown = true;
}

static b8 text_take(char* kept, u32 capacity, const char* text) {
    char cut[PATTERNS_MAX];
    snprintf(cut, capacity, "%s", text ? text : "");
    if (strcmp(kept, cut) == 0) return false;
    memcpy(kept, cut, capacity);
    return true;
}

void folder_view_get(FOLDER_VIEW* view, const FOLDER_QUERY* query, FOLDER_RESULT* out_result) {
    *out_result = (FOLDER_RESULT){.state = FOLDER_LOADING};
    if (!view->read || view->refresh != query->refresh || strcmp(view->read->path, query->folder) != 0) {
        job_drop(&view->sort);
        job_drop(&view->read);
        view->is_shown = false;
        view->refresh = query->refresh;
        view->read = job_new(FOLDER_JOB_READ, query->folder);
        job_start(view->read);
    }
    b8 is_changed = text_take(view->search, SEARCH_MAX, query->search);
    is_changed |= text_take(view->patterns, PATTERNS_MAX, query->patterns);
    is_changed |= view->shows_hidden != query->shows_hidden || view->only_folders != query->only_folders;
    view->shows_hidden = query->shows_hidden;
    view->only_folders = query->only_folders;
    out_result->state = job_state(view->read);
    if (out_result->state != FOLDER_READY) return;

    if (!view->sort || view->sort->sort != query->sort || view->sort->is_descending != query->is_descending) {
        job_drop(&view->sort);
        view->is_shown = false;
        view->sort = job_new(FOLDER_JOB_SORT, 0);
        if (view->sort) {
            view->sort->source = view->read;
            atomic_fetch_add(&view->read->owners, 1);
            view->sort->sort = query->sort;
            view->sort->is_descending = query->is_descending;
            if (view->read->count >= SORT_ON_THREAD_COUNT) job_start(view->sort);
            else job_do(view->sort);
        }
    }
    out_result->state = job_state(view->sort);
    if (out_result->state != FOLDER_READY) return;
    if (!view->is_shown || is_changed) {
        shown_make(view);
        out_result->is_changed = true;
    }
    out_result->entries = view->shown;
    out_result->count = view->shown_count;
}

void folder_view_places_get(FOLDER_VIEW* view, FOLDER_RESULT* out_result) {
    *out_result = (FOLDER_RESULT){.state = FOLDER_LOADING};
    if (!view->places) {
        view->places = job_new(FOLDER_JOB_PLACES, 0);
        job_start(view->places);
    }
    out_result->state = job_state(view->places);
    if (out_result->state != FOLDER_READY) return;
    JOB* places = view->places;
    if (!view->place_pointers) {
        view->place_pointers = malloc(sizeof(FOLDER_ENTRY*) * (places->count + 1));
        for (u32 i = 0; i < places->count && view->place_pointers; ++i) view->place_pointers[i] = &places->entries[i];
        out_result->is_changed = true;
    }
    out_result->entries = view->place_pointers;
    out_result->count = view->place_pointers ? places->count : 0;
}

void folder_view_folder_create(FOLDER_VIEW* view, const char* path) {
    job_drop(&view->create);
    view->create = job_new(FOLDER_JOB_CREATE, path);
    job_start(view->create);
}

E_FOLDER_STATE folder_view_create_state(const FOLDER_VIEW* view) {
    return job_state(view->create);
}
//END The view
