#include "game_lib.h"

#include "core/logger.h"
#include "core/project.h"
#include "core/ymemory.h"
#include "io/file_watch.h"
#include "io/filesystem.h"
#include "scene/scene_tree.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <process.h>
#define process_number() ((u32)_getpid())
#else
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#define process_number() ((u32)getpid())
#endif
#ifdef __ELF__
#include <elf.h>
#endif

#if defined(_WIN32)
#define SYSTEM_NAME "windows"
#elif defined(__APPLE__)
#define SYSTEM_NAME "macos"
#else
#define SYSTEM_NAME "linux"
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
#define MACHINE_NAME "aarch64"
#else
#define MACHINE_NAME "x86_64"
#endif

#define COPIES_FOLDER ".ywmaa/cache/game_lib"

//START Files
b8 game_lib_place_get(const PROJECT* project, const char* name, u32 index, char out_path[VFS_PATH_MAX]) {
    static const char* const folders[GAME_LIB_PLACES] = {"zig-out/lib", "zig-out/bin", "bin/" MACHINE_NAME "-" SYSTEM_NAME, "bin"};
    char file[256];
    if (index >= GAME_LIB_PLACES) return false;
    snprintf(file, sizeof(file), "%s/%s%s%s", folders[index], platform_dynamic_library_prefix(), name, platform_dynamic_library_extension());
    // The prefix can have a folder in it.
    char* folder_here = strstr(file, "/./");
    if (folder_here) memmove(folder_here, folder_here + 2, strlen(folder_here + 2) + 1);
    return project_path(project, file, out_path);
}

b8 game_lib_find(const PROJECT* project, const char* name, char out_path[VFS_PATH_MAX]) {
    FILE_LOOK newest = {0};
    char path[VFS_PATH_MAX];
    for (u32 i = 0; i < GAME_LIB_PLACES; ++i) {
        if (!game_lib_place_get(project, name, i, path)) continue;
        const FILE_LOOK look = file_look_get(path);
        if (!look.exists || !look.size || (newest.exists && look.modified <= newest.modified)) continue;
        newest = look;
        memcpy(out_path, path, sizeof(path));
    }
    return newest.exists;
}

// Why a file can't be a library for this program. 0: it can. The system doesn't check this, and a file that ends too early
// would end the whole editor.
static const char* file_problem(const u8* bytes, u64 size) {
#ifdef __ELF__
    if (size < sizeof(Elf64_Ehdr) || memcmp(bytes, ELFMAG, SELFMAG) != 0) return "it isn't a library";
    Elf64_Ehdr head;
    memcpy(&head, bytes, sizeof(head));
#if defined(__aarch64__)
    const u32 machine = EM_AARCH64;
#else
    const u32 machine = EM_X86_64;
#endif
    if (head.e_ident[EI_CLASS] != ELFCLASS64 || head.e_machine != machine) return "it was built for another kind of computer";
    if (head.e_type != ET_DYN) return "it isn't a dynamic library";
    if (head.e_phentsize != sizeof(Elf64_Phdr) || head.e_phoff > size || (u64)head.e_phnum * sizeof(Elf64_Phdr) > size - head.e_phoff) return "the file isn't complete";
    for (u32 i = 0; i < head.e_phnum; ++i) {
        Elf64_Phdr part;
        memcpy(&part, bytes + head.e_phoff + i * sizeof(part), sizeof(part));
        if (part.p_offset > size || part.p_filesz > size - part.p_offset) return "the file isn't complete";
    }
    if (head.e_shoff > size || (u64)head.e_shnum * head.e_shentsize > size - head.e_shoff) return "the file isn't complete";
#else
    if (size < 64) return "it isn't a library";
    (void)bytes;
#endif
    return 0;
}

typedef struct COPIES {
    char folder[VFS_PATH_MAX];
    const char* name;
} COPIES;

// Copies of an editor that crashed.
static void copy_clean(const char* name, b8 is_folder, void* user) {
    const COPIES* copies = user;
    const u64 length = strlen(copies->name);
    if (is_folder || strncmp(name, copies->name, length) != 0 || name[length] != '_') return;
    const u32 owner = (u32)strtoul(name + length + 1, 0, 10);
    if (!owner || owner == process_number()) return;
#if !defined(_WIN32) && !defined(YPLATFORM_WEB)
    if (kill((pid_t)owner, 0) == 0 || errno != ESRCH) return;
#endif
    // Windows doesn't let one go that is in use.
    char path[VFS_PATH_MAX];
    if (snprintf(path, sizeof(path), "%s/%s", copies->folder, name) < (int)sizeof(path)) filesystem_remove(path);
}

void game_lib_copies_clean(const PROJECT* project, const char* name) {
    COPIES copies = {.name = name};
    if (project_path(project, COPIES_FOLDER, copies.folder) && filesystem_exists(copies.folder)) filesystem_list(copies.folder, copy_clean, &copies);
}
//END Files

//START Loading
void game_lib_unload(GAME_LIB_LOADED* loaded) {
    if (loaded->library.internal_data && !platform_dynamic_library_unload(&loaded->library)) PRINT_WARNING("The game library couldn't be unloaded.");
    if (loaded->copy_path[0]) filesystem_remove(loaded->copy_path);
    *loaded = (GAME_LIB_LOADED){0};
}

// Tries the types in a world of its own first: there nothing can be lost.
static const char* types_problem(const GAME_LIB* functions) {
    SCENE_TREE* tree = scene_tree_create(0);
    if (!tree) return "there is no memory to try it";
    const u32 count = tree->engine_component_count;
    // A type that is registered again gets new texts.
    const char** names = yallocate_aligned(sizeof(char*) * (count + 1), 8, MEMORY_TAG_GAME);
    for (u32 i = 1; i <= count; ++i) names[i] = yworld_component_desc(tree->world, (COMPONENT_ID)i)->name;
    const char* problem = functions->types_register(tree->world) ? 0 : "it couldn't register its component types. The console may say why";
    for (u32 i = 1; i <= count && !problem; ++i) {
        if (yworld_component_desc(tree->world, (COMPONENT_ID)i)->name != names[i]) problem = "it has a component type with the name of one of the engine's";
    }
    yfree(names);
    scene_tree_destroy(tree);
    return problem;
}

b8 game_lib_load(const PROJECT* project, const char* name, const char* path, GAME_LIB_LOADED* out, char* out_problem, u64 problem_size) {
    static u32 generation = 0;
    *out = (GAME_LIB_LOADED){0};
    u64 size = 0;
    u8* bytes = filesystem_read_file(path, &size);
    const char* problem = bytes ? file_problem(bytes, size) : "it can't be read";
    char reason[384] = {0};
    if (!problem) {
        // Never the file itself: it couldn't be built again. A name that wasn't used, because the system knows libraries by it.
        char file[256];
        snprintf(file, sizeof(file), COPIES_FOLDER "/%s_%u_%u%s", name, process_number(), ++generation, platform_dynamic_library_extension());
        const b8 is_written = project_path(project, file, out->copy_path) && filesystem_create_parent_folders(out->copy_path) && filesystem_write_file(out->copy_path, bytes, size);
        if (!is_written) problem = "it can't be copied to " COPIES_FOLDER;
        else if (!platform_dynamic_library_open(out->copy_path, &out->library, reason, sizeof(reason))) problem = reason;
    }
    if (bytes) yfree(bytes);
    if (!problem) {
        char function[128];
        snprintf(function, sizeof(function), "%s_create", name);
        // Room for members that a newer library knows. What an older one doesn't know stays 0.
        union {
            GAME_LIB functions;
            u8 room[1024];
        } made = {0};
        if (!platform_dynamic_library_load_function(function, &out->library)) {
            snprintf(reason, sizeof(reason), "it has no function '%s' (core/game_lib.h)", function);
            problem = reason;
        } else if (!((PFN_game_lib_create)(uintptr_t)out->library.functions[0].pfn)(&made.functions)) {
            problem = "it refused to start";
        } else if (made.functions.api_version < GAME_LIB_API_VERSION_OLDEST || made.functions.api_version > GAME_LIB_API_VERSION) {
            snprintf(reason, sizeof(reason), "it was built for version %u of the engine's interface, and this program has %u. Build it again", made.functions.api_version, GAME_LIB_API_VERSION);
            problem = reason;
        } else if (!made.functions.types_register) {
            problem = "it has no types_register";
        } else {
            problem = types_problem(&made.functions);
        }
        out->functions = made.functions;
    }
    if (!problem) return true;
    snprintf(out_problem, problem_size, "%s", problem);
    game_lib_unload(out);
    return false;
}
//END Loading
