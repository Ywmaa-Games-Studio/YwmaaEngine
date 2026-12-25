#ifdef YUI_YWMAA
// The file picker with folders that exist only here.
#include "ui_file_picker_tests.h"

#include "../expect.h"
#include "../test_manager.h"
#include "ui_test_pointer.h"

#include <io/file_filter.h>
#include <ui/ui_core.h>
#include <ui/ui_file_picker.h>

#include <stdio.h>
#include <string.h>

//START Folders that don't exist
typedef struct FAKE_FILE {
    const char* folder;
    FOLDER_ENTRY entry;
} FAKE_FILE;

static FAKE_FILE files[] = {
    {"/home/me", {.name = "docs", .kind = FOLDER_ENTRY_FOLDER}}, {"/home/me", {.name = "a.png", .size = 1234567}}, {"/home/me", {.name = "b.png"}},
    {"/home/me", {.name = "صورة جديدة.png"}},                     {"/home/me", {.name = "z.txt"}},                    {"/home/me/docs", {.name = "deep", .kind = FOLDER_ENTRY_FOLDER}},
    {"/home/me/docs", {.name = "c.png"}},                         {"/home", {.name = "me", .kind = FOLDER_ENTRY_FOLDER}}, {"C:/Users", {.name = "Bild.PNG"}},
};
static FOLDER_ENTRY home = {.name = "/home/me", .kind = FOLDER_ENTRY_HOME};
static struct {
    FOLDER_ENTRY* shown[16];
    char folder[FOLDER_PATH_MAX];
    u32 loading;  // how many more times it is still loading
    char created[FOLDER_PATH_MAX];
    E_FOLDER_STATE create_state;
} disk;

static b8 folder_exists(const char* folder) {
    if (strcmp(folder, "/") == 0 || strcmp(folder, "/home/me/docs/deep") == 0 || strcmp(folder, disk.created) == 0) return true;
    for (u32 i = 0; i < sizeof(files) / sizeof(files[0]); ++i) {
        if (strcmp(files[i].folder, folder) == 0) return true;
    }
    return false;
}

static void fake_get(FOLDER_VIEW* view, const FOLDER_QUERY* query, FOLDER_RESULT* out) {
    (void)view;
    *out = (FOLDER_RESULT){.state = FOLDER_LOADING};
    snprintf(disk.folder, sizeof(disk.folder), "%s", query->folder);
    if (disk.loading) {
        disk.loading--;
        return;
    }
    out->state = folder_exists(query->folder) ? FOLDER_READY : FOLDER_FAILED;
    for (u32 i = 0; i < sizeof(files) / sizeof(files[0]); ++i) {
        FOLDER_ENTRY* entry = &files[i].entry;
        if (strcmp(files[i].folder, query->folder) != 0) continue;
        if (entry->kind == FOLDER_ENTRY_FILE && (query->only_folders || !file_filter_matches(query->patterns, entry->name))) continue;
        if (query->search && !strstr(entry->name, query->search)) continue;
        disk.shown[out->count++] = entry;
    }
    out->entries = disk.shown;
}

static void fake_places_get(FOLDER_VIEW* view, FOLDER_RESULT* out) {
    (void)view;
    static FOLDER_ENTRY* places[] = {&home};
    *out = (FOLDER_RESULT){.state = FOLDER_READY, .entries = places, .count = 1};
}

static void fake_create(FOLDER_VIEW* view, const char* path) {
    (void)view;
    if (disk.create_state == FOLDER_READY) snprintf(disk.created, sizeof(disk.created), "%s", path);
}

static E_FOLDER_STATE fake_create_state(const FOLDER_VIEW* view) {
    (void)view;
    return disk.create_state;
}

static const UI_FILE_SOURCE source = {0, fake_get, fake_places_get, fake_create, fake_create_state};
//END Folders that don't exist

static const UI_FILE_PICKER_FILTER filters[] = {{"Pictures", "*.png;*.jpg"}, {"All", "*"}};
static UI_CONTEXT context;
static TEST_POINTER pointer;
static UI_FILE_PICKER picker;
static UI_FILE_PICKER_CONFIG config;
static E_UI_FILE_PICKER answer;
static char paths[1024];
static u32 path_count;

static Vector2 measure(void* user_data, const UI_TEXT_DESC* desc, f32 max_width) {
    (void)user_data;
    (void)max_width;
    return (Vector2){{{(f32)desc->length * 8.0f, 16.0f}}};
}

static void frames(u32 count) {
    for (u32 i = 0; i < count; ++i) {
        test_pointer_set(&pointer);
        ui_begin_frame(800.0f, 600.0f);
        const E_UI_FILE_PICKER now = ui_file_picker("picker", &picker, &config, &source);
        if (now != UI_FILE_PICKER_NONE) answer = now;
        if (now == UI_FILE_PICKER_CHOSEN) ui_file_picker_paths(&picker, paths, sizeof(paths), &path_count);
        ui_end_frame();
    }
}

static void begin(E_UI_FILE_PICKER_KIND kind, const char* folder) {
    ui_context_create(&(UI_CONFIG){.measure_text = measure}, &context);
    ui_context_set_current(&context);
    pointer = (TEST_POINTER){.delta_time = 0.016f};
    memset(&picker, 0, sizeof(picker));
    memset(&disk, 0, sizeof(disk));
    memset(paths, 0, sizeof(paths));
    for (u32 i = 0; i < sizeof(files) / sizeof(files[0]); ++i) files[i].entry.is_selected = false;
    answer = UI_FILE_PICKER_NONE;
    path_count = 0;
    config = (UI_FILE_PICKER_CONFIG){.kind = kind, .is_alone = true, .filters = filters, .filter_count = 2};
    snprintf(picker.folder, sizeof(picker.folder), "%s", folder);
    frames(3);
}

static void end(void) { ui_context_destroy(&context); }

static void key(E_UI_KEY code, u32 modifiers) {
    ui_event_key(code, modifiers);
    frames(3);
}

static void type(const char* text) {
    for (; *text; ++text) ui_event_char((u32)(u8)*text);
    frames(3);
}

static const UI_BOX* box_with(const char* label) {
    for (u32 i = 1; i < context.box_capacity; ++i) {
        const UI_BOX* box = &context.boxes[i];
        if (box->id && box->last_frame_touched == context.frame_index && box->label && strcmp(box->label, label) == 0) return box;
    }
    return 0;
}

static b8 click(const char* label) {
    const UI_BOX* box = box_with(label);
    if (!box) return false;
    pointer.pointer_present = true;
    pointer.pointer = (Vector2){{{box->rect.x + box->rect.w * 0.5f, box->rect.y + box->rect.h * 0.5f}}};
    frames(1);
    pointer.pointer_down = true;
    frames(1);
    pointer.pointer_down = false;
    frames(3);
    return true;
}

static b8 is_folder(const char* folder) { return strcmp(picker.folder, folder) == 0 && strcmp(disk.folder, folder) == 0; }

static void name_set(const char* name) { snprintf(picker.name, sizeof(picker.name), "%s", name); }

static u8 test_open_by_keys(void) {
    begin(UI_FILE_PICKER_OPEN, "/home/me/");
    expect_to_be_true(is_folder("/home/me"));
    expect_should_be(4, picker.entry_count);  // no text files
    key(UI_KEY_ENTER, 0);                     // the first row is the folder
    expect_to_be_true(is_folder("/home/me/docs"));
    key(UI_KEY_BACKSPACE, 0);
    expect_to_be_true(is_folder("/home/me"));
    key(UI_KEY_END, 0);
    expect_should_be(3, picker.cursor);
    key(UI_KEY_UP, 0);
    type("a");  // finds a.png
    expect_should_be(1, picker.cursor);
    key(UI_KEY_ENTER, 0);
    expect_should_be(UI_FILE_PICKER_CHOSEN, answer);
    expect_should_be(1, path_count);
    expect_should_be(0, strcmp(paths, "/home/me/a.png"));

    // History, and the way up ends at the top.
    expect_to_be_true(click("##back"));
    expect_to_be_true(is_folder("/home/me/docs"));
    expect_to_be_true(click("##forward"));
    expect_to_be_true(is_folder("/home/me"));
    for (u32 i = 0; i < 4; ++i) click("##up");
    expect_to_be_true(is_folder("/"));
    answer = UI_FILE_PICKER_NONE;
key(UI_KEY_BACKSPACE, 0);  // an empty folder has the keyboard too
    ui_file_picker_go(&picker, "/home/me/docs/deep");
    frames(2);
    key(UI_KEY_BACKSPACE, 0);
    expect_to_be_true(is_folder("/home/me/docs"));
    key(UI_KEY_ESCAPE, 0);
    expect_should_be(UI_FILE_PICKER_CANCELLED, answer);
    end();
    return true;
}

static u8 test_open_several(void) {
    begin(UI_FILE_PICKER_OPEN, "/home/me");
    config.is_multiple = true;
    key(UI_KEY_DOWN, 0);
    key(UI_KEY_DOWN, UI_MODIFIER_SHIFT);
    expect_to_be_true(files[1].entry.is_selected && files[2].entry.is_selected && !files[3].entry.is_selected);
    key(UI_KEY_END, 0);
    expect_to_be_true(!files[1].entry.is_selected && files[3].entry.is_selected);
    key(UI_KEY_A, UI_MODIFIER_SHORTCUT);
    expect_to_be_false(files[0].entry.is_selected);  // folders can't be opened
    expect_to_be_true(click("##accept"));
    expect_should_be(UI_FILE_PICKER_CHOSEN, answer);
    expect_should_be(3, path_count);
    const char* last = paths + strlen(paths) + 1;
    last += strlen(last) + 1;
    expect_should_be(0, strcmp(last, "/home/me/صورة جديدة.png"));
    // The size without room for it.
    u32 count = 0;
    char little[20];
    const u64 size = ui_file_picker_paths(&picker, 0, 0, &count);
    expect_should_be(3, count);
    expect_should_be(size, ui_file_picker_paths(&picker, little, sizeof(little), &count));
    expect_should_be(1, count);
    end();
    return true;
}

static u8 test_save(void) {
    begin(UI_FILE_PICKER_SAVE, "/home/me");
    name_set("new picture");
    key(UI_KEY_ENTER, 0);  // the name has the focus
    expect_should_be(UI_FILE_PICKER_CHOSEN, answer);
    expect_should_be(0, strcmp(paths, "/home/me/new picture.png"));  // with the ending of the filter

    // A file that is there already, found with the ending as well.
    answer = UI_FILE_PICKER_NONE;
    name_set("a");
    expect_to_be_true(click("##accept"));
    expect_should_be(UI_FILE_PICKER_NONE, answer);
    expect_to_be_true(picker.asks_replace);
    key(UI_KEY_ENTER, 0);  // means no
    expect_should_be(UI_FILE_PICKER_NONE, answer);
    expect_to_be_false(picker.asks_replace);
    click("##accept");
    key(UI_KEY_ESCAPE, 0);
    expect_to_be_true(!picker.asks_replace && answer == UI_FILE_PICKER_NONE);
    click("##accept");
    expect_to_be_true(click("##replace"));
    expect_should_be(UI_FILE_PICKER_CHOSEN, answer);
    expect_should_be(0, strcmp(paths, "/home/me/a.png"));

    // A folder is entered. Another place can be typed too, and it may take time to read.
    answer = UI_FILE_PICKER_NONE;
    name_set("docs");
    click("##accept");
    expect_to_be_true(is_folder("/home/me/docs") && !picker.name[0]);
    name_set("~/docs/../docs/deep//x.jpg");
    disk.loading = 5;
    click("##accept");
    frames(5);
    expect_should_be(UI_FILE_PICKER_CHOSEN, answer);
    expect_should_be(0, strcmp(paths, "/home/me/docs/deep/x.jpg"));

    // Any ending goes with "*".
    answer = UI_FILE_PICKER_NONE;
    picker.filter = 1;
    name_set("plain");
    click("##accept");
    expect_should_be(0, strcmp(paths, "/home/me/docs/deep/plain"));
    end();
    return true;
}

static u8 test_folders(void) {
    begin(UI_FILE_PICKER_FOLDER, "/home/me");
    config.filter_count = 0;
    frames(1);
    expect_should_be(1, picker.entry_count);  // no files
    expect_to_be_true(click("##accept"));     // nothing is marked: this one
    expect_should_be(0, strcmp(paths, "/home/me"));
    key(UI_KEY_HOME, 0);
    if (!files[0].entry.is_selected) click("##row");
    click("##accept");
    expect_should_be(0, strcmp(paths, "/home/me/docs"));

    // A new one is entered at once.
    click("##new_folder");
    key(UI_KEY_ESCAPE, 0);
    expect_to_be_false(picker.names_folder);
    click("##new_folder");
    type("new one");
    disk.create_state = FOLDER_FAILED;
    key(UI_KEY_ENTER, 0);
    expect_should_be(UI_FILE_PROBLEM_CREATE, picker.problem);
    expect_to_be_true(is_folder("/home/me"));
    disk.create_state = FOLDER_READY;
    click("##create");
    expect_should_be(0, strcmp(disk.created, "/home/me/new one"));
    expect_to_be_true(is_folder("/home/me/new one"));
    end();
    return true;
}

static u8 test_typed_path(void) {
    begin(UI_FILE_PICKER_OPEN, "/home/me");
    // While the list has the focus. Some of it comes before there is a field.
    ui_event_char('/');
    ui_event_char('h');
    frames(1);
    ui_event_char('o');
    frames(1);
    expect_to_be_true(picker.edits_path);
    type("me/me/docs/c.png");
    expect_should_be(0, strcmp(picker.path, "/home/me/docs/c.png"));
    key(UI_KEY_ENTER, 0);
    expect_should_be(UI_FILE_PICKER_CHOSEN, answer);
    expect_should_be(0, strcmp(paths, "/home/me/docs/c.png"));

    answer = UI_FILE_PICKER_NONE;
    click("##edit");
    snprintf(picker.path, sizeof(picker.path), "missing.png");
    key(UI_KEY_ENTER, 0);
    expect_should_be(UI_FILE_PICKER_NONE, answer);
    expect_should_be(UI_FILE_PROBLEM_MISSING, picker.problem);
    click("##edit");
    key(UI_KEY_ESCAPE, 0);  // only leaves the field
    expect_should_be(UI_FILE_PICKER_NONE, answer);
    expect_to_be_false(picker.edits_path);
    end();

    // On Windows, with its slashes, and upper and lower case are the same.
    begin(UI_FILE_PICKER_OPEN, "C:/Users");
    type("d:\\x");
    expect_should_be(0, strcmp(picker.path, "d:\\x"));
    key(UI_KEY_ESCAPE, 0);
    click("##edit");
    snprintf(picker.path, sizeof(picker.path), "c:\\Users\\..\\bild.png");
    key(UI_KEY_ENTER, 0);
    expect_should_be(0, strcmp(picker.folder, "c:/"));
    ui_file_picker_go(&picker, "C:/Users");
    frames(2);
    click("##edit");
    snprintf(picker.path, sizeof(picker.path), "bild.png");
    key(UI_KEY_ENTER, 0);
    expect_should_be(0, strcmp(paths, "C:/Users/Bild.PNG"));
    ui_file_picker_go(&picker, "C:/");
    frames(1);
    click("##up");
    expect_should_be(0, strcmp(picker.folder, "C:/"));
    end();

    // The folder to start in is gone: the user's own.
    begin(UI_FILE_PICKER_OPEN, "/not/there");
    frames(2);
    expect_to_be_true(is_folder("/home/me"));
    expect_should_be(1, picker.history_count);
    end();
    return true;
}

void ui_file_picker_register_tests(void) {
    test_manager_register_test(test_open_by_keys, "File picker: opening a file with the keyboard, back, forward and up");
    test_manager_register_test(test_open_several, "File picker: several files, by keys and as paths");
    test_manager_register_test(test_save, "File picker: saving adds the ending and asks before it replaces");
    test_manager_register_test(test_folders, "File picker: choosing a folder and making one");
    test_manager_register_test(test_typed_path, "File picker: typed paths, on Windows too, and a folder that is gone");
}
#else
#include "ui_file_picker_tests.h"
void ui_file_picker_register_tests(void) {}
#endif
