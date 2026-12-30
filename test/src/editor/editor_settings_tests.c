#ifdef YUI_YWMAA
#include "editor_settings_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/logger.h>
#include <editor_theme.h>
#include <io/filesystem.h>
#include <math.h>
#include <platform/platform_touch.h>
#include <string.h>

#define FOLDER ".zig-cache/editor_test"

static u8 editor_settings_are_kept(void) {
    const char* path = FOLDER "/editor.cfg";
    if (filesystem_exists(path)) filesystem_remove(path);
    expect_to_be_true(filesystem_create_parent_folders(path));
    EDITOR_SETTINGS settings;
    editor_settings_load(path, &settings);
    expect_to_be_true(settings.idle_rendering && settings.theme == EDITOR_THEME_SYSTEM && !settings.last_project[0]);
    settings = (EDITOR_SETTINGS){.last_project = "/home/a/\xD9\x84\xD8\xB9\xD8\xA8\xD8\xA9 \"1\"/project.yproj", .theme = EDITOR_THEME_LIGHT, .performance = PERFORMANCE_OVERLAY_DETAILED};
    expect_to_be_true(editor_settings_save(path, &settings));
    EDITOR_SETTINGS loaded;
    editor_settings_load(path, &loaded);
    expect_to_be_true(!loaded.idle_rendering && loaded.theme == EDITOR_THEME_LIGHT && loaded.performance == PERFORMANCE_OVERLAY_DETAILED && strcmp(loaded.last_project, settings.last_project) == 0);
    for (u32 theme = 0; theme < EDITOR_THEME_COUNT; ++theme) {
        for (u32 density = 0; density < EDITOR_DENSITY_COUNT; ++density) {
            settings.theme = (E_EDITOR_THEME)theme;
            settings.density = (E_EDITOR_DENSITY)density;
            expect_to_be_true(editor_settings_save(path, &settings));
            editor_settings_load(path, &loaded);
            expect_to_be_true(loaded.theme == settings.theme && loaded.density == settings.density);
        }
    }
    // Broken: the defaults.
    expect_to_be_true(filesystem_write_file(path, "{{{", 3));
    editor_settings_load(path, &loaded);
    expect_to_be_true(loaded.idle_rendering && !loaded.last_project[0] && loaded.density == EDITOR_DENSITY_AUTO);
    return true;
}

static f32 brightness(Color color, Color behind) {
    const f32 weights[3] = {0.2126f, 0.7152f, 0.0722f};
    f32 sum = 0.0f;
    for (u32 i = 0; i < 3; ++i) {
        const f32 value = color.elements[i] * color.a + behind.elements[i] * (1.0f - color.a);
        sum += weights[i] * (value <= 0.04045f ? value / 12.92f : powf((value + 0.055f) / 1.055f, 2.4f));
    }
    return sum;
}

// As in WCAG 2: 4.5 is what text needs, and 3 is enough for large text and icons.
static f32 contrast(Color color, Color behind) {
    const f32 a = brightness(color, behind), b = brightness(behind, behind);
    return a > b ? (a + 0.05f) / (b + 0.05f) : (b + 0.05f) / (a + 0.05f);
}

static u8 editor_themes_can_be_read(void) {
    for (u32 look = 0; look < EDITOR_THEME_COUNT; ++look) {
        for (u32 is_light = 0; is_light < 2; ++is_light) {
            const UI_THEME theme = editor_theme_get((E_EDITOR_THEME)look, is_light, UI_DENSITY_COMPACT);
            const Color backdrop = editor_theme_backdrop((E_EDITOR_THEME)look, is_light);
            const EDITOR_ARRANGEMENT* parts = editor_theme_arrangement_get((E_EDITOR_THEME)look);
            const struct { const char* what; Color color, behind; f32 least; } pairs[] = {
                {"text", theme.text, theme.panel_background, 4.5f}, {"text on the backdrop", theme.text, backdrop, 4.5f}, {"text in fields", theme.text, theme.input, 4.5f},
                {"muted text", theme.text_muted, theme.panel_background, 4.5f}, {"links", theme.accent, theme.panel_background, 4.5f}, {"buttons", theme.button_text, theme.button, 4.5f},
                {"chosen rows", theme.button_text, theme.selected, 4.5f}, {"menus", theme.text, theme.tooltip_bg, 4.5f}, {"checks", theme.checkbox_check, theme.input, 3.0f},
                // Those that a theme can be without.
                {"numbers", theme.text, theme.number, 4.5f}, {"numbers over how far they are", theme.text, theme.number.a > 0.0f ? theme.slider_fill : theme.number, 3.5f}, {"dropdowns", theme.button_text, theme.choice, 4.5f},
                {"items of menus", theme.button_text, theme.item_hot, 4.5f}, {"sections", theme.button_text, theme.section, 4.5f}, {"check marks", theme.checkbox_check, theme.checkbox_on, 3.0f},
                {"text in cards", theme.text, parts->card, 4.5f}, {"text in trees", parts->row_text, parts->tree, 4.5f}, {"chosen rows of trees", theme.button_text, parts->row, 4.5f},
                {"the name in the row of the Inspector", parts->row_name, parts->row_active, 4.5f}, {"tools", theme.button_text, parts->tool, 4.5f}, {"tabs", theme.text_muted, parts->tab_strip, 4.5f},
                {"text in graph nodes", theme.text, theme.graph_node_bg, 4.5f}, {"selected graph node", theme.graph_node_selected, theme.graph_background, 3.0f}};
            for (u32 i = 0; i < sizeof(pairs) / sizeof(pairs[0]); ++i) {
                if (pairs[i].behind.a <= 0.0f) continue;
                const f32 found = contrast(pairs[i].color, pairs[i].behind);
                if (found < pairs[i].least) PRINT_ERROR("Theme %u: %s have a contrast of only %.2f.", look, pairs[i].what, found);
                expect_to_be_true(found >= pairs[i].least);
            }
        }
    }
    return true;
}

static u8 editor_densities_have_their_sizes(void) {
    expect_should_be(UI_DENSITY_COMPACT, editor_density_get(EDITOR_DENSITY_COMPACT));
    expect_should_be(UI_DENSITY_TOUCH, editor_density_get(EDITOR_DENSITY_TOUCH));
    expect_should_be(platform_touch_is_main() ? UI_DENSITY_TOUCH : UI_DENSITY_COMPACT, editor_density_get(EDITOR_DENSITY_AUTO));
    const UI_THEME compact = editor_theme_get(EDITOR_THEME_DARK, false, UI_DENSITY_COMPACT), touch = editor_theme_get(EDITOR_THEME_DARK, false, UI_DENSITY_TOUCH);
    expect_to_be_true(touch.control_height >= 44.0f && touch.icon_button_size >= 44.0f && touch.font_size >= 16.0f);
    expect_to_be_true(compact.control_height < 30.0f && compact.font_size_small >= 11.0f);
    // Each has its own sizes with a mouse. With fingers, all have the same.
    for (u32 look = 0; look < EDITOR_THEME_COUNT; ++look) {
        const UI_THEME large = editor_theme_get((E_EDITOR_THEME)look, false, UI_DENSITY_TOUCH), small = editor_theme_get((E_EDITOR_THEME)look, false, UI_DENSITY_COMPACT);
        expect_to_be_true(large.control_height == touch.control_height && large.icon_button_size == touch.icon_button_size && large.font_size == touch.font_size);
        expect_to_be_true(small.control_height >= 20.0f && small.icon_button_size >= 20.0f && small.font_size_small >= 11.0f);
        expect_to_be_true(editor_theme_arrangement_get((E_EDITOR_THEME)look) != 0);
    }
    expect_float_to_be(20.0f, editor_theme_get(EDITOR_THEME_BLENDER, false, UI_DENSITY_COMPACT).control_height);
    expect_should_be(UI_GRAPH_STYLE_UNREAL, editor_theme_get(EDITOR_THEME_UNREAL, false, UI_DENSITY_COMPACT).graph_style);
    expect_should_be(UI_GRAPH_STYLE_BLENDER, editor_theme_get(EDITOR_THEME_BLENDER, false, UI_DENSITY_COMPACT).graph_style);
    expect_should_be(UI_GRAPH_STYLE_GODOT, editor_theme_get(EDITOR_THEME_GODOT, false, UI_DENSITY_COMPACT).graph_style);
    expect_float_to_be(0.0f, editor_theme_get(EDITOR_THEME_CYBERPUNK, false, UI_DENSITY_COMPACT).corner_radius);
    // The editor's own ones are arranged as Unreal, with lines in trees.
    const E_EDITOR_THEME own[] = {EDITOR_THEME_SYSTEM, EDITOR_THEME_LIGHT, EDITOR_THEME_DARK, EDITOR_THEME_YWMAA, EDITOR_THEME_CYBERPUNK};
    for (u32 i = 0; i < sizeof(own) / sizeof(own[0]); ++i) {
        const EDITOR_ARRANGEMENT* arrangement = editor_theme_arrangement_get(own[i]);
        expect_should_be(INSPECTOR_LAYOUT_TABLE, arrangement->inspector);
        expect_should_be(TREE_LINES_BRANCHES, arrangement->tree_lines);
        expect_float_to_be(24.0f, editor_theme_get(own[i], false, UI_DENSITY_COMPACT).control_height);
    }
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
    test_manager_register_test(editor_themes_can_be_read, "The editor's themes have enough contrast");
    test_manager_register_test(editor_densities_have_their_sizes, "The editor's densities have the sizes for a mouse and for fingers");
    test_manager_register_test(editor_layouts_are_kept, "The editor's layouts are saved with the project");
}
#endif  // YUI_YWMAA
