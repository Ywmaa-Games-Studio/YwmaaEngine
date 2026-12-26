#ifdef YUI_YWMAA
#include "editor_settings_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <editor_settings.h>
#include <io/filesystem.h>
#include <string.h>

#define FOLDER ".zig-cache/editor_test"

static u8 editor_settings_are_kept(void) {
    const char* path = FOLDER "/editor.cfg";
    if (filesystem_exists(path)) filesystem_remove(path);
    expect_to_be_true(filesystem_create_parent_folders(path));
    EDITOR_SETTINGS settings;
    editor_settings_load(path, &settings);
    expect_to_be_true(settings.idle_rendering && settings.theme == EDITOR_THEME_SYSTEM && !settings.last_project[0]);
    settings = (EDITOR_SETTINGS){.last_project = "/home/a/\xD9\x84\xD8\xB9\xD8\xA8\xD8\xA9 \"1\"/project.yproj", .theme = EDITOR_THEME_LIGHT};
    expect_to_be_true(editor_settings_save(path, &settings));
    EDITOR_SETTINGS loaded;
    editor_settings_load(path, &loaded);
    expect_to_be_true(!loaded.idle_rendering && loaded.theme == EDITOR_THEME_LIGHT && strcmp(loaded.last_project, settings.last_project) == 0);
    // Broken: the defaults.
    expect_to_be_true(filesystem_write_file(path, "{{{", 3));
    editor_settings_load(path, &loaded);
    expect_to_be_true(loaded.idle_rendering && !loaded.last_project[0]);
    return true;
}

static u8 editor_layouts_are_kept(void) {
    PROJECT project = {.folder = FOLDER};
    if (filesystem_exists(FOLDER "/.ywmaa/local.cfg")) filesystem_remove(FOLDER "/.ywmaa/local.cfg");
    char layout[EDITOR_LAYOUT_MAX];
    u32 panes = 0;
    expect_to_be_false(editor_layout_load(&project, false, layout, &panes));
    expect_to_be_true(editor_layout_save(&project, false, "3 0\n1 0.5000 0 1 2 0\n", 7));
    // The one inside a game is another.
    expect_to_be_false(editor_layout_load(&project, true, layout, &panes));
    // Nobody wrote how many there were, so it is from before there were more.
    expect_should_be(6, panes);
    expect_to_be_true(editor_layout_save(&project, true, "1 0\n", 9));
    expect_to_be_true(editor_layout_load(&project, false, layout, &panes) && panes == 7 && strcmp(layout, "3 0\n1 0.5000 0 1 2 0\n") == 0);
    expect_to_be_true(editor_layout_load(&project, true, layout, &panes) && panes == 9 && strcmp(layout, "1 0\n") == 0);
    return true;
}

void editor_settings_register_tests(void) {
    test_manager_register_test(editor_settings_are_kept, "The editor's settings are saved and loaded");
    test_manager_register_test(editor_layouts_are_kept, "The editor's layouts are saved with the project");
}
#endif  // YUI_YWMAA
