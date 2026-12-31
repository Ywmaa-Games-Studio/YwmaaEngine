#include "tools/project_export.h"

#include "core/logger.h"
#include "core/version.h"
#include "core/ymemory.h"
#include "core/ytext.h"
#include "data_structures/darray.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "io/vfs_pak.h"
#include "platform/platform_process.h"
#include "scripting/yscript_transpile.h"
#include "tools/apk_sign.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <process.h>
#else
#include <errno.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

static void set_msg(char* out, u64 size, const char* fmt, ...) {
    if (!out || !size) return;
    va_list args;
    va_start(args, fmt);
    vsnprintf(out, (size_t)size, fmt, args);
    va_end(args);
}

static void progress_report(const EXPORT_RUN_CONFIG* cfg, f32 frac, const char* stage) {
    if (cfg && cfg->on_progress) cfg->on_progress(frac, stage, cfg->user);
}

static b8 path_dirname(const char* path, char out[VFS_PATH_MAX]) {
    if (!path || !path[0]) return false;
    if (snprintf(out, VFS_PATH_MAX, "%s", path) >= VFS_PATH_MAX) return false;
    for (char* c = out; *c; ++c) if (*c == '\\') *c = '/';
    u64 len = strlen(out);
    while (len > 1 && out[len - 1] == '/') out[--len] = 0;
    char* slash = strrchr(out, '/');
    if (!slash) {
        snprintf(out, VFS_PATH_MAX, ".");
        return true;
    }
    if (slash == out) out[1] = 0;
    else *slash = 0;
    return true;
}

static b8 find_engine_root_ex(const char* start_path, b8 require_build_zig, char out_root[VFS_PATH_MAX]) {
    if (!start_path || !start_path[0]) return false;
    char cur[VFS_PATH_MAX];
    if (strcmp(start_path, ".") == 0) {
#ifdef _WIN32
        if (!_getcwd(cur, sizeof(cur))) snprintf(cur, sizeof(cur), ".");
#else
        if (!getcwd(cur, sizeof(cur))) snprintf(cur, sizeof(cur), ".");
#endif
    } else {
        if (snprintf(cur, sizeof(cur), "%s", start_path) >= (i32)sizeof(cur)) return false;
    }
    for (char* c = cur; *c; ++c) if (*c == '\\') *c = '/';
    for (u32 depth = 0; depth < 8 && cur[0]; ++depth) {
        char probe[VFS_PATH_MAX];
        char build_probe[VFS_PATH_MAX];
        const b8 has_hdr = snprintf(probe, sizeof(probe), "%s/engine/src/core/game_lib.h", cur) < (i32)sizeof(probe) && filesystem_exists(probe);
        const b8 has_build = !require_build_zig ||
                             (snprintf(build_probe, sizeof(build_probe), "%s/build.zig", cur) < (i32)sizeof(build_probe) && filesystem_exists(build_probe));
        if (has_hdr && has_build) {
            memcpy(out_root, cur, sizeof(cur));
            return true;
        }
        char* slash = strrchr(cur, '/');
        if (!slash) break;
        if (slash == cur) {
            cur[1] = 0;
            if (depth > 0) break;
        } else {
            *slash = 0;
        }
    }
    out_root[0] = 0;
    return false;
}

static b8 find_engine_root(const char* start_path, char out_root[VFS_PATH_MAX]) {
    return find_engine_root_ex(start_path, false, out_root);
}

void export_slug_from_name(const char* name, char out_slug[64]) {
    u32 len = 0;
    const char* s = (name && name[0]) ? name : "game";
    for (const char* c = s; *c && len + 1 < 64u; ++c) {
        const unsigned char uc = (unsigned char)*c;
        if (isalnum(uc)) out_slug[len++] = (char)tolower(uc);
        else if (len && out_slug[len - 1] != '_') out_slug[len++] = '_';
    }
    while (len && out_slug[len - 1] == '_') --len;
    out_slug[len] = 0;
    if (!len) snprintf(out_slug, 64, "game");
}

static const char* template_artifact_name(E_EXPORT_TARGET target) {
    switch (target) {
        case EXPORT_TARGET_LINUX: return "ywmaa-template-linux";
        case EXPORT_TARGET_WINDOWS: return "ywmaa-template-windows.exe";
        case EXPORT_TARGET_WEB: return "ywmaa-template-web.zip";
        case EXPORT_TARGET_ANDROID: return "ywmaa-template-android.apk";
        case EXPORT_TARGET_QUEST: return "ywmaa-template-quest.apk";
        default: return "ywmaa-template-linux";
    }
}

static b8 probe_template_dir_ex(const char* dir, E_EXPORT_TARGET target, b8 cooked_only, b8 no_yscript, char out_path[VFS_PATH_MAX]) {
    if (!dir || !dir[0]) return false;
    const char* tname = export_target_name(target);
    const char* art = template_artifact_name(target);
    const char* suf = no_yscript ? "-no-yscript" : "";
    char cand[VFS_PATH_MAX];

    if (!cooked_only) {
        if (snprintf(cand, sizeof(cand), "%s/%s-importers%s/%s", dir, tname, suf, art) < (i32)sizeof(cand) && filesystem_exists(cand)) {
            memcpy(out_path, cand, sizeof(cand));
            return true;
        }
    }
    if (snprintf(cand, sizeof(cand), "%s/%s%s/%s", dir, tname, suf, art) < (i32)sizeof(cand) && filesystem_exists(cand)) {
        memcpy(out_path, cand, sizeof(cand));
        return true;
    }
    if (!no_yscript) {
        if (snprintf(cand, sizeof(cand), "%s/%s", dir, art) < (i32)sizeof(cand) && filesystem_exists(cand)) {
            memcpy(out_path, cand, sizeof(cand));
            return true;
        }
    }
    if (cooked_only) {
        if (snprintf(cand, sizeof(cand), "%s/%s-importers%s/%s", dir, tname, suf, art) < (i32)sizeof(cand) && filesystem_exists(cand)) {
            memcpy(out_path, cand, sizeof(cand));
            return true;
        }
    }
    return false;
}

static b8 probe_template_dir(const char* dir, E_EXPORT_TARGET target, b8 cooked_only, char out_path[VFS_PATH_MAX]) {
    return probe_template_dir_ex(dir, target, cooked_only, false, out_path);
}

static b8 export_template_find_no_yscript(
    E_EXPORT_TARGET target,
    b8 cooked_only,
    const char* templates_override,
    const char* program_path,
    char out_path[VFS_PATH_MAX]) {
    if (!out_path) return false;
    out_path[0] = 0;
    if (templates_override && templates_override[0]) {
        return probe_template_dir_ex(templates_override, target, cooked_only, true, out_path);
    }
    const char* env_dir = getenv("YWMAA_TEMPLATES_DIR");
    if (probe_template_dir_ex(env_dir, target, cooked_only, true, out_path)) return true;
    char dir[VFS_PATH_MAX], exe_dir[VFS_PATH_MAX], root[VFS_PATH_MAX];
    if (program_path && path_dirname(program_path, exe_dir)) {
        if (snprintf(dir, sizeof(dir), "%s/templates", exe_dir) < (i32)sizeof(dir) &&
            probe_template_dir_ex(dir, target, cooked_only, true, out_path)) return true;
        if (snprintf(dir, sizeof(dir), "%s/../templates", exe_dir) < (i32)sizeof(dir) &&
            probe_template_dir_ex(dir, target, cooked_only, true, out_path)) return true;
    }
    if ((program_path && find_engine_root(program_path, root)) || find_engine_root(".", root)) {
        if (snprintf(dir, sizeof(dir), "%s/zig-out/templates", root) < (i32)sizeof(dir) &&
            probe_template_dir_ex(dir, target, cooked_only, true, out_path)) return true;
    }
    if (probe_template_dir_ex("zig-out/templates", target, cooked_only, true, out_path)) return true;
    if (vfs_resolve("user://templates", false, dir, sizeof(dir)) &&
        probe_template_dir_ex(dir, target, cooked_only, true, out_path)) return true;
    return false;
}

b8 export_template_find(
    E_EXPORT_TARGET target,
    b8 cooked_only,
    const char* templates_override,
    const char* program_path,
    char out_path[VFS_PATH_MAX]) {
    if (!out_path) return false;
    out_path[0] = 0;

    if (templates_override && templates_override[0]) {
        return probe_template_dir(templates_override, target, cooked_only, out_path);
    }

    const char* env_dir = getenv("YWMAA_TEMPLATES_DIR");
    if (probe_template_dir(env_dir, target, cooked_only, out_path)) return true;

    char dir[VFS_PATH_MAX];
    char exe_dir[VFS_PATH_MAX];
    if (program_path && path_dirname(program_path, exe_dir)) {
        if (snprintf(dir, sizeof(dir), "%s/templates", exe_dir) < (i32)sizeof(dir) &&
            probe_template_dir(dir, target, cooked_only, out_path)) return true;
        if (snprintf(dir, sizeof(dir), "%s/../templates", exe_dir) < (i32)sizeof(dir) &&
            probe_template_dir(dir, target, cooked_only, out_path)) return true;
    }

    char root[VFS_PATH_MAX];
    if ((program_path && find_engine_root(program_path, root)) || find_engine_root(".", root)) {
        if (snprintf(dir, sizeof(dir), "%s/zig-out/templates", root) < (i32)sizeof(dir) &&
            probe_template_dir(dir, target, cooked_only, out_path)) return true;
    }

    if (probe_template_dir("zig-out/templates", target, cooked_only, out_path)) return true;
    if (vfs_resolve("user://templates", false, dir, sizeof(dir)) &&
        probe_template_dir(dir, target, cooked_only, out_path)) return true;

    return false;
}

b8 export_engine_assets_find(const char* program_path, char out_folder[VFS_PATH_MAX]) {
    if (!out_folder) return false;
    out_folder[0] = 0;
    char cand[VFS_PATH_MAX], check[VFS_PATH_MAX], exe_dir[VFS_PATH_MAX], root[VFS_PATH_MAX];

    if (program_path && path_dirname(program_path, exe_dir)) {
        const char* rels[] = {"assets", "../bin/assets", "../assets"};
        for (u32 i = 0; i < 3; ++i) {
            if (snprintf(cand, sizeof(cand), "%s/%s", exe_dir, rels[i]) < (i32)sizeof(cand) &&
                snprintf(check, sizeof(check), "%s/shaders", cand) < (i32)sizeof(check) &&
                filesystem_exists(check)) {
                memcpy(out_folder, cand, sizeof(cand));
                return true;
            }
        }
    }
    if ((program_path && find_engine_root(program_path, root)) || find_engine_root(".", root)) {
        if (snprintf(cand, sizeof(cand), "%s/assets", root) < (i32)sizeof(cand) &&
            snprintf(check, sizeof(check), "%s/shaders", cand) < (i32)sizeof(check) &&
            filesystem_exists(check)) {
            memcpy(out_folder, cand, sizeof(cand));
            return true;
        }
    }
    if (filesystem_exists("assets/shaders")) {
        snprintf(out_folder, VFS_PATH_MAX, "assets");
        return true;
    }
    return false;
}

b8 export_zig_find_ex(
    const PROJECT* project,
    const char* zig_override,
    const char* program_path,
    const char* engine_root_override,
    char out_zig[VFS_PATH_MAX]) {
    if (!out_zig) return false;
    out_zig[0] = 0;

    if (zig_override && zig_override[0] && platform_process_find(zig_override, out_zig)) return true;

    const char* env_zig = getenv("YWMAA_ZIG");
    if (env_zig && env_zig[0] && platform_process_find(env_zig, out_zig)) return true;

#ifdef _WIN32
    const char* zig_exe = "zig.exe";
#else
    const char* zig_exe = "zig";
#endif

    if (project) {
        char local_cfg[VFS_PATH_MAX];
        if (project_path(project, ".ywmaa/local.cfg", local_cfg) && filesystem_exists(local_cfg)) {
            YTEXT* text = ytext_load(local_cfg, false);
            if (text) {
                YTEXT_SECTION* sec = ytext_section(text, "editor");
                const char* zig_cfg = ytext_get_string(sec ? &sec->values : 0, "zig", "");
                if (!zig_cfg[0]) {
                    YTEXT_SECTION* tsec = ytext_section(text, "toolchain");
                    zig_cfg = ytext_get_string(tsec ? &tsec->values : 0, "zig", "");
                }
                const b8 ok = zig_cfg[0] && platform_process_find(zig_cfg, out_zig);
                ytext_destroy(text);
                if (ok) return true;
            }
        }
        char own[VFS_PATH_MAX];
        char rel[64];
        snprintf(rel, sizeof(rel), ".ywmaa/toolchain/%s", zig_exe);
        if (project_path(project, rel, own) && platform_process_find(own, out_zig)) return true;
    }

    char exe_dir[VFS_PATH_MAX], cand[VFS_PATH_MAX];
    if (program_path && path_dirname(program_path, exe_dir)) {
        if (snprintf(cand, sizeof(cand), "%s/toolchain/%s", exe_dir, zig_exe) < (i32)sizeof(cand) && platform_process_find(cand, out_zig)) return true;
        if (snprintf(cand, sizeof(cand), "%s/../toolchain/%s", exe_dir, zig_exe) < (i32)sizeof(cand) && platform_process_find(cand, out_zig)) return true;
    }

    char root[VFS_PATH_MAX];
    if (export_engine_source_find(project, engine_root_override, program_path, root)) {
        if (snprintf(cand, sizeof(cand), "%s/.ywmaa/toolchain/%s", root, zig_exe) < (i32)sizeof(cand) && platform_process_find(cand, out_zig)) return true;
        if (snprintf(cand, sizeof(cand), "%s/toolchain/%s", root, zig_exe) < (i32)sizeof(cand) && platform_process_find(cand, out_zig)) return true;
    }

    return platform_process_find("zig", out_zig);
}

b8 export_zig_find(const PROJECT* project, const char* zig_override, char out_zig[VFS_PATH_MAX]) {
    return export_zig_find_ex(project, zig_override, 0, 0, out_zig);
}

b8 export_analyze_project(
    const PROJECT* project,
    ASSET_REGISTRY* registry,
    E_EXPORT_TARGET target,
    LEVEL_MEMORY_MANIFEST* out_manifest,
    LEVEL_PREFLIGHT_RESULT* out_preflight) {
    if (!project || !registry || !out_manifest) return false;
    memset(out_manifest, 0, sizeof(*out_manifest));
    if (out_preflight) memset(out_preflight, 0, sizeof(*out_preflight));
    if (!project->entry_scene_path[0]) return false;

    const char* scene = project->entry_scene_path;
    const E_ASSET_TARGET atarget = export_target_asset_target(target);
    ASSET_LEVEL_ANALYSIS analysis = {0};
    if (!asset_level_analyze(registry, atarget, &scene, 1, 0, 0, &analysis)) return false;
    b8 ok = false;
    if (analysis.manifests && darray_length(analysis.manifests) > 0) {
        *out_manifest = analysis.manifests[0];
        if (out_preflight) {
            LEVEL_MEMORY_BUDGETS budgets = {0};
            if (project->initial_size_mib > 0) budgets.scene_cpu_budget_bytes = (u64)project->initial_size_mib * 1024ULL * 1024ULL;
            asset_level_preflight_check(out_manifest, &budgets, out_preflight);
        }
        ok = true;
    }
    asset_level_analysis_destroy(&analysis);
    return ok;
}

static b8 copy_file_exact(const char* src, const char* dst, b8 make_exec) {
    u64 size = 0;
    u8* bytes = filesystem_read_file(src, &size);
    if (!bytes) return false;
    const b8 ok = filesystem_create_parent_folders(dst) && filesystem_write_file(dst, bytes, size);
    yfree(bytes);
#ifndef _WIN32
    if (ok && make_exec) chmod(dst, 0755);
#else
    (void)make_exec;
#endif
    return ok;
}

static b8 ends_with_ci(const char* s, const char* suffix) {
    const u64 sl = strlen(s), xl = strlen(suffix);
    if (sl < xl) return false;
    const char* a = s + sl - xl;
    for (u64 i = 0; i < xl; ++i) {
        char ca = a[i], cb = suffix[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

typedef struct COPY_LIBS_CTX {
    const char* src_dir;
    const char* dst_dir;
    const char* ext;
    b8 ok;
    u32 count;
} COPY_LIBS_CTX;

static void copy_libs_cb(const char* name, b8 is_folder, void* user) {
    COPY_LIBS_CTX* ctx = user;
    if (is_folder || !ctx->ok || !ends_with_ci(name, ctx->ext)) return;
    char src[VFS_PATH_MAX], dst[VFS_PATH_MAX];
    if (snprintf(src, sizeof(src), "%s/%s", ctx->src_dir, name) >= (i32)sizeof(src) ||
        snprintf(dst, sizeof(dst), "%s/%s", ctx->dst_dir, name) >= (i32)sizeof(dst)) {
        return;
    }
    if (!copy_file_exact(src, dst, false)) ctx->ok = false;
    else ctx->count++;
}

static b8 copy_dir_libs(const char* src_dir, const char* dst_dir, const char* ext, u32* out_count) {
    if (!filesystem_exists(src_dir)) return true;
    COPY_LIBS_CTX ctx = {.src_dir = src_dir, .dst_dir = dst_dir, .ext = ext, .ok = true, .count = 0};
    filesystem_list(src_dir, copy_libs_cb, &ctx);
    if (out_count) *out_count += ctx.count;
    return ctx.ok;
}

static b8 run_sync(const char* const* argv, const char* folder) {
#ifdef _WIN32
    char old_cwd[VFS_PATH_MAX];
    if (!_getcwd(old_cwd, sizeof(old_cwd))) old_cwd[0] = 0;
    if (_chdir(folder) != 0) return false;
    const intptr_t rc = _spawnv(_P_WAIT, argv[0], argv);
    if (old_cwd[0]) _chdir(old_cwd);
    return rc == 0;
#else
    const pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        if (chdir(folder) != 0) _exit(127);
        execv(argv[0], (char* const*)argv);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return false;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}

// The engine source checkout (with build.zig and engine/src/core/game_lib.h).
b8 export_engine_source_find(
    const PROJECT* project,
    const char* engine_root_override,
    const char* program_path,
    char out_root[VFS_PATH_MAX]) {
    if (!out_root) return false;
    out_root[0] = 0;

    if (engine_root_override && engine_root_override[0]) {
        return find_engine_root_ex(engine_root_override, true, out_root);
    }

    const char* env_dir = getenv("YWMAA_ENGINE_DIR");
    if (env_dir && env_dir[0] && find_engine_root_ex(env_dir, true, out_root)) return true;

    if (program_path && program_path[0] && find_engine_root_ex(program_path, true, out_root)) return true;

    if (project) {
        char path[VFS_PATH_MAX];
        if (project_path(project, ".ywmaa/engine.txt", path) && filesystem_exists(path)) {
            u64 size = 0;
            char* text = filesystem_read_file(path, &size);
            if (text) {
                char line[VFS_PATH_MAX];
                const u64 length = size < sizeof(line) - 1 ? size : sizeof(line) - 1;
                memcpy(line, text, length);
                line[length] = 0;
                yfree(text);
                line[strcspn(line, "\r\n")] = 0;
                if (line[0] && find_engine_root_ex(line, true, out_root)) return true;
            }
        }
        if (project->folder[0] && find_engine_root_ex(project->folder, true, out_root)) return true;
    }

    return find_engine_root_ex(".", true, out_root);
}

// The engine's folder: next to/above the program, above the working folder, or the one in the project's .ywmaa/engine.txt.
static b8 engine_root_find(const PROJECT* project, const char* program_path, char out_root[VFS_PATH_MAX]) {
    if (export_engine_source_find(project, 0, program_path, out_root)) return true;
    if ((program_path && find_engine_root(program_path, out_root)) || find_engine_root(".", out_root)) return true;
    char path[VFS_PATH_MAX];
    if (!project || !project_path(project, ".ywmaa/engine.txt", path) || !filesystem_exists(path)) return false;
    u64 size = 0;
    char* text = filesystem_read_file(path, &size);
    if (!text) return false;
    char line[VFS_PATH_MAX];
    const u64 length = size < sizeof(line) - 1 ? size : sizeof(line) - 1;
    memcpy(line, text, length);
    line[length] = 0;
    yfree(text);
    line[strcspn(line, "\r\n")] = 0;
    return line[0] && find_engine_root(line, out_root);
}

// Tier 2: builds a missing Export Template with `zig build export-template` in the engine's folder.
static b8 template_build_with_zig(const char* zig_path, const char* engine_root, E_EXPORT_TARGET target, b8 cooked_only) {
    const char* argv[10];
    u32 ac = 0;
    argv[ac++] = zig_path;
    argv[ac++] = "build";
    argv[ac++] = "export-template";
    argv[ac++] = "-Doptimize=ReleaseFast";
    argv[ac++] = cooked_only ? "-Druntime-importers=false" : "-Druntime-importers=true";
    switch (target) {
        case EXPORT_TARGET_LINUX:
#if !defined(__linux__) || defined(__ANDROID__)
            argv[ac++] = "-Dtarget=x86_64-linux-gnu";
#endif
            break;
        case EXPORT_TARGET_WINDOWS:
#ifndef _WIN32
            argv[ac++] = "-Dtarget=x86_64-windows";
#endif
            break;
        case EXPORT_TARGET_WEB:
            argv[ac++] = "-Dtarget=wasm32-emscripten";
            argv[ac++] = "-Dtemplate=true";
            break;
        case EXPORT_TARGET_ANDROID: argv[ac++] = "-Dtarget=aarch64-linux-android"; break;
        case EXPORT_TARGET_QUEST:
            argv[ac++] = "-Dtarget=aarch64-linux-android";
            argv[ac++] = "-Dopenxr=true";
            break;
        default: return false;
    }
    argv[ac] = 0;
    PRINT_INFO("[export] Tier 2: no %s export template, building it: %s build export-template in %s", export_target_name(target), zig_path, engine_root);
    return run_sync(argv, engine_root);
}

static b8 run_zig_build_sync(const char* zig_path, const char* project_dir, E_EXPORT_TARGET target, const char* engine_root) {
    const char* target_triple = 0;
    if (target == EXPORT_TARGET_LINUX) {
#if !defined(__linux__) || defined(__ANDROID__)
        target_triple = "x86_64-linux-gnu";
#endif
    } else if (target == EXPORT_TARGET_WINDOWS) {
        target_triple = "x86_64-windows";
    } else if (target == EXPORT_TARGET_ANDROID || target == EXPORT_TARGET_QUEST) {
        target_triple = "aarch64-linux-android";
    } else {
        return false;
    }

    char engine_arg[VFS_PATH_MAX + 16];
    char targ_arg[64] = {0};
    const char* argv[8];
    u32 ac = 0;
    argv[ac++] = zig_path;
    argv[ac++] = "build";
    argv[ac++] = "-Doptimize=ReleaseFast";
    if (target_triple) {
        snprintf(targ_arg, sizeof(targ_arg), "-Dtarget=%s", target_triple);
        argv[ac++] = targ_arg;
    }
    if (engine_root && engine_root[0]) {
        snprintf(engine_arg, sizeof(engine_arg), "-Dengine=%s", engine_root);
        argv[ac++] = engine_arg;
    }
    argv[ac] = 0;

    if (target_triple) {
        PRINT_INFO("[export] Tier 2: running %s build -Doptimize=ReleaseFast %s in %s", zig_path, targ_arg, project_dir);
    } else {
        PRINT_INFO("[export] Tier 2: running %s build -Doptimize=ReleaseFast in %s", zig_path, project_dir);
    }
    return run_sync(argv, project_dir);
}

static b8 binary_matches_target_arch(const char* path, E_EXPORT_TARGET target) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    u8 hdr[24] = {0};
    const size_t n = fread(hdr, 1, sizeof(hdr), f);
    fclose(f);
    if (n >= 20 && hdr[0] == 0x7F && hdr[1] == 'E' && hdr[2] == 'L' && hdr[3] == 'F') {
        const u16 e_machine = (u16)hdr[18] | ((u16)hdr[19] << 8);
        if (target == EXPORT_TARGET_ANDROID || target == EXPORT_TARGET_QUEST) {
            return e_machine == 183;  // EM_AARCH64
        }
        if (target == EXPORT_TARGET_LINUX) {
#if defined(__aarch64__)
            return e_machine == 183;
#else
            return e_machine == 62;   // EM_X86_64
#endif
        }
        if (target == EXPORT_TARGET_WINDOWS) return false;
    }
    return true;
}

static b8 find_game_lib_for_target(const PROJECT* project, E_EXPORT_TARGET target, char out_path[VFS_PATH_MAX]) {
    if (!project || !project->game_lib[0]) return false;
    const char* name = project->game_lib;
    const char* prefix = (target == EXPORT_TARGET_WINDOWS) ? "" : "lib";
    const char* ext = (target == EXPORT_TARGET_WINDOWS) ? ".dll" : ".so";
    const char* dirs[4];
    u32 count = 0;
    if (target == EXPORT_TARGET_LINUX) {
        dirs[count++] = "bin/x86_64-linux";
        dirs[count++] = "zig-out/lib";
        dirs[count++] = "bin";
    } else if (target == EXPORT_TARGET_WINDOWS) {
        dirs[count++] = "bin/x86_64-windows";
        dirs[count++] = "zig-out/bin";
        dirs[count++] = "bin";
    } else if (target == EXPORT_TARGET_ANDROID || target == EXPORT_TARGET_QUEST) {
        dirs[count++] = "bin/arm64-v8a";
        dirs[count++] = "bin/aarch64-linux-android";
        dirs[count++] = "zig-out/lib";
    } else {
        return false;
    }
    char rel[VFS_PATH_MAX];
    for (u32 i = 0; i < count; ++i) {
        snprintf(rel, sizeof(rel), "%s/%s%s%s", dirs[i], prefix, name, ext);
        if (project_path(project, rel, out_path) && filesystem_exists(out_path) && binary_matches_target_arch(out_path, target)) return true;
    }
    out_path[0] = 0;
    return false;
}

typedef struct ZIP_COLLECT_CTX {
    const char* root_dir;
    const char* rel_prefix;
    YZIP_INPUT_FILE* files;
    char** owned_paths;
    char** owned_names;
} ZIP_COLLECT_CTX;

static void zip_collect_recursive(ZIP_COLLECT_CTX* ctx, const char* dir, const char* rel);

static void zip_collect_cb(const char* name, b8 is_folder, void* user) {
    ZIP_COLLECT_CTX* ctx = user;
    char full[VFS_PATH_MAX], rel[VFS_PATH_MAX];
    snprintf(full, sizeof(full), "%s/%s", ctx->root_dir, name);
    if (ctx->rel_prefix && ctx->rel_prefix[0]) snprintf(rel, sizeof(rel), "%s/%s", ctx->rel_prefix, name);
    else snprintf(rel, sizeof(rel), "%s", name);
    if (is_folder) {
        zip_collect_recursive(ctx, full, rel);
    } else {
        u64 flen = strlen(full) + 1, rlen = strlen(rel) + 1;
        char* fp = yallocate_aligned(flen, 1, MEMORY_TAG_STRING);
        char* rn = yallocate_aligned(rlen, 1, MEMORY_TAG_STRING);
        memcpy(fp, full, flen);
        memcpy(rn, rel, rlen);
        darray_push(ctx->owned_paths, fp);
        darray_push(ctx->owned_names, rn);
        const YZIP_INPUT_FILE item = {.source_path = fp, .entry_name = rn, .align = 0};
        darray_push(ctx->files, item);
    }
}

static void zip_collect_recursive(ZIP_COLLECT_CTX* ctx, const char* dir, const char* rel) {
    const char* old_dir = ctx->root_dir;
    const char* old_rel = ctx->rel_prefix;
    ctx->root_dir = dir;
    ctx->rel_prefix = rel;
    filesystem_list(dir, zip_collect_cb, ctx);
    ctx->root_dir = old_dir;
    ctx->rel_prefix = old_rel;
}

static void patch_html_title(const char* index_path, const char* title) {
    if (!title || !title[0] || !filesystem_exists(index_path)) return;
    u64 size = 0;
    char* html = filesystem_read_file(index_path, &size);
    if (!html) return;
    const char* start = strstr(html, "<title>");
    const char* end = start ? strstr(start, "</title>") : 0;
    if (start && end && end > start) {
        const u64 pre = (u64)(start + 7 - html);
        const u64 tlen = strlen(title);
        const u64 post = (u64)(html + size - end);
        char* next = yallocate_aligned(pre + tlen + post + 1, 1, MEMORY_TAG_STRING);
        if (next) {
            memcpy(next, html, pre);
            memcpy(next + pre, title, tlen);
            memcpy(next + pre + tlen, end, post);
            next[pre + tlen + post] = 0;
            filesystem_write_file(index_path, next, pre + tlen + post);
            yfree(next);
        }
    }
    yfree(html);
}

static void patch_html_generator(const char* index_path, const char* engine_ver) {
    if (!engine_ver || !engine_ver[0] || !filesystem_exists(index_path)) return;
    u64 size = 0;
    char* html = filesystem_read_file(index_path, &size);
    if (!html) return;
    static const char marker[] = "<meta name=\"generator\" content=\"Ywmaa Engine\">";
    const char* found = strstr(html, marker);
    if (found) {
        char replacement[128];
        const i32 rlen = snprintf(replacement, sizeof(replacement), "<meta name=\"generator\" content=\"Ywmaa Engine %s\">", engine_ver);
        if (rlen > 0 && rlen < (i32)sizeof(replacement)) {
            const u64 pre = (u64)(found - html);
            const u64 mlen = sizeof(marker) - 1;
            const u64 post = size - (pre + mlen);
            char* next = yallocate_aligned(pre + (u64)rlen + post + 1, 1, MEMORY_TAG_STRING);
            if (next) {
                memcpy(next, html, pre);
                memcpy(next + pre, replacement, (u64)rlen);
                memcpy(next + pre + (u64)rlen, found + mlen, post);
                next[pre + (u64)rlen + post] = 0;
                filesystem_write_file(index_path, next, pre + (u64)rlen + post);
                yfree(next);
            }
        }
    }
    yfree(html);
}

static void remove_tree_cb(const char* name, b8 is_folder, void* user) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", (const char*)user, name);
    if (is_folder) filesystem_list(path, remove_tree_cb, path);
    filesystem_remove(path);
}

typedef struct AOT_SCRIPT_ITEM {
    char os_path[VFS_PATH_MAX];
    char res_path[VFS_PATH_MAX];
    char symbol[64];
    ASSET_ID asset_id;
} AOT_SCRIPT_ITEM;

typedef struct AOT_COLLECT_CTX {
    const char* cur_dir;
    const char* cur_res;
    AOT_SCRIPT_ITEM* items;
} AOT_COLLECT_CTX;

static void aot_collect_recursive(AOT_COLLECT_CTX* ctx, const char* dir, const char* res_prefix);

static ASSET_ID aot_read_sidecar_id(const char* os_path, const char* res_path) {
    char imp_path[VFS_PATH_MAX];
    if (snprintf(imp_path, sizeof(imp_path), "%s.import", os_path) < (i32)sizeof(imp_path) && filesystem_exists(imp_path)) {
        YTEXT* txt = ytext_load(imp_path, false);
        if (txt) {
            ASSET_ID id = ytext_get_id(ytext_root(txt), "id");
            ytext_destroy(txt);
            if (asset_id_is_valid(id)) return id;
        }
    }
    return asset_id_from_text(ASSET_ID_NONE, res_path);
}

static void aot_collect_cb(const char* name, b8 is_folder, void* user) {
    AOT_COLLECT_CTX* ctx = user;
    char full[VFS_PATH_MAX], res[VFS_PATH_MAX];
    if (snprintf(full, sizeof(full), "%s/%s", ctx->cur_dir, name) >= (i32)sizeof(full)) return;
    if (ctx->cur_res[0]) {
        if (snprintf(res, sizeof(res), "%s/%s", ctx->cur_res, name) >= (i32)sizeof(res)) return;
    } else {
        if (snprintf(res, sizeof(res), "res://%s", name) >= (i32)sizeof(res)) return;
    }
    if (is_folder) {
        aot_collect_recursive(ctx, full, res);
    } else if (ends_with_ci(name, ".yscript")) {
        AOT_SCRIPT_ITEM item = {0};
        snprintf(item.os_path, sizeof(item.os_path), "%s", full);
        snprintf(item.res_path, sizeof(item.res_path), "%s", res);
        yscript_transpile_make_symbol(res, item.symbol);
        item.asset_id = aot_read_sidecar_id(full, res);
        darray_push(ctx->items, item);
    }
}

static void aot_collect_recursive(AOT_COLLECT_CTX* ctx, const char* dir, const char* res_prefix) {
    const char* old_dir = ctx->cur_dir;
    const char* old_res = ctx->cur_res;
    ctx->cur_dir = dir;
    ctx->cur_res = res_prefix;
    filesystem_list(dir, aot_collect_cb, ctx);
    ctx->cur_dir = old_dir;
    ctx->cur_res = old_res;
}

static const char* aot_target_triple(E_EXPORT_TARGET target) {
    switch (target) {
        case EXPORT_TARGET_LINUX:
#if !defined(__linux__) || defined(__ANDROID__)
            return "x86_64-linux-gnu";
#else
            return 0;
#endif
        case EXPORT_TARGET_WINDOWS:
#ifndef _WIN32
            return "x86_64-windows";
#else
            return 0;
#endif
        case EXPORT_TARGET_ANDROID:
        case EXPORT_TARGET_QUEST:
            return "aarch64-linux-android";
        default:
            return 0;
    }
}

static b8 aot_compile_yscripts(
    const PROJECT* project,
    const PROJECT_EXPORT_PRESET* preset,
    const EXPORT_RUN_CONFIG* config,
    E_EXPORT_TARGET target,
    const char* assets_dir,
    char out_lib_path[VFS_PATH_MAX],
    u32* out_script_count,
    char warning_buf[384]) {
    out_lib_path[0] = 0;
    *out_script_count = 0;
    if (!filesystem_exists(assets_dir)) return false;

    AOT_COLLECT_CTX cctx = {.items = darray_create(AOT_SCRIPT_ITEM)};
    aot_collect_recursive(&cctx, assets_dir, "");
    const u32 count = (u32)darray_length(cctx.items);
    if (count == 0) {
        darray_destroy(cctx.items);
        return false;
    }

    const E_EXPORT_AOT_MODE mode = project_effective_aot_mode(project, preset);
    if (config->no_zig || mode == EXPORT_AOT_OFF) {
        PRINT_INFO("[export] YScript AOT disabled (%u .yscript file(s)); keeping scripts interpreted.", count);
        darray_destroy(cctx.items);
        return false;
    }
    if (!yscript_transpiler_is_available()) {
        PRINT_INFO("[export] YScript transpiler not built in; keeping %u .yscript file(s) interpreted.", count);
        darray_destroy(cctx.items);
        return false;
    }
    if (target == EXPORT_TARGET_WEB) {
        PRINT_INFO("[export] Web Tier 1 export keeps %u .yscript file(s) interpreted.", count);
        darray_destroy(cctx.items);
        return false;
    }

    char zig_path[VFS_PATH_MAX] = {0};
    if (!export_zig_find_ex(project, config->zig_override, config->program_path, config->engine_root_override, zig_path)) {
        PRINT_INFO("[export] zig compiler not found; falling back to interpreted YScript (%u script(s)).", count);
        if ((mode == EXPORT_AOT_C || mode == EXPORT_AOT_ZIG) && warning_buf && !warning_buf[0]) {
            set_msg(warning_buf, 384, "zig not found; %u .yscript script(s) kept interpreted.", count);
        }
        darray_destroy(cctx.items);
        return false;
    }

    char engine_root[VFS_PATH_MAX] = {0};
    if (!export_engine_source_find(project, config->engine_root_override, config->program_path, engine_root) &&
        !engine_root_find(project, config->program_path, engine_root)) {
        PRINT_WARNING("[export] Engine headers/SDK not found; falling back to interpreted YScript (%u script(s)).", count);
        darray_destroy(cctx.items);
        return false;
    }

    const E_YSCRIPT_TRANSPILE_LANG lang = (mode == EXPORT_AOT_ZIG) ? YSCRIPT_TRANSPILE_ZIG : YSCRIPT_TRANSPILE_C99;
    const char* ext = (lang == YSCRIPT_TRANSPILE_ZIG) ? ".zig" : ".c";
    char stage_rel[VFS_PATH_MAX], stage_dir[VFS_PATH_MAX];
    snprintf(stage_rel, sizeof(stage_rel), ".ywmaa/export/%s/aot_scripts", export_target_name(target));
    project_path(project, stage_rel, stage_dir);
    if (filesystem_exists(stage_dir)) filesystem_list(stage_dir, remove_tree_cb, stage_dir);
    filesystem_create_parent_folders(stage_dir);
    filesystem_folder_create(stage_dir);

    ALLOCATOR alloc = allocator_heap(MEMORY_TAG_GAME);
    YSCRIPT_AOT_BUNDLE_ENTRY* entries = yallocate((u64)count * sizeof(YSCRIPT_AOT_BUNDLE_ENTRY), MEMORY_TAG_GAME);
    const char** zig_imports = yallocate((u64)count * sizeof(const char*), MEMORY_TAG_GAME);
    char(*zig_import_bufs)[128] = yallocate((u64)count * sizeof(*zig_import_bufs), MEMORY_TAG_GAME);
    char(*gen_files)[VFS_PATH_MAX] = yallocate((u64)count * sizeof(*gen_files), MEMORY_TAG_GAME);
    b8 ok = (entries && zig_imports && zig_import_bufs && gen_files);

    // Ensure unique symbol prefixes within bundle.
    for (u32 i = 0; ok && i < count; ++i) {
        for (u32 j = 0; j < i; ++j) {
            if (strcmp(cctx.items[i].symbol, cctx.items[j].symbol) == 0) {
                char base[48];
                snprintf(base, sizeof(base), "%.47s", cctx.items[i].symbol);
                snprintf(cctx.items[i].symbol, sizeof(cctx.items[i].symbol), "%s_%u", base, i);
            }
        }
    }

    for (u32 i = 0; ok && i < count; ++i) {
        u64 src_len = 0;
        char* src = filesystem_read_file(cctx.items[i].os_path, &src_len);
        if (!src) {
            PRINT_WARNING("[export] AOT failed to read '%s'; keeping scripts interpreted.", cctx.items[i].os_path);
            ok = false;
            break;
        }
        const YSCRIPT_TRANSPILE_OPTIONS topts = {
            .lang = lang,
            .source_path = cctx.items[i].res_path,
            .symbol_prefix = cctx.items[i].symbol,
            .asset_id = cctx.items[i].asset_id,
            .emit_line_directives = true,
            .optimize_ir = true,
        };
        u64 gen_len = 0;
        char terr[256] = {0};
        char* gen = yscript_transpile_source(src, src_len, &topts, &alloc, &gen_len, terr, sizeof(terr));
        yfree(src);
        if (!gen) {
            PRINT_WARNING("[export] AOT transpile failed for '%s': %s. Keeping scripts interpreted.", cctx.items[i].res_path, terr);
            ok = false;
            break;
        }
        snprintf(gen_files[i], VFS_PATH_MAX, "%s/%s%s", stage_dir, cctx.items[i].symbol, ext);
        ok = filesystem_write_file(gen_files[i], gen, gen_len);
        allocator_free(&alloc, gen, gen_len + 1U);
        entries[i] = (YSCRIPT_AOT_BUNDLE_ENTRY){
            .asset_id = cctx.items[i].asset_id,
            .source_path = cctx.items[i].res_path,
            .symbol_prefix = cctx.items[i].symbol,
        };
        snprintf(zig_import_bufs[i], sizeof(zig_import_bufs[i]), "%s.zig", cctx.items[i].symbol);
        zig_imports[i] = zig_import_bufs[i];
    }

    char bundle_path[VFS_PATH_MAX];
    snprintf(bundle_path, sizeof(bundle_path), "%s/yscript_aot_bundle%s", stage_dir, ext);
    if (ok) {
        u64 blen = 0;
        char berr[256] = {0};
        char* bundle_src = yscript_aot_emit_bundle(lang, entries, lang == YSCRIPT_TRANSPILE_ZIG ? zig_imports : 0, count, &alloc, &blen, berr, sizeof(berr));
        if (!bundle_src) {
            PRINT_WARNING("[export] AOT bundle generation failed: %s", berr);
            ok = false;
        } else {
            ok = filesystem_write_file(bundle_path, bundle_src, blen);
            allocator_free(&alloc, bundle_src, blen + 1U);
        }
    }

    if (ok) {
        const char* lib_name = (target == EXPORT_TARGET_WINDOWS) ? "ywmaa_aot_scripts.dll" : "libywmaa_aot_scripts.so";
        snprintf(out_lib_path, VFS_PATH_MAX, "%s/%s", stage_dir, lib_name);
        const char* triple = aot_target_triple(target);

        if (lang == YSCRIPT_TRANSPILE_C99) {
            char inc_arg[VFS_PATH_MAX + 4];
            snprintf(inc_arg, sizeof(inc_arg), "-I%s/engine/src", engine_root);
            const char** argv = yallocate(((u64)count + 16U) * sizeof(const char*), MEMORY_TAG_GAME);
            u32 ac = 0;
            argv[ac++] = zig_path;
            argv[ac++] = "cc";
            argv[ac++] = "-shared";
            if (target != EXPORT_TARGET_WINDOWS) argv[ac++] = "-fPIC";
            argv[ac++] = "-std=c11";
            argv[ac++] = "-O2";
            argv[ac++] = "-DYEXPORT";
            if (triple) {
                argv[ac++] = "-target";
                argv[ac++] = triple;
            }
            argv[ac++] = inc_arg;
            for (u32 i = 0; i < count; ++i) argv[ac++] = gen_files[i];
            argv[ac++] = bundle_path;
            argv[ac++] = "-o";
            argv[ac++] = out_lib_path;
            argv[ac] = 0;
            PRINT_INFO("[export] AOT compiling %u YScript module(s) as C99 -> '%s'", count, out_lib_path);
            ok = run_sync(argv, ".");
            yfree(argv);
        } else {
            char root_mod[VFS_PATH_MAX + 16], rt_mod[VFS_PATH_MAX + 48], emit_arg[VFS_PATH_MAX + 16];
            snprintf(root_mod, sizeof(root_mod), "-Mroot=%s", bundle_path);
            snprintf(rt_mod, sizeof(rt_mod), "-Myscript_aot_rt=%s/sdk/zig/yscript_aot_rt.zig", engine_root);
            snprintf(emit_arg, sizeof(emit_arg), "-femit-bin=%s", out_lib_path);
            const char* argv[16];
            u32 ac = 0;
            argv[ac++] = zig_path;
            argv[ac++] = "build-lib";
            argv[ac++] = "-dynamic";
            argv[ac++] = "-O";
            argv[ac++] = "ReleaseFast";
            argv[ac++] = "-lc";
            if (triple) {
                argv[ac++] = "-target";
                argv[ac++] = triple;
            }
            argv[ac++] = "--dep";
            argv[ac++] = "yscript_aot_rt";
            argv[ac++] = root_mod;
            argv[ac++] = rt_mod;
            argv[ac++] = emit_arg;
            argv[ac] = 0;
            PRINT_INFO("[export] AOT compiling %u YScript module(s) as Zig -> '%s'", count, out_lib_path);
            ok = run_sync(argv, ".");
        }

        if (!ok) {
            out_lib_path[0] = 0;
            PRINT_WARNING("[export] AOT compilation failed; falling back to interpreted YScript (%u script(s)).", count);
            if (warning_buf && !warning_buf[0]) {
                set_msg(warning_buf, 384, "AOT compile failed; %u .yscript script(s) kept interpreted.", count);
            }
        } else {
            *out_script_count = count;
        }
    }

    if (entries) yfree(entries);
    if (zig_imports) yfree(zig_imports);
    if (zig_import_bufs) yfree(zig_import_bufs);
    if (gen_files) yfree(gen_files);
    darray_destroy(cctx.items);
    return ok;
}

b8 export_project_run(const EXPORT_RUN_CONFIG* config, EXPORT_RUN_RESULT* out_result) {
    if (!config || !out_result) return false;
    memset(out_result, 0, sizeof(*out_result));

    PROJECT project;
    if (config->project_in_memory) {
        project = *config->project_in_memory;
    } else if (!config->project_path || !project_load(config->project_path, &project)) {
        set_msg(out_result->error, sizeof(out_result->error), "Failed to load project at '%s'.", config->project_path ? config->project_path : "");
        return false;
    }

    const E_EXPORT_TARGET target = config->target;
    const E_ASSET_TARGET atarget = export_target_asset_target(target);
    PROJECT_EXPORT_PRESET preset = config->preset_override ? *config->preset_override : project.exports[target];
    char slug[64];
    export_slug_from_name(project.name, slug);

    // Resolve output path.
    if (preset.output_path[0]) {
        const b8 is_abs = preset.output_path[0] == '/' || (isalpha((unsigned char)preset.output_path[0]) && preset.output_path[1] == ':');
        if (is_abs) snprintf(out_result->output_path, sizeof(out_result->output_path), "%s", preset.output_path);
        else project_path(&project, preset.output_path, out_result->output_path);
    } else {
        char rel[VFS_PATH_MAX];
        if (target == EXPORT_TARGET_ANDROID || target == EXPORT_TARGET_QUEST) {
            snprintf(rel, sizeof(rel), ".ywmaa/export/%s/%s.apk", export_target_name(target), slug);
        } else {
            snprintf(rel, sizeof(rel), ".ywmaa/export/%s/%s", export_target_name(target), slug);
        }
        project_path(&project, rel, out_result->output_path);
    }

    // Check template availability before spending time cooking (unless pack_only).
    // A missing template is built with zig when it is there (Tier 2): the two are independent.
    if (!config->pack_only &&
        !export_template_find(target, preset.cooked_only, config->templates_dir, config->program_path, out_result->template_path)) {
        const b8 may_use_zig = !config->no_zig && preset.aot_on_export != EXPORT_AOT_OFF;
        char zig_path[VFS_PATH_MAX], engine_root[VFS_PATH_MAX];
        const b8 has_zig = may_use_zig && export_zig_find(&project, config->zig_override, zig_path);
        const b8 has_engine = has_zig && export_engine_source_find(&project, config->engine_root_override, config->program_path, engine_root);
        b8 built = false;
        if (has_engine) {
            progress_report(config, 0.05f, "Building export template with zig...");
            if (template_build_with_zig(zig_path, engine_root, target, preset.cooked_only)) {
                char built_dir[VFS_PATH_MAX];
                snprintf(built_dir, sizeof(built_dir), "%s/zig-out/templates", engine_root);
                built = export_template_find(target, preset.cooked_only, built_dir, config->program_path, out_result->template_path);
            }
        }
        if (!built) {
            if (!may_use_zig) {
                set_msg(out_result->error, sizeof(out_result->error),
                        "Export template for '%s' not found, and zig is disabled (%s). Enable zig or place the template in templates/%s/.",
                        export_target_name(target),
                        config->no_zig ? "--no-zig" : "AOT Off",
                        export_target_name(target));
            } else if (has_engine) {
                set_msg(out_result->error, sizeof(out_result->error),
                        "Export template for '%s' not found, and building it with zig failed (`zig build export-template` in %s). The log says why.",
                        export_target_name(target), engine_root);
            } else if (has_zig) {
                set_msg(out_result->error, sizeof(out_result->error),
                        "Export template for '%s' not found, and zig can't build it: the engine source (build.zig) wasn't found. Write it into .ywmaa/engine.txt or place the template in templates/%s/.",
                        export_target_name(target), export_target_name(target));
            } else {
                set_msg(out_result->error, sizeof(out_result->error),
                        "Export template for '%s' not found. Install zig to build it, run `zig build export-template`, or place it in templates/%s/.",
                        export_target_name(target), export_target_name(target));
            }
            return false;
        }
        out_result->used_zig = true;
    }

    // Stage 0.5: Optional YScript AOT transpilation & compilation (before packing so raw .yscript can be stripped).
    char assets_dir[VFS_PATH_MAX], cooked_dir[VFS_PATH_MAX], engine_assets[VFS_PATH_MAX], pak_rel[VFS_PATH_MAX];
    project_path(&project, "assets", assets_dir);
    project_path(&project, ".ywmaa/cache/assets", cooked_dir);
    char aot_lib_path[VFS_PATH_MAX] = {0};
    if (!config->pack_only) {
        if (aot_compile_yscripts(&project, &preset, config, target, assets_dir, aot_lib_path, &out_result->aot_script_count, out_result->warning)) {
            out_result->aot_scripts_compiled = true;
            out_result->used_zig = true;
            if (project.scripting_strip_interpreter_when_aot) {
                char stripped_tpl[VFS_PATH_MAX] = {0};
                if (export_template_find_no_yscript(target, preset.cooked_only, config->templates_dir, config->program_path, stripped_tpl)) {
                    memcpy(out_result->template_path, stripped_tpl, sizeof(stripped_tpl));
                    out_result->interpreter_stripped = true;
                    PRINT_INFO("[export] Using interpreter-stripped export template: %s", stripped_tpl);
                } else {
                    PRINT_INFO("[export] AOT scripts compiled; no -no-yscript template found, keeping template as-is (raw .yscript stripped from game.ypak).");
                }
            }
        }
    }

    // Stage 1: Cook & pack game.ypak.
    progress_report(config, 0.1f, "Cooking & packing game.ypak...");
    if (config->pack_only && preset.output_path[0]) {
        snprintf(out_result->pak_path, sizeof(out_result->pak_path), "%s", out_result->output_path);
    } else {
        snprintf(pak_rel, sizeof(pak_rel), ".ywmaa/export/%s/game.ypak", export_target_name(target));
        project_path(&project, pak_rel, out_result->pak_path);
    }
    const b8 has_engine_assets = export_engine_assets_find(config->program_path, engine_assets);

    const char* entry_scene = project.entry_scene_path;
    const char* const* scenes = config->scenes;
    u32 scene_count = config->scene_count;
    if (!scene_count && !config->pack_all_assets && entry_scene[0]) {
        scenes = &entry_scene;
        scene_count = 1;
    }

    const b8 keep_orig = (target == EXPORT_TARGET_ANDROID || target == EXPORT_TARGET_QUEST) && preset.keep_original_images;
    const ASSET_PAK_CONFIG pak_cfg = {
        .assets_folder = assets_dir,
        .cooked_folder = cooked_dir,
        .output_path = out_result->pak_path,
        .engine_assets_folder = has_engine_assets ? engine_assets : 0,
        .project_file_path = project.path,
        .target = atarget,
        .scene_paths = scenes,
        .scene_count = scene_count,
        .cooked_only = preset.cooked_only && !keep_orig,
        .compress = preset.compress_pak,
        .include_engine_baseline = true,
        .pack_all_assets = config->pack_all_assets,
        .exclude_yscript_sources = out_result->aot_scripts_compiled && project.scripting_strip_interpreter_when_aot,
    };
    if (!asset_pak_write(&pak_cfg, &out_result->pak_result)) {
        set_msg(out_result->error, sizeof(out_result->error), "Failed to cook and pack game.ypak.");
        return false;
    }

    // Stage 2: Verify LEVEL_MEMORY_MANIFEST.
    progress_report(config, 0.55f, "Verifying memory manifest...");
    if (vfs_pak_peek_manifest_file(out_result->pak_path, entry_scene[0] ? entry_scene : 0, &out_result->manifest) ||
        vfs_pak_peek_manifest_file(out_result->pak_path, 0, &out_result->manifest)) {
        LEVEL_MEMORY_BUDGETS budgets = {0};
        if (project.initial_size_mib > 0) budgets.scene_cpu_budget_bytes = (u64)project.initial_size_mib * 1024ULL * 1024ULL;
        asset_level_preflight_check(&out_result->manifest, &budgets, &out_result->preflight);
        if (!out_result->preflight.ok) {
            set_msg(out_result->warning, sizeof(out_result->warning), "Manifest warning: %s", out_result->preflight.message);
        }
    }

    if (config->pack_only) {
        progress_report(config, 1.0f, "Packed game.ypak.");
        out_result->ok = true;
        return true;
    }

    // Stage 3: Tier 2 optional `zig` game_lib build / locate prebuilt library.
    progress_report(config, 0.68f, "Preparing game library...");
    char game_lib_path[VFS_PATH_MAX] = {0};
    if (project.game_lib[0] && target != EXPORT_TARGET_WEB) {
        char build_zig[VFS_PATH_MAX], zig_path[VFS_PATH_MAX], engine_root[VFS_PATH_MAX];
        const b8 has_build_zig = project_path(&project, "build.zig", build_zig) && filesystem_exists(build_zig);
        const b8 wants_zig = !config->no_zig && preset.aot_on_export != EXPORT_AOT_OFF && has_build_zig;
        if (wants_zig && export_zig_find(&project, config->zig_override, zig_path)) {
            if (!export_engine_source_find(&project, config->engine_root_override, config->program_path, engine_root) &&
                !engine_root_find(&project, config->program_path, engine_root)) {
                engine_root[0] = 0;
            }
            if (run_zig_build_sync(zig_path, project.folder, target, engine_root[0] ? engine_root : 0)) {
                out_result->used_zig = true;
            } else {
                PRINT_WARNING("[export] Tier 2 zig build failed; falling back to prebuilt game_lib if present.");
            }
        }
        if (!find_game_lib_for_target(&project, target, game_lib_path)) {
            if (!out_result->warning[0]) {
                set_msg(out_result->warning, sizeof(out_result->warning),
                        "game_lib '%s' not found for %s (install zig or place prebuilt library in bin/). Exported scenes/assets only.",
                        project.game_lib, export_target_name(target));
            }
        }
    }

    // Stage 4: Package target bundle.
    progress_report(config, 0.82f, "Packaging bundle...");
    char tpl_dir[VFS_PATH_MAX];
    path_dirname(out_result->template_path, tpl_dir);

    if (target == EXPORT_TARGET_LINUX) {
        char exe_out[VFS_PATH_MAX], lib_out[VFS_PATH_MAX], pak_out[VFS_PATH_MAX], tpl_lib[VFS_PATH_MAX];
        snprintf(exe_out, sizeof(exe_out), "%s/%s", out_result->output_path, slug);
        snprintf(lib_out, sizeof(lib_out), "%s/lib", out_result->output_path);
        snprintf(pak_out, sizeof(pak_out), "%s/game.ypak", out_result->output_path);
        snprintf(tpl_lib, sizeof(tpl_lib), "%s/lib", tpl_dir);
        filesystem_folder_create(out_result->output_path);
        filesystem_folder_create(lib_out);
        if (!copy_file_exact(out_result->template_path, exe_out, true) ||
            !copy_dir_libs(tpl_lib, lib_out, ".so", 0) ||
            !copy_file_exact(out_result->pak_path, pak_out, false)) {
            set_msg(out_result->error, sizeof(out_result->error), "Failed to assemble Linux bundle in '%s'.", out_result->output_path);
            return false;
        }
        if (game_lib_path[0]) {
            char dst_lib[VFS_PATH_MAX];
            snprintf(dst_lib, sizeof(dst_lib), "%s/lib%s.so", lib_out, project.game_lib);
            out_result->game_lib_packaged = copy_file_exact(game_lib_path, dst_lib, true);
        }
        if (aot_lib_path[0]) {
            char dst_aot[VFS_PATH_MAX];
            snprintf(dst_aot, sizeof(dst_aot), "%s/libywmaa_aot_scripts.so", lib_out);
            (void)copy_file_exact(aot_lib_path, dst_aot, true);
        }
        char extra_plugins[VFS_PATH_MAX];
        if (project_path(&project, "bin/x86_64-linux", extra_plugins)) copy_dir_libs(extra_plugins, lib_out, ".so", 0);
    } else if (target == EXPORT_TARGET_WINDOWS) {
        char exe_out[VFS_PATH_MAX], pak_out[VFS_PATH_MAX];
        snprintf(exe_out, sizeof(exe_out), "%s/%s.exe", out_result->output_path, slug);
        snprintf(pak_out, sizeof(pak_out), "%s/game.ypak", out_result->output_path);
        filesystem_folder_create(out_result->output_path);
        if (!copy_file_exact(out_result->template_path, exe_out, false) ||
            !copy_dir_libs(tpl_dir, out_result->output_path, ".dll", 0) ||
            !copy_file_exact(out_result->pak_path, pak_out, false)) {
            set_msg(out_result->error, sizeof(out_result->error), "Failed to assemble Windows bundle in '%s'.", out_result->output_path);
            return false;
        }
        if (game_lib_path[0]) {
            char dst_lib[VFS_PATH_MAX];
            snprintf(dst_lib, sizeof(dst_lib), "%s/%s.dll", out_result->output_path, project.game_lib);
            out_result->game_lib_packaged = copy_file_exact(game_lib_path, dst_lib, false);
        }
        if (aot_lib_path[0]) {
            char dst_aot[VFS_PATH_MAX];
            snprintf(dst_aot, sizeof(dst_aot), "%s/ywmaa_aot_scripts.dll", out_result->output_path);
            (void)copy_file_exact(aot_lib_path, dst_aot, false);
        }
        char extra_plugins[VFS_PATH_MAX];
        if (project_path(&project, "bin/x86_64-windows", extra_plugins)) copy_dir_libs(extra_plugins, out_result->output_path, ".dll", 0);
    } else if (target == EXPORT_TARGET_WEB) {
        const b8 wants_zip = ends_with_ci(out_result->output_path, ".zip");
        char work_dir[VFS_PATH_MAX];
        if (wants_zip) {
            char rel_tmp[VFS_PATH_MAX];
            snprintf(rel_tmp, sizeof(rel_tmp), ".ywmaa/export/web_stage");
            project_path(&project, rel_tmp, work_dir);
            if (filesystem_exists(work_dir)) filesystem_list(work_dir, remove_tree_cb, work_dir);
        } else {
            snprintf(work_dir, sizeof(work_dir), "%s", out_result->output_path);
        }
        char err[256] = {0};
        if (!yzip_extract_to_dir(out_result->template_path, work_dir, err, sizeof(err))) {
            set_msg(out_result->error, sizeof(out_result->error), "Failed to extract web template: %s", err);
            return false;
        }
        char html_path[VFS_PATH_MAX], pak_out[VFS_PATH_MAX];
        snprintf(html_path, sizeof(html_path), "%s/index.html", work_dir);
        snprintf(pak_out, sizeof(pak_out), "%s/game.ypak", work_dir);
        patch_html_title(html_path, preset.app_label[0] ? preset.app_label : project.name);
        patch_html_generator(html_path, yengine_version_string());
        if (!copy_file_exact(out_result->pak_path, pak_out, false)) {
            set_msg(out_result->error, sizeof(out_result->error), "Failed to copy game.ypak into web bundle.");
            return false;
        }
        if (wants_zip) {
            ZIP_COLLECT_CTX zctx = {
                .files = darray_create(YZIP_INPUT_FILE),
                .owned_paths = darray_create(char*),
                .owned_names = darray_create(char*),
            };
            zip_collect_recursive(&zctx, work_dir, "");
            const b8 zok = yzip_write_stored(out_result->output_path, zctx.files, (u32)darray_length(zctx.files), err, sizeof(err));
            for (u32 i = 0; i < darray_length(zctx.owned_paths); ++i) yfree(zctx.owned_paths[i]);
            for (u32 i = 0; i < darray_length(zctx.owned_names); ++i) yfree(zctx.owned_names[i]);
            darray_destroy(zctx.owned_paths);
            darray_destroy(zctx.owned_names);
            darray_destroy(zctx.files);
            if (!zok) {
                set_msg(out_result->error, sizeof(out_result->error), "Failed to write web zip: %s", err);
                return false;
            }
        }
    } else if (target == EXPORT_TARGET_ANDROID || target == EXPORT_TARGET_QUEST) {
        char pkg[128];
        if (preset.package_name[0]) snprintf(pkg, sizeof(pkg), "%s", preset.package_name);
        else project_export_default_package_name(&project, pkg);
        const char* label = preset.app_label[0] ? preset.app_label : (project.name[0] ? project.name : "YwmaaGame");

        char icon_os[VFS_PATH_MAX] = {0};
        if (preset.icon_path[0]) {
            if (strncmp(preset.icon_path, "res://", 6) == 0) {
                char rel_icon[VFS_PATH_MAX];
                snprintf(rel_icon, sizeof(rel_icon), "assets/%s", preset.icon_path + 6);
                project_path(&project, rel_icon, icon_os);
            } else {
                project_path(&project, preset.icon_path, icon_os);
            }
        }
        char key_path[VFS_PATH_MAX];
        if (preset.keystore_path[0]) {
            const b8 is_abs = preset.keystore_path[0] == '/' || (isalpha((unsigned char)preset.keystore_path[0]) && preset.keystore_path[1] == ':');
            if (is_abs) snprintf(key_path, sizeof(key_path), "%s", preset.keystore_path);
            else project_path(&project, preset.keystore_path, key_path);
        } else {
            project_path(&project, ".ywmaa/android_debug.key", key_path);
        }

        char id_str[64];
        asset_id_to_string(project.id, id_str);

        APK_EXTRA_LIB extra_libs[2];
        char extra_name[128] = {0};
        u32 extra_count = 0;
        if (game_lib_path[0]) {
            snprintf(extra_name, sizeof(extra_name), "lib%s.so", project.game_lib);
            extra_libs[extra_count++] = (APK_EXTRA_LIB){.source_path = game_lib_path, .entry_name = extra_name};
        }
        const b8 has_game_lib = (extra_count > 0);
        if (aot_lib_path[0]) {
            extra_libs[extra_count++] = (APK_EXTRA_LIB){.source_path = aot_lib_path, .entry_name = "libywmaa_aot_scripts.so"};
        }

        const APK_SIGN_CONFIG sign_cfg = {
            .key_file_path = key_path,
            .key_seed = id_str,
            .cert_cn = label,
            .package_name = pkg,
            .app_label = label,
            .icon_png_path = (icon_os[0] && filesystem_exists(icon_os)) ? icon_os : 0,
            .pak_path = out_result->pak_path,
            .strip_template_assets = true,
            .extra_lib_abi = "arm64-v8a",
            .extra_libs = extra_count ? extra_libs : 0,
            .extra_lib_count = extra_count,
        };
        char err[256] = {0};
        if (!apk_repackage_and_sign(out_result->template_path, out_result->output_path, &sign_cfg, err, sizeof(err))) {
            set_msg(out_result->error, sizeof(out_result->error), "APK packaging/signing failed: %s", err);
            return false;
        }
        APK_VERIFY_RESULT vr = {0};
        if (!apk_v2_verify_file(out_result->output_path, &vr)) {
            set_msg(out_result->error, sizeof(out_result->error), "APK self-verification failed: %s", vr.message);
            return false;
        }
        out_result->game_lib_packaged = has_game_lib;
    }

    progress_report(config, 1.0f, "Export complete.");
    PRINT_INFO("[export] Exported '%s' (%s) -> '%s' (engine=v%s, game_lib=%s, zig=%s).",
               project.name, export_target_name(target), out_result->output_path,
               yengine_version_string(),
               out_result->game_lib_packaged ? "yes" : "no",
               out_result->used_zig ? "yes" : "no");
    if (out_result->warning[0]) PRINT_WARNING("[export] %s", out_result->warning);
    out_result->ok = true;
    return true;
}

i32 project_export_cli(
    const char* project_path_arg,
    const char* target_name,
    const char* output_path,
    const char* templates_dir,
    const char* program_path,
    const char* zig_override,
    const char* const* scenes,
    u32 scene_count,
    b8 pack_all_assets,
    i32 cooked_only_override,
    b8 compress_pak,
    const char* package_name,
    const char* app_label,
    i32 keep_original_override,
    b8 no_zig,
    b8 pack_only) {
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0})) return 1;
    E_EXPORT_TARGET target = EXPORT_TARGET_LINUX;
    i32 exit_code = 1;
    PROJECT project;

    if (!export_target_from_name(target_name, &target)) {
        // Also accept "pc" as an alias for "linux" when packing.
        if (strcmp(target_name, "pc") == 0) target = EXPORT_TARGET_LINUX;
        else {
            PRINT_ERROR("Unknown export target '%s'. Expected linux, windows, web, android, or quest.", target_name);
            goto done;
        }
    }
    if (!project_load(project_path_arg, &project)) goto done;

    PROJECT_EXPORT_PRESET preset = project.exports[target];
    if (output_path && output_path[0]) snprintf(preset.output_path, sizeof(preset.output_path), "%s", output_path);
    if (cooked_only_override >= 0) preset.cooked_only = (cooked_only_override != 0);
    if (!compress_pak) preset.compress_pak = false;
    if (package_name && package_name[0]) snprintf(preset.package_name, sizeof(preset.package_name), "%s", package_name);
    if (app_label && app_label[0]) snprintf(preset.app_label, sizeof(preset.app_label), "%s", app_label);
    if (keep_original_override >= 0) preset.keep_original_images = (keep_original_override != 0);

    const EXPORT_RUN_CONFIG cfg = {
        .project_in_memory = &project,
        .target = target,
        .preset_override = &preset,
        .templates_dir = templates_dir,
        .program_path = program_path,
        .zig_override = zig_override,
        .no_zig = no_zig,
        .pack_only = pack_only,
        .scenes = scenes,
        .scene_count = scene_count,
        .pack_all_assets = pack_all_assets,
    };
    EXPORT_RUN_RESULT res;
    if (export_project_run(&cfg, &res)) {
        exit_code = 0;
    } else {
        PRINT_ERROR("[export] %s", res.error);
    }
done:
    memory_system_shutdown(0);
    return exit_code;
}
