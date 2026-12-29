#ifdef YUI_YWMAA
// The project's own code: its first files, the text editor, and the Code folder of the Asset Browser. That the files build and
// run is checked with the guide (test/docs/main.c).
#include "editor_code_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <data_structures/darray.h>
#include <editor_internal.h>
#include <io/filesystem.h>
#include <platform/platform.h>
#include <platform/platform_process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ui/ui_core.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

#define FOLDER ".zig-cache/editor_test/code"

#define expect_string_to_be(wanted, actual) expect_to_be_true(strcmp(wanted, actual) == 0)

static b8 text_is(const char* path, const char* wanted) {
    u64 size = 0;
    char* text = filesystem_exists(path) ? filesystem_read_file(path, &size) : 0;
    const b8 result = text && size == strlen(wanted) && memcmp(text, wanted, size) == 0;
    if (text) yfree(text);
    return result;
}

static b8 text_has(const char* path, const char* part) {
    u64 size = 0;
    char* text = filesystem_exists(path) ? filesystem_read_file(path, &size) : 0;
    b8 result = false;
    for (u64 i = 0; text && i + strlen(part) <= size && !result; ++i) result = memcmp(text + i, part, strlen(part)) == 0;
    if (text) yfree(text);
    return result;
}

static u8 names_are_made(void) {
    static const char* const names[][2] = {{"My Game", "my_game"}, {"gem_run", "gem_run"}, {"  3D  World 2!", "d_world_2"}, {"\xD9\x84\xD8\xB9\xD8\xA8\xD8\xA9", "my_game"}, {"", "my_game"}, {"A--b", "a_b"}};
    for (u32 i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        char name[EDITOR_CODE_NAME_MAX];
        editor_code_name(names[i][0], name);
        expect_string_to_be(names[i][1], name);
    }
    char longest[EDITOR_CODE_NAME_MAX * 2], name[EDITOR_CODE_NAME_MAX];
    memset(longest, 'a', sizeof(longest));
    longest[sizeof(longest) - 1] = 0;
    editor_code_name(longest, name);
    expect_to_be_true(strlen(name) == EDITOR_CODE_NAME_MAX - 1);
    return true;
}

static void files_clear(const char* folder) {
    static const char* const files[] = {"build.zig", "project.yproj", ".clangd", ".vscode/c_cpp_properties.json", "compile_flags.txt", "compile_commands.json",
                                        ".ywmaa/engine.txt", ".ywmaa/compile_flags.txt", ".ywmaa/compile_commands.json", "src/new_thing.c", "src/new_thing.zig", "src/engine.h", "assets/scenes/main.y_scene"};
    char path[VFS_PATH_MAX];
    for (u32 i = 0; i < sizeof(files) / sizeof(files[0]); ++i) {
        snprintf(path, sizeof(path), "%s/%s", folder, files[i]);
        if (filesystem_exists(path)) filesystem_remove(path);
    }
}

static u8 projects_get_code(void) {
    for (u32 language = EDITOR_CODE_C; language < EDITOR_CODE_COUNT; ++language) {
        const char* folder = language == EDITOR_CODE_C ? FOLDER "/c" : FOLDER "/zig";
        char path[VFS_PATH_MAX];
        snprintf(path, sizeof(path), "%s/x", folder);
        filesystem_create_parent_folders(path);
        files_clear(folder);
        PROJECT project, loaded;
        expect_to_be_true(project_create(folder, "New Thing", &project));
        expect_to_be_true(editor_code_create(&project, EDITOR_CODE_NONE) && !editor_code_exists(&project) && !project.game_lib[0]);
        expect_to_be_true(editor_code_create(&project, (E_EDITOR_CODE)language) && editor_code_exists(&project));
        expect_string_to_be("new_thing", project.game_lib);
        expect_to_be_true(project_load(folder, &loaded) && strcmp(loaded.game_lib, "new_thing") == 0);
        snprintf(path, sizeof(path), "%s/src/new_thing.%s", folder, language == EDITOR_CODE_C ? "c" : "zig");
        if (language == EDITOR_CODE_C) {
            expect_to_be_true(text_has(path, "new_thing_create(") && !text_has(path, "my_game"));
            char clangd_path[VFS_PATH_MAX], vscode_path[VFS_PATH_MAX];
            snprintf(clangd_path, sizeof(clangd_path), "%s/.clangd", folder);
            snprintf(vscode_path, sizeof(vscode_path), "%s/.vscode/c_cpp_properties.json", folder);
            expect_to_be_true(text_has(clangd_path, "CompilationDatabase: .ywmaa"));
            expect_to_be_true(text_has(vscode_path, ".ywmaa/compile_commands.json"));
        } else {
            expect_to_be_true(text_has(path, "exportGame(\"new_thing\"") && !text_has(path, "my_game"));
            char engine_h[VFS_PATH_MAX], clangd_path[VFS_PATH_MAX], vscode_path[VFS_PATH_MAX];
            snprintf(engine_h, sizeof(engine_h), "%s/src/engine.h", folder);
            snprintf(clangd_path, sizeof(clangd_path), "%s/.clangd", folder);
            snprintf(vscode_path, sizeof(vscode_path), "%s/.vscode/c_cpp_properties.json", folder);
            expect_to_be_false(filesystem_exists(engine_h));
            expect_to_be_false(filesystem_exists(clangd_path));
            expect_to_be_false(filesystem_exists(vscode_path));
        }
        // Somebody's own files are never written over.
        expect_to_be_false(editor_code_create(&project, (E_EDITOR_CODE)language));
        expect_to_be_true(filesystem_write_file(path, "mine", 4));
        snprintf(path, sizeof(path), "%s/build.zig", folder);
        expect_to_be_true(text_has(path, "\"new_thing\"") && filesystem_remove(path) && editor_code_create(&project, (E_EDITOR_CODE)language));
        snprintf(path, sizeof(path), "%s/src/new_thing.%s", folder, language == EDITOR_CODE_C ? "c" : "zig");
        expect_to_be_true(text_is(path, "mine"));
    }
    return true;
}

static u8 engine_is_found(void) {
    char folder[VFS_PATH_MAX];
    filesystem_create_parent_folders(FOLDER "/engine/engine/src/core/x");
    expect_to_be_true(filesystem_write_file(FOLDER "/engine/engine/src/core/game_lib.h", "", 0) || filesystem_exists(FOLDER "/engine/engine/src/core/game_lib.h"));
    expect_to_be_true(editor_engine_find(FOLDER "/engine/zig-out/bin/ywmaa", folder));
    expect_string_to_be(FOLDER "/engine", folder);
    expect_to_be_false(editor_engine_find("", folder) || editor_engine_find("/nowhere/bin/ywmaa", folder));
    PROJECT project;
    expect_to_be_true(project_load(FOLDER "/c", &project));
    editor_engine_tell(&project, FOLDER "/engine/zig-out/bin/ywmaa");
    expect_to_be_true(text_is(FOLDER "/c/.ywmaa/engine.txt", FOLDER "/engine\n"));
    expect_to_be_true(text_has(FOLDER "/c/.ywmaa/compile_flags.txt", "/engine/src") && text_has(FOLDER "/c/.ywmaa/compile_flags.txt", "/ywmaa_ui/src") &&
                      text_has(FOLDER "/c/.ywmaa/compile_flags.txt", "/src") && text_has(FOLDER "/c/.ywmaa/compile_flags.txt", "-DYIMPORT"));
    expect_to_be_true(text_has(FOLDER "/c/.ywmaa/compile_commands.json", "src/new_thing.c") && text_has(FOLDER "/c/.ywmaa/compile_commands.json", "-DYIMPORT"));
    // Missing .clangd is restored for C projects when no root compile_flags.txt / compile_commands.json exists.
    expect_to_be_true(filesystem_remove(FOLDER "/c/.clangd"));
    editor_engine_tell(&project, FOLDER "/engine/zig-out/bin/ywmaa");
    expect_to_be_true(text_has(FOLDER "/c/.clangd", "CompilationDatabase: .ywmaa"));
    // A project with its own compile_flags.txt keeps control and doesn't get a generated .clangd.
    expect_to_be_true(filesystem_remove(FOLDER "/c/.clangd"));
    expect_to_be_true(filesystem_write_file(FOLDER "/c/compile_flags.txt", "-DYIMPORT\n", 10));
    editor_engine_tell(&project, FOLDER "/engine/zig-out/bin/ywmaa");
    expect_to_be_false(filesystem_exists(FOLDER "/c/.clangd"));
    expect_to_be_true(filesystem_remove(FOLDER "/c/compile_flags.txt"));
    editor_engine_tell(&project, FOLDER "/engine/zig-out/bin/ywmaa");
    expect_to_be_true(text_has(FOLDER "/c/.clangd", "CompilationDatabase: .ywmaa"));
    // From an editor somewhere else, what is there stays.
    editor_engine_tell(&project, "/nowhere/bin/ywmaa");
    expect_to_be_true(text_is(FOLDER "/c/.ywmaa/engine.txt", FOLDER "/engine\n"));
    return true;
}

static u8 commands_are_split(void) {
    char buffer[256];
    const char* parts[EDITOR_COMMAND_PARTS_MAX];
    expect_to_be_true(editor_command_split("my_editor --line {line} \"{file}\" '{project}' a{line}b", "/my games/one", "/my games/one/src/a b.c", 12, buffer, sizeof(buffer), parts));
    static const char* const wanted[] = {"my_editor", "--line", "12", "/my games/one/src/a b.c", "/my games/one", "a12b"};
    for (u32 i = 0; i < 6; ++i) expect_string_to_be(wanted[i], parts[i]);
    expect_to_be_true(!parts[6]);
    expect_to_be_true(editor_command_split("a {line} \"\"", "", "", 0, buffer, sizeof(buffer), parts) && strcmp(parts[1], "1") == 0 && !parts[2][0] && !parts[3]);
    expect_to_be_false(editor_command_split("", "", "", 1, buffer, sizeof(buffer), parts) || editor_command_split("a \"b", "", "", 1, buffer, sizeof(buffer), parts));
    expect_to_be_false(editor_command_split("a {file}", "", "a long name", 1, buffer, 8, parts));
    expect_to_be_false(editor_command_split("a a a a a a a a a a a a a a a a a", "", "", 1, buffer, sizeof(buffer), parts));
    return true;
}

static u8 places_are_found(void) {
    static const struct {
        const char* text;
        const char* path;  // 0: none
        u32 line;
    } lines[] = {
        {"[ERROR]: [build] ./src/my_game.c:8:12: error: use of undeclared identifier 'tru'", "./src/my_game.c", 8},
        {"[build] src/my_game.zig:5:9: error: use of undeclared identifier", "src/my_game.zig", 5},
        {"[build] In file included from src/a.c:3:", "src/a.c", 3},
        {"[build] /home/me/My Games/a/src/b.h:120:1: note: here", "/home/me/My Games/a/src/b.h", 120},
        {"[build] C:/games/a/src/b.c:7:1: warning: hm", "C:/games/a/src/b.c", 7},
        {"[build]     src/a.zig:9:3: 0x12 in update (my_game)", "src/a.zig", 9},
        {"[INFO]:  [build] Done.", 0, 0},
        {"[INFO]: It is 12:30:05, and 3.5:1 is a contrast", 0, 0},
        {"[ERROR]: There is no project at '/home/a/project.yproj'.", 0, 0},
        {"", 0, 0},
    };
    for (u32 i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
        char path[VFS_PATH_MAX];
        u32 line = 0;
        const b8 is_found = editor_text_place_find(lines[i].text, path, &line);
        expect_to_be_true(is_found == (lines[i].path != 0));
        if (!is_found) continue;
        expect_string_to_be(lines[i].path, path);
        expect_to_be_true(line == lines[i].line);
    }
    return true;
}

#ifndef _WIN32
static u8 text_editors_are_started(void) {
    const char* script = FOLDER "/my_editor.sh";
    const char* text = "#!/bin/sh\nsleep 0.05\nprintf '%s|' \"$@\" > \"$0.told\"\n";
    filesystem_create_parent_folders(script);
    if (filesystem_exists(FOLDER "/my_editor.sh.told")) filesystem_remove(FOLDER "/my_editor.sh.told");
    expect_to_be_true(filesystem_write_file(script, text, strlen(text)) && chmod(script, 0755) == 0);
    EDITOR_TEXT_EDITOR settings = {.id = "own"};
    // The other program runs somewhere else, so all paths are full ones.
    char* full = realpath(script, 0);
    snprintf(settings.command, sizeof(settings.command), "\"%s\" \"{file}\" +{line}", full);
    free(full);
    expect_to_be_true(editor_text_editor_open(&settings, FOLDER "/c", FOLDER "/c/build.zig", 7));
    b8 is_told = false;
    for (u32 i = 0; i < 200 && !is_told; ++i) {
        platform_sleep(10);
        is_told = text_has(FOLDER "/my_editor.sh.told", "/c/build.zig|+7|");
    }
    expect_to_be_true(is_told);
    expect_to_be_false(editor_text_editor_open(&settings, FOLDER "/c", FOLDER "/c/nothing.zig", 1));
    snprintf(settings.command, sizeof(settings.command), "no_such_editor_here {file}");
    expect_to_be_false(editor_text_editor_open(&settings, FOLDER "/c", FOLDER "/c/build.zig", 1));
    // Not a program: that is told too, and nothing stays behind.
    expect_to_be_true(platform_process_leave((const char* const[]){FOLDER "/c/build.zig", 0}, 0) != PLATFORM_ERROR_SUCCESS);
    return true;
}
#endif

static u8 code_is_in_the_browser(void) {
    static EDITOR editor;
    memset(&editor, 0, sizeof(editor));
    UI_CONTEXT ui;
    ui_context_create(&(UI_CONFIG){.default_backend = UI_BACKEND_RENDERED}, &ui);
    ui_context_set_current(&ui);
    expect_to_be_true(project_load(FOLDER "/c", &editor.project));
    editor.has_project = true;
    editor_assets_init(&editor);
    panel_asset_browser_init(&editor.asset_browser);
    editor_code_files_open(&editor);
    expect_to_be_true(editor_code_files_refresh(&editor) && !editor_code_files_refresh(&editor));
    expect_to_be_true(!editor.code_files.is_zig && darray_length(editor.code_files.folders) == 1 && darray_length(editor.code_files.files) == 2);
    expect_string_to_be("code://build.zig", editor.code_files.files[0]);
    expect_string_to_be("code://src/new_thing.c", editor.code_files.files[1]);
    expect_string_to_be("Code", editor_assets_name(EDITOR_CODE_ROOT));

    // At the top, a new file goes to src/, where it is compiled.
    static const char* const old[] = {"code://src/new_file.c", "code://src/enemies.c"};
    for (u32 i = 0; i < 2; ++i) if (filesystem_exists(old[i])) filesystem_remove(old[i]);
    panel_asset_browser_folder_open(&editor, EDITOR_CODE_ROOT);
    expect_to_be_true(panel_asset_browser_code_new(&editor, EDITOR_CODE_FILE_C));
    expect_string_to_be("code://src", editor.asset_browser.folder);
    expect_string_to_be("code://src/new_file.c", editor.asset_browser.rename_path);
    expect_string_to_be("new_file.c", editor.asset_browser.rename_text);  // with the ending, which can be changed
    panel_asset_browser_rename_commit(&editor, "enemies.c");
    expect_to_be_true(!filesystem_exists("code://src/new_file.c") && text_has("code://src/enemies.c", "ywmaa.h") && editor_assets_is_selected(&editor, "code://src/enemies.c"));
    expect_to_be_true(text_has(FOLDER "/c/.ywmaa/compile_commands.json", "src/enemies.c"));
    // Not over another file, and it can't become an asset.
    panel_asset_browser_rename_begin(&editor);
    panel_asset_browser_rename_commit(&editor, "new_thing.c");
    expect_to_be_true(text_is("code://src/new_thing.c", "mine") && filesystem_exists("code://src/enemies.c"));
    expect_to_be_false(editor_can_copy(&editor) || editor_can_duplicate(&editor));
    editor_code_remove(&editor, (const char* const[]){"code://src/enemies.c"}, 1, false);
    expect_to_be_true(!filesystem_exists("code://src/enemies.c") && editor_code_files_refresh(&editor) && darray_length(editor.code_files.files) == 2);
    expect_to_be_false(text_has(FOLDER "/c/.ywmaa/compile_commands.json", "src/enemies.c"));

    // The console's lines are as the compiler wrote them, seen from the project's folder.
    char path[VFS_PATH_MAX];
    u32 line;
    expect_to_be_true(editor_console_place(&editor, "[build] ./src/new_thing.c:3:1: error: no", path, &line) && line == 3);
    expect_string_to_be(FOLDER "/c/src/new_thing.c", path);
    expect_to_be_false(editor_console_place(&editor, "[build] src/gone.c:3:1: error: no", path, &line));
    editor_code_files_destroy(&editor);
    panel_asset_browser_destroy(&editor.asset_browser);
    editor_assets_destroy(&editor);
    ui_context_destroy(&ui);
    return true;
}

static u8 files_have_readable_names(void) {
    static const char* const names[][3] = {{"res://materials/walls/hazard.y_material", "hazard", "materials/walls"}, {"engine://models/ball.obj", "ball.obj", "Engine/models"},
        {"res://main.y_scene", "main", ""}, {"engine://x.png", "x.png", "Engine"}, {"res://a.b/two.dots.y_sky", "two.dots", "a.b"}};
    for (u32 i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        char name[VFS_PATH_MAX], folder[VFS_PATH_MAX];
        edit_asset_name(names[i][0], name, folder);
        expect_string_to_be(names[i][1], name);
        expect_string_to_be(names[i][2], folder);
    }
    return true;
}

static u8 new_projects_have_a_folder(void) {
    EDITOR_NEW_PROJECT state = {.name = "Gem Run 2", .folder = "/home/me/games/"};
    char path[VFS_PATH_MAX];
    expect_to_be_true(editor_new_project_path(&state, path));
    expect_string_to_be("/home/me/games/gem_run_2", path);
    state.folder[0] = 0;
    expect_to_be_false(editor_new_project_path(&state, path));
    return true;
}

void editor_code_register_tests(void) {
    test_manager_register_test(names_are_made, "Code: the name of a project becomes one for its library");
    test_manager_register_test(files_have_readable_names, "Assets in lists have their name first");
    test_manager_register_test(new_projects_have_a_folder, "Code: a new project gets a folder of its own");
    test_manager_register_test(projects_get_code, "Code: a project gets its first files, and none is written over");
    test_manager_register_test(engine_is_found, "Code: the project's build.zig is told where the engine is");
    test_manager_register_test(commands_are_split, "Code: the command of a text editor");
    test_manager_register_test(places_are_found, "Code: files and lines in what a compiler prints");
#ifndef _WIN32
    test_manager_register_test(text_editors_are_started, "Code: a text editor is started with the file and the line");
#endif
    test_manager_register_test(code_is_in_the_browser, "Code: files in the Asset Browser are made, renamed and deleted");
}
#endif  // YUI_YWMAA
