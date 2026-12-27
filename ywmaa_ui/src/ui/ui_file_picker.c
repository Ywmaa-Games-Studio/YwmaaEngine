#include "ui_file_picker.h"

#include "ui_widgets_internal.h"
#include "io/file_filter.h"

#include <stdio.h>
#include <string.h>

#define PLACES_WIDTH 170.0f
#define PLACES_MIN_WIDTH 520.0f   // of the whole; below it there are no places
#define COLUMNS_MIN_WIDTH 400.0f  // of the table; below it there are only names
#define NAME_MIN_WIDTH 220.0f     // of the names beside other columns, with a density
#define CRUMBS_MAX 4
#define CRUMB_MIN_WIDTH 90.0f
#define SPINNER_DELAY 0.25f       // a folder that is there quickly doesn't flicker
#define TYPED_TIME 1.0f

//START Paths
// The part that has no parent: "/", "C:/" or "//server/share/". 0: not a full path.
static u32 root_length(const char* path) {
    if (((path[0] | 32) >= 'a' && (path[0] | 32) <= 'z') && path[1] == ':') return path[2] == '/' ? 3 : path[2] ? 0 : 2;
    if (path[0] != '/') return 0;
    if (path[1] != '/') return 1;
    u32 length = 2;
    for (u32 parts = 0; path[length]; ++length) {
        if (path[length] == '/' && ++parts == 2) return length + 1;
    }
    return length;
}

static b8 is_windows_path(const char* path) { return path[0] && path[1] == ':'; }

// On the disks of these systems "A" and "a" are the same file.
static b8 names_equal(const char* folder, const char* a, const char* b) {
#ifdef YPLATFORM_APPLE
    const b8 ignores_case = true;
#else
    const b8 ignores_case = is_windows_path(folder);
#endif
    for (; *a && *b; ++a, ++b) {
        if (*a != *b && !(ignores_case && file_filter_lower(*a) == file_filter_lower(*b))) return false;
    }
    return *a == *b;
}

static b8 path_join(char out[FOLDER_PATH_MAX], const char* folder, const char* name) {
    const u32 length = (u32)strlen(folder);
    const b8 has_slash = length && folder[length - 1] == '/';
    return snprintf(out, FOLDER_PATH_MAX, "%s%s%s", folder, has_slash ? "" : "/", name) < FOLDER_PATH_MAX;
}

// False if it has none.
static b8 path_parent(char* path) {
    const u32 root = root_length(path);
    u32 length = (u32)strlen(path);
    if (length <= root) return false;
    while (length > root && path[length - 1] != '/') length--;
    while (length > root && path[length - 1] == '/') length--;
    path[length] = 0;
    return true;
}

// Takes out "//", "." and "..", and a / at the end.
static void path_clean(char* path) {
    const u32 root = root_length(path);
    u32 out = root;
    for (u32 at = root; path[at];) {
        u32 length = 0;
        while (path[at + length] && path[at + length] != '/') length++;
        const char* part = path + at;
        if (length == 2 && part[0] == '.' && part[1] == '.') {
            while (out > root && path[out - 1] != '/') out--;
            if (out > root) out--;
        } else if (length && !(length == 1 && part[0] == '.')) {
            if (out > root) path[out++] = '/';
            memmove(path + out, part, length);
            out += length;
        }
        at += length;
        while (path[at] == '/') at++;
    }
    path[out] = 0;
}

// What the user typed, as a full path. False if it is too long.
static b8 path_resolve(char out[FOLDER_PATH_MAX], const char* folder, const char* typed, const char* home, b8* out_is_folder) {
    char text[FOLDER_PATH_MAX];
    snprintf(text, sizeof(text), "%s", typed);
    if (is_windows_path(folder) || is_windows_path(text)) {
        for (char* c = text; *c; ++c) {
            if (*c == '\\') *c = '/';
        }
    }
    const u32 length = (u32)strlen(text);
    *out_is_folder = !length || text[length - 1] == '/' || strcmp(text, "..") == 0 || strcmp(text, ".") == 0 || (length >= 3 && strcmp(text + length - 3, "/..") == 0);
    if (text[0] == '~' && (text[1] == '/' || !text[1]) && home) {
        *out_is_folder |= !text[1];
        if (!path_join(out, home, text + 1 + (text[1] == '/'))) return false;
    } else if (root_length(text)) {
        snprintf(out, FOLDER_PATH_MAX, "%s", text);
        if (is_windows_path(out) && !out[2]) snprintf(out + 2, 2, "/");
        *out_is_folder |= strlen(out) <= root_length(out);
    } else if (!path_join(out, folder, text)) {
        return false;
    }
    path_clean(out);
    return true;
}
//END Paths

//START Going somewhere
static void folder_enter(UI_FILE_PICKER* picker, const char* folder) {
    if (folder != picker->folder) snprintf(picker->folder, sizeof(picker->folder), "%s", folder);
    picker->search[0] = picker->typed[0] = 0;
    picker->cursor = picker->anchor = 0;
    picker->has_wanted = picker->asks_replace = picker->edits_path = picker->names_folder = false;
    picker->problem = UI_FILE_PROBLEM_NONE;
    picker->loading_time = 0.0f;
}

void ui_file_picker_go(UI_FILE_PICKER* picker, const char* folder) {
    if (picker->history_count && strcmp(picker->history[picker->history_at], folder) == 0) {
        folder_enter(picker, folder);
        return;
    }
    char copy[FOLDER_PATH_MAX];  // it may be a part of the picker
    snprintf(copy, sizeof(copy), "%s", folder);
    if (picker->history_count) picker->history_at++;
    if (picker->history_at == UI_FILE_PICKER_HISTORY) {
        memmove(picker->history[0], picker->history[1], sizeof(picker->history) - sizeof(picker->history[0]));
        picker->history_at--;
    }
    picker->history_count = picker->history_at + 1;
    memcpy(picker->history[picker->history_at], copy, sizeof(copy));
    folder_enter(picker, copy);
}

static void history_step(UI_FILE_PICKER* picker, i32 step) {
    picker->history_at = (u32)((i32)picker->history_at + step);
    folder_enter(picker, picker->history[picker->history_at]);
    picker->moves_cursor = true;
}

static void go_up(UI_FILE_PICKER* picker) {
    char parent[FOLDER_PATH_MAX];
    memcpy(parent, picker->folder, sizeof(parent));
    if (!path_parent(parent)) return;
    ui_file_picker_go(picker, parent);
    picker->moves_cursor = true;
}

static const char* home_get(const UI_FILE_SOURCE* source) {
    FOLDER_RESULT places;
    source->places_get(source->view, &places);
    for (u32 i = 0; i < places.count; ++i) {
        if (places.entries[i]->kind == FOLDER_ENTRY_HOME) return places.entries[i]->name;
    }
    return 0;
}

// Goes to the folder of what was typed. wanted_decide goes on once it has been read.
static void typed_take(UI_FILE_PICKER* picker, const UI_FILE_SOURCE* source, const char* typed, b8 from_path) {
    char path[FOLDER_PATH_MAX];
    b8 is_folder;
    if (!path_resolve(path, picker->folder, typed, home_get(source), &is_folder)) {
        picker->problem = UI_FILE_PROBLEM_TOO_LONG;
        return;
    }
    if (is_folder) {
        ui_file_picker_go(picker, path);
        picker->moves_cursor = true;
        return;
    }
    char name[FOLDER_PATH_MAX];
    snprintf(name, sizeof(name), "%s", strrchr(path, '/') + 1);
    path_parent(path);
    if (strcmp(path, picker->folder) != 0) ui_file_picker_go(picker, path);
    picker->edits_path = false;
    picker->problem = UI_FILE_PROBLEM_NONE;
    picker->has_wanted = true;
    picker->wanted_from_path = from_path;
    memcpy(picker->wanted, name, sizeof(name));
}

static const FOLDER_ENTRY* entry_find(const UI_FILE_PICKER* picker, const FOLDER_RESULT* result, const char* name) {
    for (u32 i = 0; i < result->count; ++i) {
        if (names_equal(picker->folder, result->entries[i]->name, name)) return result->entries[i];
    }
    return 0;
}

static const char* patterns_get(const UI_FILE_PICKER* picker, const UI_FILE_PICKER_CONFIG* config) {
    return config->filter_count ? config->filters[picker->filter].patterns : 0;
}

// "picture" becomes "picture.png" with the filter "*.png;*.jpg".
static void extension_add(const UI_FILE_PICKER* picker, const UI_FILE_PICKER_CONFIG* config, char* name) {
    const char* patterns = patterns_get(picker, config);
    if (!patterns || file_filter_matches(patterns, name) || patterns[0] != '*' || patterns[1] != '.') return;
    const u32 length = (u32)strcspn(patterns + 1, ";*");
    if (length < 2 || patterns[1 + length] == '*' || strlen(name) + length >= FOLDER_PATH_MAX) return;
    snprintf(name + strlen(name), length + 1, "%s", patterns + 1);
}

static E_UI_FILE_PICKER wanted_decide(UI_FILE_PICKER* picker, const UI_FILE_PICKER_CONFIG* config, const UI_FILE_SOURCE* source) {
    FOLDER_RESULT all;
    source->get(source->view, &(FOLDER_QUERY){.folder = picker->folder, .sort = (E_FOLDER_SORT)picker->table.sort_column, .is_descending = picker->table.is_descending,
                                              .shows_hidden = true, .refresh = picker->refresh}, &all);
    if (all.state == FOLDER_LOADING) return UI_FILE_PICKER_NONE;
    picker->has_wanted = false;
    if (all.state == FOLDER_FAILED) return UI_FILE_PICKER_NONE;  // the list says so
    const FOLDER_ENTRY* found = entry_find(picker, &all, picker->wanted);
    if (found && found->kind != FOLDER_ENTRY_FILE) {
        char path[FOLDER_PATH_MAX];
        if (path_join(path, picker->folder, found->name)) ui_file_picker_go(picker, path);
        else picker->problem = UI_FILE_PROBLEM_TOO_LONG;
        if (config->kind == UI_FILE_PICKER_SAVE && !picker->wanted_from_path) picker->name[0] = 0;
        else picker->moves_cursor = true;
        return UI_FILE_PICKER_NONE;
    }
    if (config->kind == UI_FILE_PICKER_SAVE) {
        if (!found) extension_add(picker, config, picker->wanted);
        memcpy(picker->name, picker->wanted, sizeof(picker->name));
        if (picker->wanted_from_path) return UI_FILE_PICKER_NONE;  // only filled in
        found = entry_find(picker, &all, picker->wanted);
    } else if (!found || config->kind == UI_FILE_PICKER_FOLDER) {
        picker->problem = UI_FILE_PROBLEM_MISSING;
        return UI_FILE_PICKER_NONE;
    }
    if (!path_join(picker->chosen, picker->folder, found ? found->name : picker->wanted)) {
        picker->problem = UI_FILE_PROBLEM_TOO_LONG;
        return UI_FILE_PICKER_NONE;
    }
    if (config->kind == UI_FILE_PICKER_SAVE && found) {
        picker->asks_replace = true;
        return UI_FILE_PICKER_NONE;
    }
    return UI_FILE_PICKER_CHOSEN;
}
//END Going somewhere

//START Marked entries
static void marks_clear(const UI_FILE_PICKER* picker) {
    for (u32 i = 0; i < picker->entry_count; ++i) picker->entries[i]->is_selected = false;
}

static void marks_set(const UI_FILE_PICKER* picker, u32 from, u32 to) {
    if (from > to) {
        const u32 other = from;
        from = to;
        to = other;
    }
    for (u32 i = from; i <= to && i < picker->entry_count; ++i) picker->entries[i]->is_selected = true;
}

// By a click or a key, with Shift or Ctrl.
static void row_mark(UI_FILE_PICKER* picker, const UI_FILE_PICKER_CONFIG* config, u32 row, u32 modifiers) {
    if (row >= picker->entry_count) return;
    FOLDER_ENTRY* entry = picker->entries[row];
    const b8 is_range = config->is_multiple && (modifiers & UI_MODIFIER_SHIFT), is_toggle = config->is_multiple && (modifiers & UI_MODIFIER_SHORTCUT);
    picker->cursor = row;
    picker->problem = UI_FILE_PROBLEM_NONE;
    picker->asks_replace = false;
    if (is_toggle) {
        entry->is_selected = !entry->is_selected;
        picker->anchor = row;
        return;
    }
    marks_clear(picker);
    marks_set(picker, is_range ? picker->anchor : row, row);
    if (!is_range) picker->anchor = row;
    if (config->kind == UI_FILE_PICKER_SAVE && entry->kind == FOLDER_ENTRY_FILE) snprintf(picker->name, sizeof(picker->name), "%s", entry->name);
}

// Files, or folders where those are chosen.
static u32 marks_count(const UI_FILE_PICKER* picker, b8 of_folders, u32* out_first) {
    u32 count = 0;
    for (u32 i = 0; i < picker->entry_count; ++i) {
        const FOLDER_ENTRY* entry = picker->entries[i];
        if (!entry->is_selected || (entry->kind != FOLDER_ENTRY_FILE) != of_folders) continue;
        if (!count++) *out_first = i;
    }
    return count;
}

static void entry_enter(UI_FILE_PICKER* picker, const FOLDER_ENTRY* entry) {
    char path[FOLDER_PATH_MAX];
    if (!path_join(path, picker->folder, entry->name)) {
        picker->problem = UI_FILE_PROBLEM_TOO_LONG;
        return;
    }
    ui_file_picker_go(picker, path);
    picker->moves_cursor = true;
}

// The button at the end, or Enter.
static E_UI_FILE_PICKER accept(UI_FILE_PICKER* picker, const UI_FILE_PICKER_CONFIG* config, const UI_FILE_SOURCE* source) {
    u32 first = 0;
    if (config->kind == UI_FILE_PICKER_SAVE) {
        if (picker->name[0]) typed_take(picker, source, picker->name, false);
        return UI_FILE_PICKER_NONE;
    }
    if (config->kind == UI_FILE_PICKER_FOLDER) {
        picker->chosen[0] = 0;
        if (marks_count(picker, true, &first)) return path_join(picker->chosen, picker->folder, picker->entries[first]->name) ? UI_FILE_PICKER_CHOSEN : UI_FILE_PICKER_NONE;
        memcpy(picker->chosen, picker->folder, sizeof(picker->chosen));
        return UI_FILE_PICKER_CHOSEN;
    }
    picker->chosen[0] = 0;
    if (marks_count(picker, false, &first)) return UI_FILE_PICKER_CHOSEN;
    if (marks_count(picker, true, &first)) entry_enter(picker, picker->entries[first]);
    return UI_FILE_PICKER_NONE;
}

u64 ui_file_picker_paths(const UI_FILE_PICKER* picker, char* out, u64 capacity, u32* out_count) {
    u64 size = 0;
    u32 count = 0;
    for (u32 i = 0; i < (picker->chosen[0] ? 1u : picker->entry_count); ++i) {
        char path[FOLDER_PATH_MAX];
        const char* from = picker->chosen;
        if (!from[0]) {
            const FOLDER_ENTRY* entry = picker->entries[i];
            if (!entry->is_selected || entry->kind != FOLDER_ENTRY_FILE || !path_join(path, picker->folder, entry->name)) continue;
            from = path;
        }
        const u64 length = strlen(from) + 1;
        if (out && size + length <= capacity) {
            memcpy(out + size, from, length);
            count++;
        } else if (!out) {
            count++;
        }
        size += length;
    }
    if (out_count) *out_count = count;
    return size;
}
//END Marked entries

//START Parts
// A small button with an icon that also keys and screen readers reach.
static b8 tool_button(const char* key, const char* icon, const char* letter, const char* name, b8 is_enabled) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* box = ui_box_make(key, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE | (is_enabled ? 0 : UI_BOX_FLAG_DISABLED));
    box->role = UI_ROLE_BUTTON;
    ui_control_height_set(box);
    ui_icon_button_size_set(box, 7.0f, 5.0f, theme->font_size * 1.05f);
    box->style.background = is_enabled ? ui_quiet_background(box) : (Color){0};
    box->style.corner_radius = theme->corner_radius;
    box->style.text_color = is_enabled ? theme->text : ui_color_fade(theme->text_muted, 0.4f);
    ui_box_text_set(box, ui_icon(icon, letter));
    ui_tooltip(name);
    ui_accessible_name(name);
    return is_enabled && ui_box_signal(box).clicked;
}

// The one that Enter stands for.
static b8 accept_button(const char* key, const char* label, b8 is_enabled) {
    const UI_THEME* theme = ui_theme_get();
    const b8 is_clicked = ui_button_key(key, label);
    UI_BOX* box = ui_last_box();
    if (!is_enabled) {
        box->flags |= UI_BOX_FLAG_DISABLED;
        ui_box_opacity_set(box, 0.45f);
        return false;
    }
    box->style.background = ui_color_lerp(ui_color_lerp(theme->accent, theme->accent_hot, box->hot_t), theme->accent_active, box->active_t);
    box->style.text_color = (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}};
    return is_clicked;
}

// Next to its icon, also when it is written in the other direction than the UI.
static void name_fit(UI_BOX* text, f32 room) {
    if (!text) return;
    text->size[UI_AXIS_X] = UI_FIT();
    text->size[UI_AXIS_X].max = room > 20.0f ? room : 20.0f;
    text->style.text_max_lines = 1;
}

static const char* place_name(const FOLDER_ENTRY* place) {
    switch (place->kind) {
        case FOLDER_ENTRY_HOME: return ui_word("ui.home", "Home");
        case FOLDER_ENTRY_DESKTOP: return ui_word("ui.desktop", "Desktop");
        case FOLDER_ENTRY_DOCUMENTS: return ui_word("ui.documents", "Documents");
        case FOLDER_ENTRY_DOWNLOADS: return ui_word("ui.downloads", "Downloads");
        case FOLDER_ENTRY_PICTURES: return ui_word("ui.pictures", "Pictures");
        case FOLDER_ENTRY_MUSIC: return ui_word("ui.music", "Music");
        case FOLDER_ENTRY_VIDEOS: return ui_word("ui.videos", "Videos");
        default: break;
    }
    if (strcmp(place->name, "/") == 0) return ui_word("ui.computer", "Computer");
    const char* last = strrchr(place->name, '/');
    return last && last[1] ? last + 1 : place->name;
}

static const char* place_icon(u8 kind) {
    switch (kind) {
        case FOLDER_ENTRY_HOME: return UI_ICON_HOUSE;
        case FOLDER_ENTRY_DESKTOP: return UI_ICON_MONITOR;
        case FOLDER_ENTRY_DOCUMENTS: return UI_ICON_FILE_TEXT;
        case FOLDER_ENTRY_DOWNLOADS: return UI_ICON_DOWNLOAD;
        case FOLDER_ENTRY_PICTURES: return UI_ICON_IMAGE;
        case FOLDER_ENTRY_MUSIC: return UI_ICON_MUSIC;
        case FOLDER_ENTRY_VIDEOS: return UI_ICON_FILM;
        case FOLDER_ENTRY_DRIVE: return UI_ICON_HARD_DRIVE;
        default: return UI_ICON_FOLDER;
    }
}

static const char* file_icon(const char* name) {
    if (file_filter_matches("*.png;*.jpg;*.jpeg;*.gif;*.bmp;*.webp;*.svg;*.tga;*.ktx2;*.hdr;*.exr;*.ico", name)) return UI_ICON_IMAGE;
    if (file_filter_matches("*.mp3;*.ogg;*.wav;*.flac;*.opus;*.m4a", name)) return UI_ICON_MUSIC;
    if (file_filter_matches("*.mp4;*.mkv;*.webm;*.avi;*.mov", name)) return UI_ICON_FILM;
    if (file_filter_matches("*.txt;*.md;*.pdf;*.doc;*.docx;*.odt;*.rtf;*.log", name)) return UI_ICON_FILE_TEXT;
    return UI_ICON_FILE;
}

static void size_text(u64 size, char out[32]) {
    if (size < 1000) {
        snprintf(out, 32, "%u %s", (u32)size, ui_word("ui.bytes", "B"));
        return;
    }
    const char* units[] = {ui_word("ui.kilobytes", "KB"), ui_word("ui.megabytes", "MB"), ui_word("ui.gigabytes", "GB"), ui_word("ui.terabytes", "TB")};
    f64 value = (f64)size / 1000.0;
    u32 unit = 0;
    for (; value >= 999.5 && unit < 3; ++unit) value /= 1000.0;
    snprintf(out, 32, value < 9.95 ? "%.1f %.16s" : "%.0f %.16s", value, units[unit]);
}
//END Parts

//START Above the list
static void crumbs_build(UI_FILE_PICKER* picker) {
    const UI_THEME* theme = ui_theme_get();
    const u32 root = root_length(picker->folder), length = (u32)strlen(picker->folder);
    // Where each part ends, the root first.
    u32 ends[CRUMBS_MAX + 1], count = 0;
    u32 parts = 0;
    // In a narrow place rather a few that can be read.
    const UI_BOX* before = ui_box_from_id(ui_id_from_label("##crumbs"));
    const f32 crumb_width = ui_theme_has_density(theme) ? theme->font_size * 5.0f + theme->control_padding.x * 3.0f : CRUMB_MIN_WIDTH;
    const u32 fitting = before && before->rect.w > 0.0f ? (u32)(before->rect.w / crumb_width) : CRUMBS_MAX;
    const u32 shown_max = fitting < 1 ? 1 : fitting > CRUMBS_MAX ? CRUMBS_MAX : fitting;
    ends[count++] = root < length ? root : length;
    for (u32 i = root; i < length; ++i) {
        if (picker->folder[i + 1] && picker->folder[i + 1] != '/') continue;
        parts++;
        if (count == shown_max + 1) {
            for (u32 k = 2; k < count; ++k) ends[k - 1] = ends[k];
            count--;
        }
        ends[count++] = i + 1;
        if (picker->folder[i + 1] == '/') i++;
    }

    UI_BOX* row = ui_box_begin("##crumbs", UI_BOX_FLAG_CLIP);
    row->layout.axis = UI_AXIS_X;
    row->layout.cross_align = UI_ALIGN_CENTER;
    row->layout.direction = UI_DIRECTION_LTR;  // paths are, in every language
    row->layout.padding = UI_EDGES_ALL(2.0f);
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->style.background = theme->input;
    row->style.border_color = theme->input_border;
    row->style.border_width = theme->border_width;
    row->style.corner_radius = theme->corner_radius;
    const UI_EDGES padding = ui_control_padding(theme, 6.0f, 3.0f);
    const f32 room = row->rect.w > 0.0f ? (row->rect.w - 40.0f) / (f32)(count > 1 ? count - 1 : 1) - padding.left * 2.0f - 4.0f : 0.0f;  // for each name
    char target[FOLDER_PATH_MAX] = {0};
    for (u32 i = 0; i < count; ++i) {
        u32 start = i ? ends[i] : 0;
        while (i && start > root && picker->folder[start - 1] != '/') start--;
        const b8 is_unix_root = i == 0 && root == 1;
        u32 text_length = ends[i] - start;
        if (i == 0 && text_length > 1 && picker->folder[ends[i] - 1] == '/') text_length--;  // C:
        ui_push_id_u64(i);
        if (i) ui_part_text(i == 1 && parts > shown_max ? "\xE2\x80\xA6" : "/", i == 1 && parts > shown_max ? 3 : 1, theme->text_muted, theme->font_size);
        UI_BOX* crumb = ui_box_make("##crumb", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
        crumb->role = UI_ROLE_BUTTON;
        ui_control_height_set(crumb);
        crumb->layout.padding = padding;
        crumb->style.background = ui_quiet_background(crumb);
        crumb->style.corner_radius = theme->corner_radius * 0.6f;
        crumb->style.text_color = i + 1 == count ? theme->text : theme->text_muted;
        crumb->style.font_size = theme->font_size;
        crumb->style.text_max_lines = 1;
        if (room > 0.0f) crumb->size[UI_AXIS_X].max = room > 40.0f ? room : 40.0f;
        if (is_unix_root) ui_box_text_set(crumb, ui_icon(UI_ICON_HARD_DRIVE, "/"));
        else ui_box_text_set_n(crumb, picker->folder + start, text_length);
        if (is_unix_root) ui_accessible_name("/");
        if (ui_box_signal(crumb).clicked) {
            memcpy(target, picker->folder, ends[i]);
            target[ends[i]] = 0;
        }
        ui_pop_id();
    }
    ui_box_end();
    if (target[0]) {
        ui_file_picker_go(picker, target);
        picker->moves_cursor = true;
    }
}

// Text fields start with the caret before the text otherwise.
static void field_focus(const char* key, u32 from, u32 to) {
    UI_CONTEXT* context = ui_context_get_current();
    ui_focus_move(ui_id_from_label(key));
    context->focus_edit.anchor = from;
    context->focus_edit.cursor = to;
}

// Asked before the field is built, because it gives the keyboard back.
static b8 field_escaped(const char* key) {
    return ui_box_key_pressed(ui_box_from_id(ui_id_from_label(key)), UI_KEY_ESCAPE);
}

static void path_edit_begin(UI_FILE_PICKER* picker, const char* text) {
    picker->edits_path = true;
    if (text != picker->path) snprintf(picker->path, sizeof(picker->path), "%s", text);
    field_focus("##path", (u32)strlen(picker->path), (u32)strlen(picker->path));
}

static void path_row_build(UI_FILE_PICKER* picker, const UI_FILE_SOURCE* source, b8 opens_edit) {
    UI_BOX* row = ui_row_begin("##path_row");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.cross_align = UI_ALIGN_CENTER;
    row->layout.gap = 2.0f;
    const b8 is_rtl = ui_box_is_rtl(row);
    char parent[FOLDER_PATH_MAX];
    memcpy(parent, picker->folder, sizeof(parent));
    if (tool_button("##back", is_rtl ? UI_ICON_ARROW_RIGHT : UI_ICON_ARROW_LEFT, "<", ui_word("ui.back", "Back"), picker->history_at > 0)) history_step(picker, -1);
    if (tool_button("##forward", is_rtl ? UI_ICON_ARROW_LEFT : UI_ICON_ARROW_RIGHT, ">", ui_word("ui.forward", "Forward"), picker->history_at + 1 < picker->history_count)) history_step(picker, 1);
    if (tool_button("##up", UI_ICON_ARROW_UP, "^", ui_word("ui.folder_up", "The folder around it"), path_parent(parent))) go_up(picker);
    if (tool_button("##refresh", UI_ICON_REFRESH_CW, "r", ui_word("ui.refresh", "Refresh"), true)) picker->refresh++;
    if (opens_edit) path_edit_begin(picker, picker->path);
    if (picker->edits_path) {
        const b8 is_escaped = field_escaped("##path");
        const u32 typed = ui_text_input("##path", picker->path, sizeof(picker->path));
        ui_last_box()->layout.direction = UI_DIRECTION_LTR;
        ui_accessible_name(ui_word("ui.path", "Path"));
        if (typed & UI_TEXT_INPUT_SUBMITTED) typed_take(picker, source, picker->path, true);
        else if (is_escaped) picker->edits_path = false;
    } else {
        crumbs_build(picker);
    }
    if (tool_button("##edit", picker->edits_path ? UI_ICON_X : UI_ICON_PENCIL, picker->edits_path ? "x" : "...", ui_word("ui.path_type", "Type a path"), true)) {
        if (picker->edits_path) picker->edits_path = false;
        else path_edit_begin(picker, picker->folder);
    }
    ui_row_end();
}

static void folder_create_begin(UI_FILE_PICKER* picker, const UI_FILE_SOURCE* source) {
    // A \ separates folders only on Windows, where a name can't have one.
    if (!picker->new_name[0] || strpbrk(picker->new_name, is_windows_path(picker->folder) ? "/\\" : "/")) {
        if (picker->new_name[0]) picker->problem = UI_FILE_PROBLEM_CREATE;
        return;
    }
    if (!path_join(picker->new_path, picker->folder, picker->new_name)) {
        picker->problem = UI_FILE_PROBLEM_TOO_LONG;
        return;
    }
    picker->problem = UI_FILE_PROBLEM_NONE;
    picker->creates_folder = true;
    source->folder_create(source->view, picker->new_path);
}

static void search_row_build(UI_FILE_PICKER* picker, const UI_FILE_PICKER_CONFIG* config, const UI_FILE_SOURCE* source) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* row = ui_row_begin("##search_row");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.cross_align = UI_ALIGN_CENTER;
    row->layout.gap = theme->gap * 0.5f;
    ui_part_icon(UI_ICON_SEARCH, "?", theme->text_muted, ui_size_or(theme->icon_size, theme->font_size));
    const u32 typed = ui_text_input("##search", picker->search, sizeof(picker->search));
    ui_accessible_name(ui_word("ui.search", "Search"));
    if (typed & UI_TEXT_INPUT_CHANGED) picker->cursor = picker->anchor = 0;
    if (typed & UI_TEXT_INPUT_SUBMITTED) picker->moves_cursor = true;
    if (tool_button("##new_folder", UI_ICON_FOLDER_PLUS, "+", ui_word("ui.new_folder", "New folder"), !picker->creates_folder)) {
        picker->names_folder = !picker->names_folder;
        picker->problem = UI_FILE_PROBLEM_NONE;
    }
    if (tool_button("##hidden", picker->shows_hidden ? UI_ICON_EYE : UI_ICON_EYE_OFF, "h", ui_word("ui.hidden_files", "Hidden files"), true)) picker->shows_hidden = !picker->shows_hidden;
    ui_last_box()->aria_state = UI_ARIA_CAN_SELECT | (picker->shows_hidden ? UI_ARIA_SELECTED : 0);
    ui_row_end();
    (void)config;

    if (picker->creates_folder && source->create_state(source->view) != FOLDER_LOADING) {
        picker->creates_folder = false;
        if (source->create_state(source->view) == FOLDER_READY) {
            picker->refresh++;
            ui_file_picker_go(picker, picker->new_path);
        } else {
            picker->problem = UI_FILE_PROBLEM_CREATE;
        }
    }
    if (picker->creates_folder) ui_redraw_after(0.02f);
    if (!picker->names_folder) return;
    row = ui_row_begin("##new_row");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.cross_align = UI_ALIGN_CENTER;
    ui_label(ui_word("ui.new_folder", "New folder"));
    const UI_ID field = ui_id_from_label("##new_name");
    if (!ui_box_from_id(field)) {
        picker->new_name[0] = 0;
        ui_focus_move(field);
    }
    const b8 is_left = field_escaped("##new_name");
    const u32 named = ui_text_input("##new_name", picker->new_name, sizeof(picker->new_name));
    if (ui_button_key("##create", ui_word("ui.create", "Create")) || (named & UI_TEXT_INPUT_SUBMITTED)) folder_create_begin(picker, source);
    if (tool_button("##no_folder", UI_ICON_X, "x", ui_word("ui.cancel", "Cancel"), true) || is_left) {
        picker->names_folder = false;
        picker->problem = UI_FILE_PROBLEM_NONE;
    }
    ui_row_end();
}
//END Above the list

//START The list
static void places_build(UI_FILE_PICKER* picker, const UI_FILE_SOURCE* source) {
    const UI_THEME* theme = ui_theme_get();
    FOLDER_RESULT places;
    source->places_get(source->view, &places);
    if (places.state == FOLDER_LOADING) ui_redraw_after(0.02f);
    UI_BOX* list = ui_scroll_begin("##places", 0.0f);
    list->aria = UI_ARIA_LIST_BOX;
    list->size[UI_AXIS_X] = UI_FIXED(PLACES_WIDTH);
    list->layout.gap = 1.0f;
    const FOLDER_ENTRY* chosen = 0;
    for (u32 i = 0; i < places.count; ++i) {
        const FOLDER_ENTRY* place = places.entries[i];
        const b8 is_here = strcmp(place->name, picker->folder) == 0;
        const char* name = place_name(place);
        ui_push_id_u64(i);
        UI_BOX* row = ui_box_begin("##place", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
        row->role = UI_ROLE_BUTTON;
        row->aria = UI_ARIA_OPTION;
        row->aria_state = UI_ARIA_CAN_SELECT | (is_here ? UI_ARIA_SELECTED : 0);
        ui_control_height_set(row);
        row->layout.axis = UI_AXIS_X;
        row->layout.cross_align = UI_ALIGN_CENTER;
        row->layout.gap = ui_size_or(theme->gap_small, 8.0f);
        row->layout.padding = ui_icon_row_padding(theme, 8.0f, 5.0f);
        const f32 icon_size = ui_size_or(theme->icon_size, theme->font_size);
        row->size[UI_AXIS_X] = UI_GROW(1);
        row->style.background = is_here ? ui_selected_background() : ui_quiet_background(row);
        row->style.corner_radius = theme->corner_radius * 0.6f;
        ui_part_icon(place_icon(place->kind), "-", theme->text_muted, icon_size);
        name_fit(ui_part_text(name, (u32)strlen(name), theme->text, ui_text_normal(theme, 0.95f)), PLACES_WIDTH - icon_size - row->layout.gap - row->layout.padding.left * 2.0f - 16.0f);
        ui_box_end();
        if (ui_box_signal(row).clicked) chosen = place;
        ui_pop_id();
    }
    ui_scroll_end();
    if (chosen) {
        ui_file_picker_go(picker, chosen->name);
        picker->moves_cursor = true;
    }
}

static b8 starts_with(const char* name, const char* start) {
    for (; *start; ++start, ++name) {
        if (file_filter_lower(*name) != file_filter_lower(*start)) return false;
    }
    return true;
}

// At the end of a text with this much room.
static void codepoint_add(char* text, u32 size, u32 codepoint) {
    const u32 length = (u32)strlen(text);
    if (codepoint < 32 || codepoint == 127 || length + 5 > size) return;
    char* out = text + length;
    if (codepoint < 0x80) {
        *out++ = (char)codepoint;
    } else if (codepoint < 0x800) {
        *out++ = (char)(0xC0 | codepoint >> 6);
        *out++ = (char)(0x80 | (codepoint & 63));
    } else if (codepoint < 0x10000) {
        *out++ = (char)(0xE0 | codepoint >> 12);
        *out++ = (char)(0x80 | (codepoint >> 6 & 63));
        *out++ = (char)(0x80 | (codepoint & 63));
    } else {
        *out++ = (char)(0xF0 | codepoint >> 18);
        *out++ = (char)(0x80 | (codepoint >> 12 & 63));
        *out++ = (char)(0x80 | (codepoint >> 6 & 63));
        *out++ = (char)(0x80 | (codepoint & 63));
    }
    *out = 0;
}

// Letters go to the next row that starts with them. True for one that starts a path.
static b8 letter_take(UI_FILE_PICKER* picker, u32 codepoint) {
    const u32 length = (u32)strlen(picker->typed);
    if (!length && (codepoint == '/' || codepoint == '~')) return true;
    if (length == 1 && codepoint == ':' && is_windows_path(picker->folder)) return true;  // C:
    if (!length && codepoint == ' ') return false;
    codepoint_add(picker->typed, sizeof(picker->typed), codepoint);
    picker->typed_age = 0.0f;
    for (u32 i = 0; i < picker->entry_count; ++i) {
        // A first letter goes on from here, more of them may stay.
        const u32 row = (picker->cursor + i + (length ? 0 : 1)) % picker->entry_count;
        if (!starts_with(picker->entries[row]->name, picker->typed)) continue;
        picker->cursor = row;
        picker->moves_cursor = true;
        break;
    }
    return false;
}

// Keys while the list has the focus. Enter and Space come as clicks.
static void list_keys(UI_FILE_PICKER* picker, const UI_FILE_PICKER_CONFIG* config, u32 rows_shown) {
    u32 count;
    const UI_KEY_EVENT* events = ui_key_events_get(&count);
    const u32 last = picker->entry_count ? picker->entry_count - 1 : 0;
    for (u32 i = 0; i < count; ++i) {
        const UI_KEY_EVENT* event = &events[i];
        if (event->type == UI_KEY_EVENT_CHAR) {
            const u32 before = picker->cursor;
            if (letter_take(picker, event->codepoint)) {
                // The path field is above the list, so it shows in the next frame. The rest of this frame goes with it.
                snprintf(picker->path, sizeof(picker->path), "%s", picker->typed);
                picker->typed[0] = 0;
                for (; i < count; ++i) {
                    if (events[i].type == UI_KEY_EVENT_CHAR) codepoint_add(picker->path, sizeof(picker->path), events[i].codepoint);
                }
                picker->starts_path = true;
                ui_redraw_after(0.0f);
                return;
            }
            if (picker->cursor != before) row_mark(picker, config, picker->cursor, 0);
            continue;
        }
        if (event->type != UI_KEY_EVENT_KEY) continue;
        u32 to = picker->cursor;
        switch (event->key) {
            case UI_KEY_UP: to = to ? to - 1 : 0; break;
            case UI_KEY_DOWN: to = to < last ? to + 1 : last; break;
            case UI_KEY_PAGE_UP: to = to > rows_shown ? to - rows_shown : 0; break;
            case UI_KEY_PAGE_DOWN: to = to + rows_shown < last ? to + rows_shown : last; break;
            case UI_KEY_HOME: to = 0; break;
            case UI_KEY_END: to = last; break;
            case UI_KEY_BACKSPACE: go_up(picker); return;
            case UI_KEY_A:
                if (config->is_multiple && (event->modifiers & UI_MODIFIER_SHORTCUT)) {
                    for (u32 k = 0; k < picker->entry_count; ++k) picker->entries[k]->is_selected = picker->entries[k]->kind == FOLDER_ENTRY_FILE;
                }
                continue;
            default: continue;
        }
        if (!picker->entry_count) continue;
        row_mark(picker, config, to, event->modifiers & UI_MODIFIER_SHIFT);
        picker->moves_cursor = true;
    }
}

static E_UI_FILE_PICKER row_build(UI_FILE_PICKER* picker, const UI_FILE_PICKER_CONFIG* config, const UI_FILE_SOURCE* source, u32 index, u32 column_count) {
    const UI_THEME* theme = ui_theme_get();
    FOLDER_ENTRY* entry = picker->entries[index];
    const b8 is_folder = entry->kind != FOLDER_ENTRY_FILE;
    const UI_SIGNAL signal = ui_table_row_begin(index, entry->is_selected);
    UI_BOX* row = ui_box_parent();
    row->aria_label = entry->name;
    const b8 is_enter = signal.activated && ui_box_key_pressed(row, UI_KEY_ENTER);
    if (ui_focus_get() == row->id) {
        picker->row_id = row->id;
        if (!picker->moves_cursor) picker->cursor = index;  // a gamepad moves the focus by itself
    }
    if (picker->moves_cursor && picker->cursor == index) {
        ui_focus_move(row->id);
        ui_scroll_into_view(row->id);
        picker->row_id = row->id;
        picker->moves_cursor = false;
    }

    ui_table_cell_begin();
    if (config->is_multiple && !is_folder) {
        ui_checkbox_key("##mark", "", &entry->is_selected);
        UI_BOX* box = ui_last_box();
        box->flags &= ~(u32)UI_BOX_FLAG_FOCUSABLE;  // the row does the same with Space
        box->size[UI_AXIS_X] = UI_FIT();
        ui_accessible_name(entry->name);
    }
    ui_part_icon(is_folder ? UI_ICON_FOLDER : file_icon(entry->name), is_folder ? "/" : "-", is_folder ? theme->accent : theme->text_muted, ui_size_or(theme->icon_size, theme->font_size));
    UI_BOX* text = ui_part_text(entry->name, (u32)strlen(entry->name), entry->is_hidden ? theme->text_muted : theme->text, ui_text_normal(theme, 0.95f));
    const b8 has_mark = config->is_multiple && !is_folder;
    f32 used = 28.0f + theme->font_size * (has_mark ? 3.2f : 1.4f);
    if (ui_theme_has_density(theme)) used = theme->control_padding.x * 2.0f + (theme->icon_size + theme->gap_small) * (has_mark ? 2.0f : 1.0f) + 8.0f;
    name_fit(text, picker->table.widths[0] - used);
    ui_table_cell_end();
    if (column_count > 1) {
        char size[32] = {0}, time[64] = {0};
        if (!is_folder) size_text(entry->size, size);
        ui_table_cell(size);
        if (entry->year) snprintf(time, sizeof(time), "%04u-%02u-%02u  %02u:%02u", entry->year, entry->month, entry->day, entry->hour, entry->minute);
        ui_table_cell(time);
    }
    ui_table_row_end();

    if (!signal.clicked) return UI_FILE_PICKER_NONE;
    const u32 modifiers = signal.activated ? 0 : ui_context_get_current()->input.modifiers;
    if (signal.activated && !is_enter && config->is_multiple) {
        entry->is_selected = !entry->is_selected && !is_folder;
        return UI_FILE_PICKER_NONE;
    }
    const b8 is_opened = is_enter || signal.double_clicked;
    u32 first;
    const b8 keeps_marks = is_enter && entry->is_selected && marks_count(picker, false, &first) > 1;
    if (!keeps_marks) row_mark(picker, config, index, modifiers);
    ui_focus_set(row->id);
    picker->row_id = row->id;
    if (!is_opened) return UI_FILE_PICKER_NONE;
    if (is_folder) {
        entry_enter(picker, entry);
        return UI_FILE_PICKER_NONE;
    }
    return accept(picker, config, source);
}

static void list_message(const UI_FILE_PICKER* picker, E_UI_FILE_PICKER_KIND kind, E_FOLDER_STATE state) {
    UI_BOX* holder = ui_box_begin("##message", 0);
    holder->layout.axis = UI_AXIS_X;
    holder->layout.main_align = UI_ALIGN_CENTER;
    holder->layout.padding = UI_EDGES_ALL(20.0f);
    holder->size[UI_AXIS_X] = UI_GROW(1);
    if (state == FOLDER_LOADING) {
        if (picker->loading_time > SPINNER_DELAY) ui_spinner("##spinner", 0.0f);
    } else {
        UI_BOX* text = ui_label(state == FOLDER_FAILED ? ui_word("ui.folder_failed", "This folder can't be opened.")
                                : picker->search[0]    ? ui_word("ui.nothing_found", "Nothing was found.")
                                : kind == UI_FILE_PICKER_FOLDER ? ui_word("ui.no_folders", "There are no folders in here.")
                                                       : ui_word("ui.folder_empty", "There is nothing to choose here."));
        text->style.text_color = ui_theme_get()->text_muted;
    }
    ui_box_end();
}

static E_UI_FILE_PICKER list_build(UI_FILE_PICKER* picker, const UI_FILE_PICKER_CONFIG* config, const UI_FILE_SOURCE* source, E_FOLDER_STATE state) {
    const UI_ID table_id = ui_id_from_label("##files");
    const UI_BOX* before = ui_box_from_id(table_id);
    const f32 width = before ? before->rect.w : 0.0f, row_height = ui_control_row_height((f32)(i32)(ui_theme_get()->font_size * 1.75f));
    const u32 rows_shown = before && before->rect.h > row_height * 3.0f ? (u32)(before->rect.h / row_height) - 2 : 1;
    UI_TABLE_COLUMN columns[] = {{ui_word("ui.file_name", "Name"), 0.0f, true, UI_TEXT_ALIGN_START},
                                 {ui_word("ui.file_size", "Size"), 0.0f, true, UI_TEXT_ALIGN_END},
                                 {ui_word("ui.file_modified", "Modified"), 0.0f, true, UI_TEXT_ALIGN_START}};
    const f32 columns_width = ui_theme_has_density(ui_theme_get()) ? picker->table.widths[1] + picker->table.widths[2] + NAME_MIN_WIDTH : COLUMNS_MIN_WIDTH;
    const u32 column_count = width > 0.0f && width < columns_width ? 1 : 3;
    if (width > 0.0f && width != picker->table_width) {  // the names get what the others leave
        const f32 others = column_count > 1 ? picker->table.widths[1] + picker->table.widths[2] : 0.0f;
        picker->table.widths[0] = ui_clamp(width - others - 24.0f, 120.0f, 4000.0f);
        picker->table_width = width;
    }
    // Without rows, or when the row was scrolled away, the list itself has the focus.
    const UI_ID focus = ui_focus_get();
    const b8 has_focus = focus == table_id || (picker->row_id != UI_ID_NONE && focus == picker->row_id);
    const b8 is_lost = focus == UI_ID_NONE && (config->is_alone || (picker->had_focus && !ui_box_from_id(picker->row_id))) && !picker->edits_path;
    picker->had_focus = has_focus || is_lost;
    if (has_focus) list_keys(picker, config, rows_shown);
    // They may have led to another folder: then these entries are the last ones of the old one.
    E_UI_FILE_PICKER result = UI_FILE_PICKER_NONE;
    if (picker->cursor >= picker->entry_count) picker->cursor = picker->entry_count ? picker->entry_count - 1 : 0;
    UI_VLIST_RANGE rows = ui_table_begin("##files", &picker->table, columns, column_count, picker->entry_count, 0.0f);
    UI_BOX* body = ui_box_parent();
    if (picker->table.sort_changed) picker->cursor = picker->anchor = 0;
    if (picker->moves_cursor && picker->entry_count && (picker->cursor < rows.first || picker->cursor >= rows.last)) {
        const f32 middle = (f32)picker->cursor * row_height - body->rect.h * 0.5f;
        ui_scroll_set(body, body->scroll[UI_AXIS_X], middle > 0.0f ? middle : 0.0f);
        ui_redraw_after(0.0f);
    }
    const b8 has_row = picker->entry_count && picker->cursor >= rows.first && picker->cursor < rows.last;
    if (!has_row && (is_lost || picker->moves_cursor || focus == table_id)) {
        UI_BOX* table = ui_box_from_id(table_id);
        table->flags |= UI_BOX_FLAG_FOCUSABLE;
        if (focus != table_id) ui_focus_set(table_id);
        if (!picker->entry_count && state != FOLDER_LOADING) picker->moves_cursor = false;
    } else if (is_lost || focus == table_id) {
        picker->moves_cursor = true;
    }
    if (!picker->entry_count) list_message(picker, config->kind, state);
    for (u32 i = rows.first; i < rows.last && i < picker->entry_count; ++i) {
        const E_UI_FILE_PICKER of_row = row_build(picker, config, source, i, column_count);
        if (of_row != UI_FILE_PICKER_NONE) result = of_row;
    }
    ui_table_end();
    return result;
}
//END The list

//START Below the list
static void problem_build(const UI_FILE_PICKER* picker) {
    if (picker->problem == UI_FILE_PROBLEM_NONE) return;
    const char* texts[] = {0, ui_word("ui.file_missing", "There is nothing with this name."),
                           ui_word("ui.create_failed", "This folder can't be made. Perhaps the name is taken or not allowed, or the disk is write-protected."),
                           ui_word("ui.path_too_long", "This path is too long.")};
    UI_BOX* text = ui_paragraph(texts[picker->problem]);
    text->aria = UI_ARIA_ALERT;
    text->style.text_color = (Color){{{0.90f, 0.33f, 0.33f, 1.0f}}};
}

static E_UI_FILE_PICKER replace_build(UI_FILE_PICKER* picker) {
    E_UI_FILE_PICKER result = UI_FILE_PICKER_NONE;
    UI_BOX* row = ui_row_begin("##replace_row");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.cross_align = UI_ALIGN_CENTER;
    ui_paragraph(ui_word("ui.replace_question", "There is a file with this name already. Replace it?"))->aria = UI_ARIA_ALERT;
    const UI_ID keep = ui_id_from_label("##keep");
    if (!ui_box_from_id(keep)) ui_focus_move(keep);  // so Enter alone loses nothing
    if (ui_button_key("##keep", ui_word("ui.no", "No"))) picker->asks_replace = false;
    if (accept_button("##replace", ui_word("ui.replace", "Replace"), true)) {
        picker->asks_replace = false;
        result = UI_FILE_PICKER_CHOSEN;
    }
    ui_row_end();
    return result;
}

static E_UI_FILE_PICKER buttons_build(UI_FILE_PICKER* picker, const UI_FILE_PICKER_CONFIG* config, const UI_FILE_SOURCE* source, b8 is_ready) {
    E_UI_FILE_PICKER result = UI_FILE_PICKER_NONE;
    b8 is_accepted = false;
    if (config->kind == UI_FILE_PICKER_SAVE) {
        UI_BOX* row = ui_row_begin("##name_row");
        row->size[UI_AXIS_X] = UI_GROW(1);
        row->layout.cross_align = UI_ALIGN_CENTER;
        ui_label(ui_word("ui.file_name", "Name"));
        if (!picker->is_started) {  // typing replaces the name, but not its ending
            const char* ending = strrchr(picker->name, '.');
            field_focus("##name", 0, (u32)(ending && ending != picker->name ? ending - picker->name : (i64)strlen(picker->name)));
        }
        const u32 typed = ui_text_input("##name", picker->name, sizeof(picker->name));
        if (typed & UI_TEXT_INPUT_CHANGED) picker->problem = UI_FILE_PROBLEM_NONE;
        is_accepted = (typed & UI_TEXT_INPUT_SUBMITTED) != 0;
        ui_row_end();
    }
    UI_BOX* row = ui_row_begin("##buttons");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.cross_align = UI_ALIGN_CENTER;
    if (config->filter_count) {
        const char* names[32];
        const u32 count = config->filter_count < 32 ? config->filter_count : 32;
        for (u32 i = 0; i < count; ++i) names[i] = config->filters[i].name ? config->filters[i].name : config->filters[i].patterns;
        UI_BOX* holder = ui_box_begin("##filter_holder", 0);
        holder->layout.axis = UI_AXIS_X;
        holder->size[UI_AXIS_X] = UI_GROW(1);
        holder->size[UI_AXIS_X].max = 220.0f;
        if (ui_dropdown("##filter", &picker->filter, names, count)) picker->cursor = picker->anchor = 0;
        ui_accessible_name(ui_word("ui.file_kind", "Kind of file"));
        ui_box_end();
    }
    UI_BOX* space = ui_box_make("##space", UI_BOX_FLAG_PASS_THROUGH);
    space->size[UI_AXIS_X] = UI_GROW(1);
    if (ui_button_key("##cancel", ui_word("ui.cancel", "Cancel"))) result = UI_FILE_PICKER_CANCELLED;
    u32 first;
    const b8 can_accept = config->kind == UI_FILE_PICKER_SAVE     ? picker->name[0] != 0 && !picker->has_wanted
                          : config->kind == UI_FILE_PICKER_FOLDER ? is_ready
                                                                  : marks_count(picker, false, &first) || marks_count(picker, true, &first);
    const char* label = config->kind == UI_FILE_PICKER_SAVE ? ui_word("ui.save", "Save") : config->kind == UI_FILE_PICKER_FOLDER ? ui_word("ui.choose", "Choose") : ui_word("ui.open", "Open");
    is_accepted |= accept_button("##accept", label, can_accept);
    ui_row_end();
    if (is_accepted && can_accept) result = accept(picker, config, source);
    return result;
}
//END Below the list

E_UI_FILE_PICKER ui_file_picker(const char* label, UI_FILE_PICKER* picker, const UI_FILE_PICKER_CONFIG* given, const UI_FILE_SOURCE* source) {
    UI_FILE_PICKER_CONFIG checked = *given;
    checked.is_multiple = given->is_multiple && given->kind == UI_FILE_PICKER_OPEN;
    const UI_FILE_PICKER_CONFIG* config = &checked;
    const UI_CONTEXT* context = ui_context_get_current();
    const UI_THEME* theme = ui_theme_get();
    if (!context) return UI_FILE_PICKER_NONE;
    if (!picker->is_started) {
        path_clean(picker->folder);
        const f32 more = theme->control_padding.x * 2.0f;  // the text in the cells is a bit larger, and has other room beside it
        picker->table = (UI_TABLE_STATE){.widths = {260.0f, theme->font_size * 5.5f + more, theme->font_size * 10.0f + more}, .sort_column = FOLDER_SORT_NAME, .is_initialized = true};
        ui_file_picker_go(picker, picker->folder);
        picker->moves_cursor = config->kind != UI_FILE_PICKER_SAVE;
    }
    if (picker->filter < 0 || (u32)picker->filter >= config->filter_count) picker->filter = 0;

    // What Escape is for shows before the fields and menus take it.
    b8 is_escape = false;
    u32 event_count;
    const UI_KEY_EVENT* events = ui_key_events_get(&event_count);
    for (u32 i = 0; i < event_count; ++i) is_escape |= events[i].type == UI_KEY_EVENT_KEY && events[i].key == UI_KEY_ESCAPE;
    const UI_BOX* focused = ui_box_from_id(ui_focus_get());
    if (picker->had_popup || (focused && focused->role == UI_ROLE_TEXT_INPUT)) is_escape = false;
    picker->had_popup = context->popup_depth && !context->popup_stack[context->popup_depth - 1].modal;
    picker->typed_age += context->input.delta_time;
    if (picker->typed_age > TYPED_TIME) picker->typed[0] = 0;

    E_UI_FILE_PICKER result = UI_FILE_PICKER_NONE;
    if (picker->has_wanted) result = wanted_decide(picker, config, source);
    UI_BOX* root = ui_box_begin(label, 0);
    root->layout.axis = UI_AXIS_Y;
    root->layout.gap = theme->gap;
    root->size[UI_AXIS_X] = root->size[UI_AXIS_Y] = UI_GROW(1);

    // First, so that the rows below are never those of another folder.
    FOLDER_RESULT files;
    source->get(source->view, &(FOLDER_QUERY){
        .folder = picker->folder, .sort = (E_FOLDER_SORT)picker->table.sort_column, .is_descending = picker->table.is_descending, .search = picker->search,
        .patterns = patterns_get(picker, config), .shows_hidden = picker->shows_hidden, .only_folders = config->kind == UI_FILE_PICKER_FOLDER, .refresh = picker->refresh}, &files);
    picker->entries = files.entries;
    picker->entry_count = files.count;
    if (files.state == FOLDER_LOADING) {
        picker->loading_time += context->input.delta_time;
        ui_redraw_after(0.02f);
    } else {
        picker->loading_time = 0.0f;
    }
    if (files.state == FOLDER_READY) picker->has_loaded = true;
    const char* home = files.state == FOLDER_FAILED && !picker->has_loaded ? home_get(source) : 0;
    if (home) {  // the folder to start in is gone
        picker->has_loaded = true;
        picker->history_count = picker->history_at = 0;
        ui_file_picker_go(picker, home);
        ui_redraw_after(0.0f);
    }
    if (picker->has_wanted) ui_redraw_after(0.02f);

    const b8 opens_edit = picker->starts_path;
    picker->starts_path = false;
    path_row_build(picker, source, opens_edit);
    search_row_build(picker, config, source);
    UI_BOX* middle = ui_row_begin("##middle");
    middle->size[UI_AXIS_X] = middle->size[UI_AXIS_Y] = UI_GROW(1);
    if (root->rect.w == 0.0f || root->rect.w >= PLACES_MIN_WIDTH) places_build(picker, source);
    const E_UI_FILE_PICKER of_list = list_build(picker, config, source, files.state);
    ui_row_end();
    problem_build(picker);
    E_UI_FILE_PICKER of_buttons = UI_FILE_PICKER_NONE;
    if (picker->asks_replace) of_buttons = replace_build(picker);
    else of_buttons = buttons_build(picker, config, source, files.state == FOLDER_READY);
    ui_box_end();

    picker->is_started = true;
    if (of_list != UI_FILE_PICKER_NONE) result = of_list;
    if (of_buttons != UI_FILE_PICKER_NONE) result = of_buttons;
    if (is_escape && result == UI_FILE_PICKER_NONE) {
        if (picker->asks_replace) picker->asks_replace = false;
        else result = UI_FILE_PICKER_CANCELLED;
    }
    return result;
}
