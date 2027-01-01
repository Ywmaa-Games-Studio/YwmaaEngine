// The screens of the editor's picture tests: every pane, menus and questions, in Compact and in Touch, with a small project, and
// panes in a program without the editor, such as the level builder of the testbed. The project is one
// that is made in .zig-cache. Painted as those of the UI (test/ui_pictures/painter.h), without a GPU, so the Viewport has no
// picture. To add one, write what it changes in the editor, add it to the list at the end, and save its picture:
// zig build editor-pictures -- --update <name>

#include "../ui_pictures/painter.h"

#include <core/event.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <editor_internal.h>
#include <game_level_builder.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <scene/scene_file.h>
#include <systems/asset_system.h>
#include <systems/job_system.h>
#include <systems/resource_system.h>
#include <ui/ui_common.h>
#include <ui/ui_host.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

//START The project
#define FOLDER ".zig-cache/editor_pictures"  // with one folder in it for each part, as they run at the same time
#define MAIN "res://scenes/level.y_scene"

static const char main_text[] =
    "!version = 1\nid = \"31111111-0000-4000-8000-000000000001\"\n\n"
    "[ext_resource]\n"
    "1 = { id = \"31111111-0000-4000-8000-000000000002\", path = \"res://scenes/lamp.y_scene\" }\n"
    "2 = { id = \"31111111-0000-4000-8000-000000000003\", path = \"res://models/crate.obj\" }\n\n"
    "[entity id=\"1\" name=\"Level\"]\nTransform = {}\n\n"
    "[entity id=\"e2\" name=\"Sun\" parent=\"1\"]\nDirectionalLight = {}\nTransform = { position = [0.0, 8.0, 0.0] }\n\n"
    "[entity id=\"e3\" name=\"House\" parent=\"1\"]\nTransform = {}\n\n"
    "[entity id=\"e4\" name=\"Crate\" parent=\"e3\"]\nMeshInstance = { mesh = @ext(2) }\nTransform = { position = [1.5, 0.5, -2.0] }\nRigidBody = {}\nCollider = {}\n\n"
    "[entity id=\"e5\" name=\"Lamp\" parent=\"e3\" instance=@ext(1)]\nTransform = { position = [0.0, 2.0, 0.0] }\n\n"
    "[entity id=\"e6\" name=\"\xD8\xA8\xD8\xA7\xD8\xA8\" parent=\"e3\"]\nMeshInstance = { mesh = @ext(2) }\nTransform = {}\n\n"
    "[entity id=\"e7\" name=\"Camera\" parent=\"1\"]\nCamera = {}\nTransform = {}\n";
static const char lamp_text[] =
    "!version = 1\nid = \"31111111-0000-4000-8000-000000000002\"\n\n[entity id=\"1\" name=\"Lamp\"]\nPointLight = { range = 5.0 }\nTransform = {}\n";
static const char crate_text[] =
    "mtllib crate.mtl\nv -1 -1 -1\nv 1 -1 -1\nv 1 1 -1\nv -1 1 -1\nv -1 -1 1\nv 1 -1 1\nv 1 1 1\nv -1 1 1\nusemtl Wood\n"
    "f 1 3 2\nf 1 4 3\nf 5 6 7\nf 5 7 8\nf 1 2 6\nf 1 6 5\nusemtl Iron\nf 4 7 3\nf 4 8 7\nf 1 5 8\nf 1 8 4\nf 2 3 7\nf 2 7 6\n";
static const char crate_import[] =
    "!version = 1\nid = \"31111111-0000-4000-8000-000000000003\"\nimporter = \"obj\"\ntype = \"model\"\n\n[settings]\nscale = 1.0\n";
static const char red_text[] = "!version = 1\nid = \"31111111-0000-4000-8000-000000000004\"\ntype = \"PBR\"\n";
// Nothing but a node that moves: for the animations in the Inspector.
static const char walk_text[] =
    "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"name\":\"Hip\",\"mesh\":0}],"
    "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":2}}]}],"
    "\"animations\":[{\"name\":\"Walk\",\"samplers\":[{\"input\":0,\"output\":1}],\"channels\":[{\"sampler\":0,\"target\":{\"node\":0,\"path\":\"translation\"}}]}],"
    "\"buffers\":[{\"byteLength\":68,\"uri\":\"data:application/octet-stream;base64,AAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAACAPwAAAAA=\"}],"
    "\"bufferViews\":[{\"buffer\":0,\"byteLength\":68}],"
    "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\",\"min\":[0],\"max\":[1]},{\"bufferView\":0,\"byteOffset\":8,\"componentType\":5126,\"count\":2,\"type\":\"VEC3\"},"
    "{\"bufferView\":0,\"byteOffset\":32,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[0,0,0],\"max\":[1,1,0]}]}\n";
static const char walk_import[] = "!version = 1\nid = \"31111111-0000-4000-8000-000000000005\"\nimporter = \"gltf\"\ntype = \"model\"\n\n[settings]\nscale = 1.0\n";
static const char loco_graph_text[] =
    "!version = 1\n"
    "id = \"31111111-0000-4000-8000-000000000006\"\n"
    "output = \"upper_slot\"\n"
    "output_pos = [760, 120]\n"
    "\n[param name=\"speed\"]\nmax = 6\nmin = 0\ntype = \"float\"\n"
    "\n[param name=\"in_air\"]\ntype = \"bool\"\n"
    "\n[mask name=\"UpperBody\"]\nrules = [{ fade_depth = 1, include_children = true, joint = \"spine\", weight = 1 }]\n"
    "\n[node name=\"locomotion\" type=\"blend_1d\"]\neditor_pos = [30, 100]\nparam = \"speed\"\nsamples = [{ clip = \"Idle\", x = 0 }, { clip = \"Walk\", x = 1.5 }, { clip = \"Run\", x = 4 }]\n"
    "\n[node name=\"main_sm\" type=\"state_machine\"]\neditor_pos = [270, 100]\nentry = \"ground\"\n"
    "\n[node name=\"upper_slot\" type=\"slot\"]\nblend_in = 0.1\nblend_out = 0.15\neditor_pos = [510, 120]\nmask = \"UpperBody\"\nslot = \"UpperBody\"\nsource = \"main_sm\"\n"
    "\n[state machine=\"main_sm\" name=\"ground\"]\nnode = \"locomotion\"\n"
    "\n[state machine=\"main_sm\" name=\"jump\"]\nclip = \"Jump\"\nloop = false\n"
    "\n[transition machine=\"main_sm\" from=\"ground\" to=\"jump\"]\nconditions = [{ op = \"is_true\", param = \"in_air\" }]\nduration = 0.12\n";
// Not those of docs/scripting: a change there would change the pictures.
static const char* const help_texts[][2] = {
    {"README", "# Scripting\n\nWhat a game does is written in **C** or **Zig**. Start with [First steps](first-steps.md).\n\n- [First steps](first-steps.md): a cube that turns\n"
               "- [Worlds and entities](worlds.md)\n\n1. Make a project\n2. Write a system\n\n## A system\n\nIt runs once per frame:\n\n```c\nstatic void spin(GAME* game) {\n    game->time += 1.0f;\n}\n```\n\n"
               "| Name | What it is |\n|---|---|\n| `Transform` | Where an entity is |\n| `Camera` | What is seen, and how wide |\n\n### If it doesn't work\n\nLook into the console. Run `zig build` again.\n"},
    {"first-steps", "# First steps\n\nA cube that turns.\n"},
    {"worlds", "# Worlds and entities\n\nA world has all entities.\n"},
};

static char folder[64];
static const char *project_folder, *local_path;

// A path in it, which stays: some of the systems keep it.
static const char* at(const char* path) {
    static char paths[16][128];
    static u32 used;
    if (used == sizeof(paths) / sizeof(paths[0])) return "";
    snprintf(paths[used], sizeof(paths[used]), "%s%s", folder, path);
    return paths[used++];
}

static b8 text_write(const char* path, const char* text) {
    return filesystem_create_parent_folders(path) && filesystem_write_file(path, text, strlen(text));
}

static void remove_entry(const char* name, b8 is_folder, void* user) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", (const char*)user, name);
    if (is_folder) filesystem_list(path, remove_entry, path);
    filesystem_remove(path);
}

static b8 system_start(b8 (*init)(u64*, void*, void*), void* config) {
    u64 size = 0;
    init(&size, 0, config);
    void* state = yallocate_aligned(size ? size : 1, 64, MEMORY_TAG_ENGINE);
    yzero_memory(state, size);
    return init(&size, state, config);
}

static void work_wait(void) {
    for (u32 i = 0; i < 3; ++i) {
        asset_system_update();
        job_system_drain();
    }
}
//END The project

//START The screens
typedef struct SCREEN {
    const char* name;
    u32 width, height;
    E_EDITOR_DENSITY density;
    void (*begin)(void);                       // changes the editor, before the first frame
    void (*use)(u32 now, UI_INPUT* input);     // as in PAINTER_SCREEN
    f32 scale;
    E_EDITOR_THEME theme;
    b8 has_no_project, is_rtl;
    b8 is_in_game;
    void (*build)(void);  // a program without the editor, and with a theme of its own
} SCREEN;

static EDITOR* editor;  // new for each screen
static const SCREEN* screen;
static SCENE_TREE* game_tree;  // of a program around the editor, or without one
static ENTITY_HANDLE game_root;

static ENTITY_HANDLE named(const char* name) {
    const SCENE_TREE* tree = editor ? editor->edit.tree : game_tree;
    const ENTITY_HANDLE root = editor ? editor->edit.root : game_root;
    for (ENTITY_HANDLE e = root; entity_handle_is_valid(e); e = scene_tree_next(tree, root, e)) {
        const NAME_COMP* found = yworld_get(tree->world, e, tree->name);
        if (found && strcmp(yname_string(found->name), name) == 0) return e;
    }
    printf("  There is no entity \"%s\".\n", name);
    painter_problems++;
    return ENTITY_HANDLE_INVALID;
}

// Two panes beside each other, or one if both are the same.
static void panes_show(E_EDITOR_PANE a, E_EDITOR_PANE b, f32 ratio) {
    UI_DOCK_SPACE* dock = &editor->dock;
    ui_dock_init(dock);
    u32 left = dock->root, right = 0;
    if (a != b) ui_dock_split(dock, dock->root, UI_AXIS_X, ratio, &left, &right);
    ui_dock_add_tab(dock, left, a);
    if (a != b) ui_dock_add_tab(dock, right, b);
    editor->dock_seen = *dock;  // nothing to save
}

static void scene_begin(void) { edit_selection_set(&editor->edit, named("Crate")); }

static void scene_tabs_begin(void) {
    panes_show(EDITOR_PANE_VIEWPORT, EDITOR_PANE_VIEWPORT, 0.0f);
    editor->scene_io.is_touched = true;
    editor_scene_tab_open(editor, "res://scenes/lamp.y_scene");
}

static void scene_instance_begin(void) {
    edit_selection_set(&editor->edit, named("Lamp"));
    panes_show(EDITOR_PANE_SCENE_TREE, EDITOR_PANE_INSPECTOR, 0.4f);
    snprintf(editor->scene_tree_panel.search, sizeof(editor->scene_tree_panel.search), "a");
}

static void inspector_begin(void) {
    panes_show(EDITOR_PANE_INSPECTOR, EDITOR_PANE_INSPECTOR, 0.0f);
    edit_selection_set(&editor->edit, named("Crate"));
}

static void model_begin(void) {
    panes_show(EDITOR_PANE_ASSETS, EDITOR_PANE_INSPECTOR, 0.62f);
    panel_asset_browser_show(editor, "res://models/crate.obj");
    editor->asset_inspector.shows_parts = true;
}

static void events_begin(void) {
    panel_asset_browser_show(editor, "res://models/walk.gltf");  // also opens the Assets pane
    panes_show(EDITOR_PANE_INSPECTOR, EDITOR_PANE_INSPECTOR, 0.0f);
}
static void events_use(u32 now, UI_INPUT* input) {
    if (now == 5) {
        const ANIMATION_EVENT events[] = {{.time = 0.2f, .volume = 1.0f, .name = "step"}, {.time = 0.7f, .volume = 0.5f, .name = "step"}};
        panel_asset_inspector_events_set(&editor->asset_inspector, "anim:Walk", events, 2);
    }
    painter_click(input, now, 8, "Walk (2) *");
}

static void add_component_use(u32 now, UI_INPUT* input) { painter_click(input, now, 5, UI_ICON_PLUS " Add Component"); }

static void material_change(const char* path) {
    ASSET_INFO info;
    if (!asset_registry_find(resource_system_registry(), path, "", &info)) return;
    editor_material_numbers_set(editor, info.id, "albedo", (f32[4]){0.85f, 0.2f, 0.15f, 1.0f}, 4, "Color");
    editor_material_numbers_set(editor, info.id, "roughness", (f32[1]){0.35f}, 1, "Roughness");
    editor_material_text_set(editor, info.id, "light", "toon", "Look");
}
static void material_begin(void) {
    panel_asset_browser_show(editor, "res://materials/red.y_material");
    panes_show(EDITOR_PANE_INSPECTOR, EDITOR_PANE_INSPECTOR, 0.0f);
    material_change("res://materials/red.y_material");
}
static void material_use(u32 now, UI_INPUT* input) { painter_click(input, now, 5, "##swatch"); }

static void material_below_begin(void) {
    inspector_begin();
    ASSET_INFO info;
    if (asset_registry_find(resource_system_registry(), "res://materials/red.y_material", "", &info)) edit_materials_set(&editor->edit, named("Crate"), YNAME_NONE, info.id);
}
static void material_below_use(u32 now, UI_INPUT* input) { painter_click(input, now, 5, "Edit red"); }

static void code_begin(void) {
    char path[VFS_PATH_MAX];
    static const char* const files[] = {"build.zig", "src/my_game.c", "src/enemies.c"};
    for (u32 i = 0; i < sizeof(files) / sizeof(files[0]); ++i) {
        snprintf(path, sizeof(path), "%s/%s", project_folder, files[i]);
        text_write(path, "\n");
    }
    panes_show(EDITOR_PANE_ASSETS, EDITOR_PANE_ASSETS, 0.0f);
    editor->code_files.is_old = true;
    panel_asset_browser_folder_open(editor, EDITOR_CODE_ROOT "src");
    panel_asset_browser_code_changed(editor);
}
static void code_end(void) {
    char path[VFS_PATH_MAX];
    static const char* const files[] = {"build.zig", "src/my_game.c", "src/enemies.c", "src"};
    for (u32 i = 0; i < sizeof(files) / sizeof(files[0]); ++i) {
        snprintf(path, sizeof(path), "%s/%s", project_folder, files[i]);
        if (filesystem_exists(path)) filesystem_remove(path);
    }
}

static void new_project_begin(void) {
    editor_new_project_open(editor);
    EDITOR_NEW_PROJECT* wanted = &editor->new_project;
    snprintf(wanted->name, sizeof(wanted->name), "My Game");
    snprintf(wanted->folder, sizeof(wanted->folder), ".zig-cache");
    wanted->has_zig = true;
}

static void copy_question_begin(void) {
    EDITOR_COPY_QUESTION* question = &editor->copy_question;
    question->from = darray_create(char*);
    question->to = darray_create(char*);
    question->needs = darray_create(EDITOR_COPY_NEED);
    char* from = string_duplicate("engine://materials/paving.y_material");
    char* to = string_duplicate("res://materials/paving.y_material");
    darray_push(question->from, from);
    darray_push(question->to, to);
    static const char* const needs[] = {"paving.png", "paving_NRM.png", "paving_SPEC.png"};
    for (u32 i = 0; i < sizeof(needs) / sizeof(needs[0]); ++i) {
        char path[2][64];
        snprintf(path[0], sizeof(path[0]), "engine://textures/%s", needs[i]);
        snprintf(path[1], sizeof(path[1]), "res://materials/%s", needs[i]);
        const EDITOR_COPY_NEED need = {.path = string_duplicate(path[0]), .to = string_duplicate(path[1]), .user_path = string_duplicate(from), .is_chosen = i != 1};
        darray_push(question->needs, need);
    }
    question->is_asking = true;
}

static void grid_begin(void) {
    panes_show(EDITOR_PANE_ASSETS, EDITOR_PANE_ASSETS, 0.0f);
    editor->asset_browser.is_grid = true;
    editor->asset_browser.filter = 0;
    panel_asset_browser_show(editor, "res://models/crate.obj");
}

// The rows are where the pointer finds them after a few frames.
static void crate_menu_use(u32 now, UI_INPUT* input) {
    if (now >= 5 && now < 9) painter_point_at(input, "walk.gltf", now == 6 || now == 7 ? UI_POINTER_BUTTON_RIGHT : 0);
}

// Holds the camera over a part of the crate's row: 0 its upper edge, 1 its lower one.
static void drop_hold(u32 now, UI_INPUT* input, f32 part) {
    if (now < 5) return;
    painter_point_at(input, now < 8 ? "Camera" : "Crate", now > 5 ? UI_POINTER_BUTTON_LEFT : 0);
    if (now >= 8) input->pointers[0].position.y += (part - 0.5f) * editor_sizes()->control_height;
}
static void drop_between_use(u32 now, UI_INPUT* input) { drop_hold(now, input, 0.1f); }
static void drop_into_use(u32 now, UI_INPUT* input) { drop_hold(now, input, 0.5f); }
// Left of its arrow: below the house, where the camera is already.
static void drop_same_use(u32 now, UI_INPUT* input) {
    drop_hold(now, input, 0.5f);
    if (now >= 8) input->pointers[0].position.x = 24.0f;
}

static void tree_begin(void) { panes_show(EDITOR_PANE_SCENE_TREE, EDITOR_PANE_SCENE_TREE, 0.0f); }

static void files_begin(void) {
    panes_show(EDITOR_PANE_ASSETS, EDITOR_PANE_ASSETS, 0.0f);
    editor->asset_browser.filter = 0;
    panel_asset_browser_folder_open(editor, "res://models");
}

static void folder_menu_begin(void) {
    panes_show(EDITOR_PANE_ASSETS, EDITOR_PANE_ASSETS, 0.0f);
    editor->asset_browser.filter = 0;
    panel_asset_browser_folder_open(editor, "res://models");
}
static void folder_menu_use(u32 now, UI_INPUT* input) {
    // Only in the tree: the list has what is in another folder.
    if (now >= 5 && now < 9) painter_point_at(input, "materials", now == 6 || now == 7 ? UI_POINTER_BUTTON_RIGHT : 0);
}

static void favorites_begin(void) {
    files_begin();
    asset_browser_favorite_toggle(editor, "res://scenes");
    asset_browser_favorite_toggle(editor, "res://materials/red.y_material");
}

static void folder_question_begin(void) {
    files_begin();
    editor_assets_select(editor, "res://models/crate.obj");
    panel_asset_browser_move_ask(editor);
}
static void folder_question_use(u32 now, UI_INPUT* input) { painter_click(input, now, 5, "materials"); }

static void users_begin(void) {
    files_begin();
    panel_asset_browser_users_show(editor, "res://models/crate.obj");
}

static void search_begin(void) {
    panes_show(EDITOR_PANE_ASSETS, EDITOR_PANE_ASSETS, 0.0f);
    snprintf(editor->asset_browser.search, sizeof(editor->asset_browser.search), "a");
}

static void console_begin(void) {
    panes_show(EDITOR_PANE_PROJECT, EDITOR_PANE_CONSOLE, 0.45f);
    // The folder is another one on every computer. Both, so that nothing is saved.
    snprintf(editor->project.folder, sizeof(editor->project.folder), "/home/me/projects/example");
    editor->project_saved = editor->project;
}

static void help_begin(void) { panes_show(EDITOR_PANE_HELP, EDITOR_PANE_HELP, 0.0f); }

static void anim_graph_begin(void) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/assets/animations/locomotion.y_anim_graph", project_folder);
    text_write(path, loco_graph_text);
    asset_registry_scan(resource_system_registry(), false, 0);
    panes_show(EDITOR_PANE_ANIM_GRAPH, EDITOR_PANE_ANIM_GRAPH, 0.0f);
    panel_anim_graph_open_path(editor, "res://animations/locomotion.y_anim_graph");
    if (editor->anim_graph.doc && editor->anim_graph.doc->node_count) {
        editor->anim_graph.doc->nodes[0].selected = true;
        editor->anim_graph.selected_node = 0;
    }
}
// A wire that goes around a node.
static void anim_graph_reroute_begin(void) {
    anim_graph_begin();
    ANIM_GRAPH_DOC* doc = editor->anim_graph.doc;
    if (!doc) return;
    ANIM_DOC_REROUTE reroute = {.pos = {{{doc->output_pos.x - 20.0f, doc->output_pos.y + 130.0f}}}, .selected = true};
    snprintf(reroute.from, sizeof(reroute.from), "%s", doc->output_node);
    anim_graph_doc_reroute_insert(doc, &reroute, 0);
}
static void state_graph_begin(void) {
    anim_graph_begin();
    editor->anim_graph.in_sm_view = true;
    editor->anim_graph.active_sm_node = 1;
    editor->anim_graph.needs_frame_all = true;
}
static void anim_graph_end(void) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/assets/animations/locomotion.y_anim_graph", project_folder);
    b8 removed = false;
    if (filesystem_exists(path)) {
        filesystem_remove(path);
        removed = true;
    }
    snprintf(path, sizeof(path), "%s/assets/animations", project_folder);
    if (filesystem_exists(path)) filesystem_remove(path);
    if (removed) asset_registry_scan(resource_system_registry(), false, 0);
}

#if defined(YSCRIPT_GRAPH_ENABLED) && YSCRIPT_GRAPH_ENABLED
static const char sample_yscript_text[] =
    "var speed: float = 4.0;\n"
    "\n"
    "func on_update(dt: float) {\n"
    "    if (speed > 0.0) {\n"
    "        translate(Vector3(speed * dt, 0.0, 0.0));\n"
    "    }\n"
    "}\n";

static void script_graph_begin(void) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/assets/scripts/demo.yscript", project_folder);
    text_write(path, sample_yscript_text);
    asset_registry_scan(resource_system_registry(), false, 0);
    panes_show(EDITOR_PANE_SCRIPT_GRAPH, EDITOR_PANE_SCRIPT_GRAPH, 0.0f);
    panel_script_graph_open_path(editor, "res://scripts/demo.yscript");
    if (editor->script_graph.graph && editor->script_graph.graph->node_count > 0) {
        editor->script_graph.selected_node_id = editor->script_graph.graph->nodes[0].id;
        editor->script_graph.graph->nodes[0].selected = true;
        editor->script_graph.needs_frame_all = true;
    }
}
static void script_graph_reroute_begin(void) {
    script_graph_begin();
    YSCRIPT_GRAPH* graph = editor->script_graph.graph;
    b8 has_flow = false;
    for (u32 i = 0; graph && i < graph->link_count; ++i) {
        const YSGRAPH_LINK link = graph->links[i];
        const i32 from = yscript_graph_node_find(graph, link.from_node), to = yscript_graph_node_find(graph, link.to_node);
        if (from < 0 || to < 0 || (link.is_flow && has_flow) || (!link.is_flow && graph->reroute_count > has_flow)) continue;
        const Vector2 a = graph->nodes[from].pos, b = graph->nodes[to].pos;
        yscript_graph_reroute_insert(graph, &link, 0, (Vector2){{{b.x - 30.0f, link.is_flow ? a.y - 40.0f : (a.y + b.y) * 0.5f}}});
        graph->reroutes[graph->reroute_count - 1].selected = link.is_flow;
        has_flow |= link.is_flow;
    }
}
static void script_graph_far_begin(void) {
    script_graph_begin();
    editor->script_graph.needs_frame_all = false;
    editor->script_graph.graph_ui.zoom = 0.2f;
    editor->script_graph.graph_ui.pan = (Vector2){{{160.0f, 120.0f}}};
}
static void script_graph_arrange_begin(void) {
    script_graph_begin();
    editor->script_graph.is_asking_arrange = true;
}
static void script_graph_add_menu_begin(void) {
    script_graph_begin();
    editor->script_graph.add_menu_requested = true;
    editor->script_graph.add_menu_pos = (Vector2){{{420.0f, 120.0f}}};
}
static const char code_text[] =
    "# Walks back and forth, and turns at the ends.\n"
    "@export var speed: float = 4.0;\n"
    "var direction: float = 1.0;\n"
    "const LIMIT: float = 10.0;\n"
    "\n"
    "func turned(x: float) -> bool {\n"
    "    return abs(x) > LIMIT;\n"
    "}\n"
    "\n"
    "func on_update(dt: float) {\n"
    "    var x: float = position.x + speed * direction * dt;\n"
    "    if (turned(x)) {\n"
    "        direction = -direction;\n"
    "        print(\"turned\");\n"
    "    } else {\n"
    "        translate(Vector3(speed * direction * dt, 0.0, 0.0));\n"
    "    }\n"
    "    \n"
    "}\n";

static void script_code_begin(void) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/assets/scripts/demo.yscript", project_folder);
    text_write(path, code_text);
    asset_registry_scan(resource_system_registry(), false, 0);
    panel_script_graph_open_path(editor, "res://scripts/demo.yscript");
    panes_show(EDITOR_PANE_SCRIPT_CODE, EDITOR_PANE_SCRIPT_CODE, 0.0f);
    if (editor->script_graph.graph) yscript_graph_breakpoint_toggle_line(editor->script_graph.graph, 13U);
}
static void script_code_caret_set(const char* before) {
    const char* at = strstr(editor->script_graph.code_buf, before);
    if (!at) return;
    editor->script_graph.code.pending_caret_offset = editor->script_graph.code.pending_anchor_offset = (u32)(at - editor->script_graph.code_buf);
    editor->script_graph.code.has_pending_caret = true;
}
static void script_code_use(u32 now, UI_INPUT* input) {
    (void)input;
    if (now == 3) script_code_caret_set("direction = -");
}
static void script_code_complete_use(u32 now, UI_INPUT* input) {
    (void)input;
    if (now == 3) {
        script_code_caret_set("    \n}");
        editor->script_graph.code.pending_caret_offset += 4;
        editor->script_graph.code.pending_anchor_offset += 4;
    }
    if (now == 7) ui_event_char('s');
    if (now == 8) ui_event_key(UI_KEY_DOWN, 0);
}
static void script_code_find_use(u32 now, UI_INPUT* input) {
    (void)input;
    if (now == 3) script_code_caret_set("direction * dt;");
    if (now == 5) ui_event_key(UI_KEY_R, UI_MODIFIER_SHORTCUT);
    if (now == 7) ui_event_paste("direction", 9);
}
static void script_graph_end(void) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/assets/scripts/demo.yscript", project_folder);
    b8 removed = false;
    if (filesystem_exists(path)) {
        filesystem_remove(path);
        removed = true;
    }
    snprintf(path, sizeof(path), "%s/assets/scripts", project_folder);
    if (filesystem_exists(path)) filesystem_remove(path);
    if (removed) asset_registry_scan(resource_system_registry(), false, 0);
}
#endif

static void export_begin(void) {
    panes_show(EDITOR_PANE_EXPORT, EDITOR_PANE_EXPORT, 0.0f);
    PANEL_EXPORT_STATE* state = &editor->export_panel;
    state->selected_target = EXPORT_TARGET_ANDROID;
    state->status_scanned = true;
    state->template_found[EXPORT_TARGET_LINUX] = true;
    snprintf(state->template_paths[EXPORT_TARGET_LINUX], VFS_PATH_MAX, "templates/linux/ywmaa-template-linux");
    state->template_found[EXPORT_TARGET_ANDROID] = true;
    snprintf(state->template_paths[EXPORT_TARGET_ANDROID], VFS_PATH_MAX, "templates/android/ywmaa-template-android.apk");
    state->zig_found = false;
    state->has_manifest = true;
    state->manifest_target = EXPORT_TARGET_ANDROID;
    state->manifest = (LEVEL_MEMORY_MANIFEST){
        .version = LEVEL_MEMORY_MANIFEST_VERSION,
        .target = ASSET_TARGET_ANDROID,
        .level_cpu_bytes = 2 * 1024 * 1024,
        .scene_ecs_bytes = 512 * 1024,
        .shared_cpu_bytes = 256 * 1024,
        .level_scratch_peak_bytes = 4 * 1024 * 1024,
        .gpu_texture_bytes = 24 * 1024 * 1024,
        .gpu_vertex_bytes = 3 * 1024 * 1024,
        .gpu_index_bytes = 1 * 1024 * 1024,
        .level_vram_bytes = 28 * 1024 * 1024,
        .unique_asset_count = 18,
        .geometry_count = 12,
        .light_count = 2,
    };
    snprintf(state->manifest.scene_path, VFS_PATH_MAX, MAIN);
    state->preflight = (LEVEL_PREFLIGHT_RESULT){.ok = true, .cpu_ok = true, .vram_ok = true, .slots_ok = true};
}

static void help_search_use(u32 now, UI_INPUT* input) {
    (void)input;
    if (now == 5) snprintf(editor->help.search, sizeof(editor->help.search), "world");  // the first page has been opened
}

static void profiler_begin(void) {
    panes_show(EDITOR_PANE_PROFILER, EDITOR_PANE_PROFILER, 0.0f);
    PANEL_PROFILER_STATE* state = &editor->profiler;
    state->paused = true;
    snprintf(state->machine, sizeof(state->machine), "CPU: 8 cores (8P + 0E, Uniform, clusters=1) | Frame: 3 | I/O: 1 | Render: 1-frame");
    snprintf(state->frames, sizeof(state->frames), "FPS: 60.0 | avg 16.60 p50 16.50 p95 17.10 p99 18.00 ms | Idle Park 71.0%%");
    static const char* const names[] = {"Main", "Render", "Worker 0", "I/O 0"};
    state->snapshot = (THREAD_PROFILER_SNAPSHOT){.active_track_count = 4, .history_count = THREAD_PROFILER_HISTORY_FRAMES};
    for (u32 i = 0; i < 4; ++i) {
        THREAD_TRACK_SNAPSHOT* track = &state->snapshot.tracks[i];
        *track = (THREAD_TRACK_SNAPSHOT){.track_id = i, .kind = (E_THREAD_TRACK_KIND)(i + 1), .core_class = CPU_CORE_CLASS_PERFORMANCE, .active = true, .busy_ms = 4.0f - (f32)i,
                                         .util_pct = 60.0f - (f32)i * 15.0f, .park_pct = 40.0f + (f32)i * 15.0f, .jobs_last_frame = i * 12};
        snprintf(track->name, sizeof(track->name), "%s", names[i]);
        for (u32 k = 0; k < THREAD_PROFILER_HISTORY_FRAMES; ++k) track->util_history[k] = (f32)((k * (7 + i) + i * 20) % 90);
    }
}

static void view_menu_use(u32 now, UI_INPUT* input) {
    painter_click(input, now, 5, "View");
    painter_click(input, now, 15, "Theme");
    if (now > 20) painter_point_at(input, "Like Blender", 0);
}
static void density_menu_use(u32 now, UI_INPUT* input) {
    painter_click(input, now, 5, "View");
    painter_click(input, now, 15, "Density");
    if (now > 20) painter_point_at(input, "Touch, for Fingers", 0);
}
static void edit_menu_use(u32 now, UI_INPUT* input) { painter_click(input, now, 5, "Edit"); }

static void row_menu_use(u32 now, UI_INPUT* input) {
    if (now >= 5 && now < 9) painter_point_at(input, "House", now == 6 || now == 7 ? UI_POINTER_BUTTON_RIGHT : 0);
}

static void delete_begin(void) {
    model_begin();
    panel_asset_browser_delete_ask(editor);
}

static void twins_use(u32 now, UI_INPUT* input) {
    (void)input;
    if (now != 5) return;
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    const ASSET_TWINS twins = {.paths = {string_duplicate("res://materials/red.y_material"), string_duplicate("res://materials/red (copy).y_material")}, .renewed = 1};
    darray_push(state->twins, twins);
    state->conflict_count = 1;
    state->is_asking_twins = true;
}

static void unsaved_use(u32 now, UI_INPUT* input) {
    (void)input;
    if (now != 5) return;
    editor->scene_io.is_touched = true;
    editor_request(editor, EDITOR_REQUEST_SCENE_CLOSE, 0);
}

static void rename_use(u32 now, UI_INPUT* input) {
    (void)input;
    if (now == 5) panel_scene_tree_rename_begin(&editor->edit, &editor->scene_tree_panel, editor->edit.selection.primary);
}

static void start_help_begin(void) { editor->help.is_on_start_screen = true; }

//START Without the editor
static LEVEL_BUILDER_STATE level_builder;

static void level_builder_build(void) { game_level_builder_build(&level_builder, game_tree, (struct Camera*)&level_builder); }  // The camera is only needed for a press.
static void level_builder_begin(void) { level_builder.open = true; }
static void level_builder_use(u32 now, UI_INPUT* input) {
    (void)input;
    if (now == 3) edit_selection_set(&level_builder.edit, named("Lamp"));
}

// Two of each in the same box: a scene tree with everything and one that is only for looking, and two inspectors.
static EDIT_CONTEXT twice_edit;
static PANEL_SCENE_TREE_STATE twice_trees[2];
static PANEL_INSPECTOR_STATE twice_inspectors[2];

static b8 twice_shows_component(EDIT_CONTEXT* edit, COMPONENT_ID component, void* user) {
    (void)user;
    return component == edit->tree->transform;
}

static void twice_begin(void) {
    edit_context_open(&twice_edit, game_tree, game_root, false);
    edit_selection_set(&twice_edit, named("Crate"));
    for (u32 i = 0; i < 2; ++i) {
        panel_scene_tree_init(&twice_trees[i]);
        panel_inspector_init(&twice_inspectors[i]);
    }
}

static void twice_build(void) {
    const PANEL_SCENE_TREE_CONFIG trees[] = {{.key = "all"}, {.key = "look", .is_readonly = true}};
    const PANEL_INSPECTOR_CONFIG inspectors[] = {{.key = "place", .shows_component = twice_shows_component, .has_no_add = true, .has_no_remove = true}, {.key = "look", .is_readonly = true}};
    UI_BOX* row = ui_row_begin("row");
    row->size[UI_AXIS_X] = row->size[UI_AXIS_Y] = UI_GROW(1);
    row->style.background = ui_theme_get()->panel_background;
    for (u32 i = 0; i < 2; ++i) panel_scene_tree_build(&twice_edit, &twice_trees[i], &trees[i]);
    for (u32 i = 0; i < 2; ++i) panel_inspector_build(&twice_edit, &twice_inspectors[i], &inspectors[i]);
    ui_row_end();
    for (u32 i = 0; i < 2; ++i) panel_inspector_popups_build(&twice_edit, &twice_inspectors[i], &inspectors[i]);
}

static void alone_begin(void) {
    game_tree = scene_tree_create(&(SCENE_TREE_CONFIG){0});
    game_root = scene_file_load(game_tree, MAIN, ENTITY_HANDLE_INVALID);
    scene_tree_update(game_tree);
    if (!entity_handle_is_valid(game_root)) {
        printf("  The scene couldn't be loaded.\n");
        painter_problems++;
    }
    screen->begin();
}

static void alone_end(void) {
    game_level_builder_destroy(&level_builder);
    level_builder = (LEVEL_BUILDER_STATE){0};
    edit_context_destroy(&twice_edit);
    for (u32 i = 0; i < 2; ++i) {
        panel_scene_tree_destroy(&twice_trees[i]);
        panel_inspector_destroy(&twice_inspectors[i]);
    }
    memset(twice_trees, 0, sizeof(twice_trees));
    memset(twice_inspectors, 0, sizeof(twice_inspectors));
    scene_tree_destroy(game_tree);
    game_tree = 0;
    work_wait();
}

// Compact is a theme that has no sizes of its own, as most programs have it. EDITOR_THEME_LIGHT: a light one with another color.
static UI_THEME alone_theme(void) {
    UI_THEME theme = screen->theme == EDITOR_THEME_LIGHT ? ui_theme_default_light() : ui_theme_default_dark();
    if (screen->theme == EDITOR_THEME_LIGHT) theme.accent = theme.accent_hot = theme.accent_active = (Color){{{0.75f, 0.25f, 0.1f, 1.0f}}};
    if (screen->density == EDITOR_DENSITY_TOUCH) ui_theme_density_set(&theme, UI_DENSITY_TOUCH);
    return theme;
}
//END Without the editor

#define COMPACT EDITOR_DENSITY_COMPACT
#define TOUCH EDITOR_DENSITY_TOUCH
static const SCREEN screens[] = {
    {"scene-compact", 1280, 760, COMPACT, scene_begin},
    {"scene-touch", 1366, 1024, TOUCH, scene_begin},
    {"scene-light-compact", 1280, 760, COMPACT, scene_begin, .theme = EDITOR_THEME_LIGHT},
    {"scene-light-touch", 1366, 1024, TOUCH, scene_begin, .theme = EDITOR_THEME_LIGHT},
    {"scene-ywmaa-compact", 1280, 760, COMPACT, scene_begin, .theme = EDITOR_THEME_YWMAA},
    {"scene-cyberpunk-compact", 1280, 760, COMPACT, scene_begin, .theme = EDITOR_THEME_CYBERPUNK},
    {"scene-cyberpunk-touch", 1366, 1024, TOUCH, scene_begin, .theme = EDITOR_THEME_CYBERPUNK},
    {"scene-unreal-compact", 1280, 760, COMPACT, scene_begin, .theme = EDITOR_THEME_UNREAL},
    {"scene-unreal-touch", 1366, 1024, TOUCH, scene_begin, .theme = EDITOR_THEME_UNREAL},
    {"scene-blender-compact", 1280, 760, COMPACT, scene_begin, .theme = EDITOR_THEME_BLENDER},
    {"scene-godot-compact", 1280, 760, COMPACT, scene_begin, .theme = EDITOR_THEME_GODOT},
    {"scene-godot-touch", 1366, 1024, TOUCH, scene_begin, .theme = EDITOR_THEME_GODOT},
    {"scene-blender-touch", 1366, 1024, TOUCH, scene_begin, .theme = EDITOR_THEME_BLENDER},
    {"scene-right-to-left-compact", 1280, 760, COMPACT, scene_begin, .is_rtl = true},
    {"scene-right-to-left-touch", 1366, 1024, TOUCH, scene_begin, .is_rtl = true},
    {"scene-150-compact", 860, 560, COMPACT, scene_begin, .scale = 1.5f},
    {"scene-tabs-compact", 620, 200, COMPACT, scene_tabs_begin},
    {"scene-tabs-touch", 700, 300, TOUCH, scene_tabs_begin},
    {"instance-compact", 700, 460, COMPACT, scene_instance_begin},
    {"instance-touch", 860, 760, TOUCH, scene_instance_begin},
    {"rename-compact", 1280, 500, COMPACT, scene_begin, rename_use},
    {"rename-touch", 1280, 700, TOUCH, scene_begin, rename_use},
    {"drop-between-compact", 360, 340, COMPACT, tree_begin, drop_between_use, .theme = EDITOR_THEME_GODOT},
    {"drop-same-compact", 360, 340, COMPACT, tree_begin, drop_same_use, .theme = EDITOR_THEME_LIGHT},
    {"drop-into-compact", 360, 340, COMPACT, tree_begin, drop_into_use},
    {"inspector-compact", 380, 900, COMPACT, inspector_begin},
    {"inspector-touch", 480, 1900, TOUCH, inspector_begin},
    {"model-compact", 960, 640, COMPACT, model_begin},
    {"model-touch", 1280, 1100, TOUCH, model_begin},
    {"events-compact", 420, 640, COMPACT, events_begin, events_use},
    {"events-touch", 560, 1000, TOUCH, events_begin, events_use},
    {"material-compact", 400, 960, COMPACT, material_begin},
    {"material-blender-compact", 400, 960, COMPACT, material_begin, .theme = EDITOR_THEME_BLENDER},
    {"material-touch", 520, 1500, TOUCH, material_begin},
    {"material-color-compact", 760, 640, COMPACT, material_begin, material_use},
    {"material-below-compact", 400, 960, COMPACT, material_below_begin, material_below_use},
    {"code-compact", 700, 260, COMPACT, code_begin},
    {"code-touch", 1000, 460, TOUCH, code_begin},
    {"grid-compact", 700, 300, COMPACT, grid_begin},
    {"grid-touch", 1000, 460, TOUCH, grid_begin},
    {"favorites-compact", 340, 680, COMPACT, favorites_begin, .theme = EDITOR_THEME_GODOT},
    {"favorites-touch", 480, 1100, TOUCH, favorites_begin},
    {"menu-asset-compact", 700, 480, COMPACT, files_begin, crate_menu_use},
    {"menu-folder-touch", 900, 900, TOUCH, folder_menu_begin, folder_menu_use},
    {"question-folder-compact", 700, 420, COMPACT, folder_question_begin, folder_question_use},
    {"question-folder-touch", 900, 720, TOUCH, folder_question_begin, folder_question_use},
    {"question-users-compact", 700, 300, COMPACT, users_begin},
    {"search-compact", 700, 260, COMPACT, search_begin},
    {"search-touch", 560, 500, TOUCH, search_begin},
    {"project-console-compact", 900, 380, COMPACT, console_begin},
    {"project-console-touch", 1200, 640, TOUCH, console_begin},
    {"help-compact", 760, 760, COMPACT, help_begin},
    {"help-touch", 900, 1000, TOUCH, help_begin},
    {"export-compact", 820, 880, COMPACT, export_begin},
    {"export-touch", 960, 1460, TOUCH, export_begin},
    {"anim-graph-compact", 1100, 680, COMPACT, anim_graph_begin},
    {"anim-graph-touch", 1280, 860, TOUCH, anim_graph_begin},
#if defined(YSCRIPT_GRAPH_ENABLED) && YSCRIPT_GRAPH_ENABLED
    {"script-graph-compact", 1100, 680, COMPACT, script_graph_begin},
    {"script-graph-touch", 1280, 860, TOUCH, script_graph_begin},
    {"script-graph-unreal-compact", 1280, 760, COMPACT, script_graph_begin, .theme = EDITOR_THEME_UNREAL},
    {"anim-graph-unreal-compact", 1280, 760, COMPACT, anim_graph_begin, .theme = EDITOR_THEME_UNREAL},
    {"state-graph-unreal-compact", 1280, 760, COMPACT, state_graph_begin, .theme = EDITOR_THEME_UNREAL},
    {"script-graph-blender-compact", 1280, 760, COMPACT, script_graph_begin, .theme = EDITOR_THEME_BLENDER},
    {"anim-graph-blender-compact", 1280, 760, COMPACT, anim_graph_begin, .theme = EDITOR_THEME_BLENDER},
    {"state-graph-blender-compact", 1280, 760, COMPACT, state_graph_begin, .theme = EDITOR_THEME_BLENDER},
    {"script-graph-godot-compact", 1280, 760, COMPACT, script_graph_begin, .theme = EDITOR_THEME_GODOT},
    {"anim-graph-godot-compact", 1280, 760, COMPACT, anim_graph_begin, .theme = EDITOR_THEME_GODOT},
    {"state-graph-godot-compact", 1280, 760, COMPACT, state_graph_begin, .theme = EDITOR_THEME_GODOT},
    {"script-graph-light-compact", 1280, 760, COMPACT, script_graph_begin, .theme = EDITOR_THEME_LIGHT},
    {"anim-graph-light-compact", 1280, 760, COMPACT, anim_graph_begin, .theme = EDITOR_THEME_LIGHT},
    {"state-graph-light-compact", 1280, 760, COMPACT, state_graph_begin, .theme = EDITOR_THEME_LIGHT},
    {"script-graph-cyberpunk-compact", 1280, 760, COMPACT, script_graph_begin, .theme = EDITOR_THEME_CYBERPUNK},
    {"script-graph-reroute-compact", 1280, 760, COMPACT, script_graph_reroute_begin, .theme = EDITOR_THEME_BLENDER},
    {"anim-graph-reroute-compact", 1280, 760, COMPACT, anim_graph_reroute_begin, .theme = EDITOR_THEME_UNREAL},
    {"script-graph-far-compact", 1280, 760, COMPACT, script_graph_far_begin},
    {"script-graph-arrange-compact", 1280, 760, COMPACT, script_graph_arrange_begin},
    {"script-graph-add-menu-compact", 1280, 760, COMPACT, script_graph_add_menu_begin, .theme = EDITOR_THEME_UNREAL},
#endif
#if defined(YSCRIPT_GRAPH_ENABLED) && YSCRIPT_GRAPH_ENABLED
    {"script-code-compact", 1100, 680, COMPACT, script_code_begin, script_code_use},
    {"script-code-touch", 1280, 860, TOUCH, script_code_begin, script_code_complete_use},
    {"script-code-unreal-compact", 900, 600, COMPACT, script_code_begin, script_code_complete_use, .theme = EDITOR_THEME_UNREAL},
    {"script-code-blender-compact", 900, 600, COMPACT, script_code_begin, script_code_complete_use, .theme = EDITOR_THEME_BLENDER},
    {"script-code-godot-compact", 900, 600, COMPACT, script_code_begin, script_code_complete_use, .theme = EDITOR_THEME_GODOT},
    {"script-code-light-compact", 900, 600, COMPACT, script_code_begin, script_code_find_use, .theme = EDITOR_THEME_LIGHT},
    {"script-code-cyberpunk-compact", 900, 600, COMPACT, script_code_begin, script_code_find_use, .theme = EDITOR_THEME_CYBERPUNK},
#endif
    {"help-search-compact", 620, 240, COMPACT, help_begin, help_search_use},
    {"help-search-touch", 700, 340, TOUCH, help_begin, help_search_use},
    {"profiler-compact", 640, 480, COMPACT, profiler_begin},
    {"profiler-touch", 800, 640, TOUCH, profiler_begin},
    {"profiler-light-compact", 640, 480, COMPACT, profiler_begin, .theme = EDITOR_THEME_LIGHT},
    {"menu-theme-compact", 760, 460, COMPACT, 0, view_menu_use},
    {"menu-density-touch", 900, 860, TOUCH, 0, density_menu_use},
    {"menu-edit-compact", 560, 400, COMPACT, scene_begin, edit_menu_use},
    {"menu-row-touch", 1000, 900, TOUCH, 0, row_menu_use},
    {"question-new-project-compact", 800, 460, COMPACT, new_project_begin},
    {"question-new-project-touch", 900, 640, TOUCH, new_project_begin},
    {"question-copy-compact", 800, 460, COMPACT, copy_question_begin},
    {"question-copy-touch", 900, 640, TOUCH, copy_question_begin},
    {"question-delete-compact", 800, 420, COMPACT, delete_begin},
    {"question-delete-touch", 900, 560, TOUCH, delete_begin},
    {"question-twins-compact", 960, 560, COMPACT, grid_begin, twins_use},
    {"question-twins-touch", 1000, 700, TOUCH, grid_begin, twins_use},
    {"question-unsaved-compact", 800, 420, COMPACT, 0, unsaved_use},
    {"question-unsaved-touch", 900, 760, TOUCH, 0, unsaved_use},
    {"start-compact", 700, 300, COMPACT, .has_no_project = true},
    {"start-touch", 800, 400, TOUCH, .has_no_project = true},
    {"start-help-compact", 700, 420, COMPACT, start_help_begin, .has_no_project = true},
    {"in-game-compact", 1280, 760, COMPACT, .is_in_game = true},
    {"in-game-touch", 1366, 1024, TOUCH, .is_in_game = true, .theme = EDITOR_THEME_YWMAA},
    {"level-builder-compact", 980, 640, COMPACT, level_builder_begin, level_builder_use, .build = level_builder_build},
    {"level-builder-touch", 980, 640, TOUCH, level_builder_begin, level_builder_use, .build = level_builder_build},
    {"panes-twice-compact", 1280, 560, COMPACT, twice_begin, .theme = EDITOR_THEME_LIGHT, .build = twice_build},
    {"panes-twice-touch", 1600, 900, TOUCH, twice_begin, .theme = EDITOR_THEME_LIGHT, .build = twice_build},
};
//END The screens

//START A game around the editor
// Its UI with its own theme, on the right half, and before and after the editor's.
static void game_part_build(const char* key, f32 y) {
    static b8 is_on = true;
    static f32 volume = 0.6f;
    static i32 chosen = 1;
    static const char* const names[] = {"Easy", "Normal", "Hard"};
    ui_push_id_str(key);
    UI_BOX* panel = ui_panel_begin("panel", 0);
    panel->flags |= UI_BOX_FLAG_FLOATING;
    panel->layout.float_offset = (Vector2){{{(f32)screen->width * 0.6f, y}}};
    panel->size[UI_AXIS_X] = UI_FIXED((f32)screen->width * 0.3f);
    ui_label("The Game");
    ui_button("New Game");
    ui_checkbox("Subtitles", &is_on);
    ui_slider("Volume", &volume, 0.0f, 1.0f);
    ui_dropdown("Difficulty", &chosen, names, 3);
    ui_label("It keeps its own theme.")->style.text_color = ui_theme_get()->text_muted;
    ui_panel_end();
    ui_pop_id();
}
//END A game around the editor

//START For main.zig
// Only what gui_* and the editor ask: there is no window.
static b8 plugin_init(UI_PLUGIN* self, const UI_HOST_API* api, const void* config) { (void)self; (void)api; (void)config; return true; }
static void plugin_end(UI_PLUGIN* self) { (void)self; }
static void plugin_frame_begin(UI_PLUGIN* self, const UI_FRAME_INPUT* input) { (void)self; (void)input; }
static u32 plugin_wants(UI_PLUGIN* self) { (void)self; return 0; }
static b8 plugin_contains_point(UI_PLUGIN* self, Vector2 point) { (void)self; (void)point; return false; }

static void* host_allocate(u64 size) {
    void* memory = yallocate_aligned(size, 16, MEMORY_TAG_UI);
    yzero_memory(memory, size);
    return memory;
}
static void host_free(void* memory) { if (memory) yfree(memory); }

static UI_HOST host;

const char* screens_step(void) { return "editor-pictures"; }

void screens_start(const u8* text_font, u64 text_font_size, const u8* icon_font, u64 icon_font_size, u32 part) {
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0})) printf("  No memory.\n");
    painter_start(text_font, text_font_size, icon_font, icon_font_size);
    snprintf(folder, sizeof(folder), FOLDER "/%u", part);
    filesystem_list(folder, remove_entry, folder);
    project_folder = at("/project");
    local_path = at("/project/.ywmaa/local.cfg");
    b8 ok = yname_system_init() && text_write(at("/project/assets/scenes/level.y_scene"), main_text) && text_write(at("/project/assets/scenes/lamp.y_scene"), lamp_text) &&
            text_write(at("/project/assets/models/crate.obj"), crate_text) && text_write(at("/project/assets/models/crate.obj.import"), crate_import) &&
            text_write(at("/project/assets/models/crate.mtl"), "newmtl Wood\nKd 1 0 0\nnewmtl Iron\nKd 0.5 0.5 0.5\n") && text_write(at("/project/assets/materials/red.y_material"), red_text) &&
            text_write(at("/project/assets/models/walk.gltf"), walk_text) && text_write(at("/project/assets/models/walk.gltf.import"), walk_import) &&
            text_write(at("/project/project.yproj"), "!version = 1\nid = \"31111111-0000-4000-8000-000000000009\"\nname = \"Example\"\nengine_version = \"0.1.0\"\n\n[ext_resource]\n"
                                                        "1 = { id = \"31111111-0000-4000-8000-000000000001\", path = \"" MAIN "\" }\n\n[app]\nentry_scene = @ext(1)\nrenderer = \"VULKAN\"\n");
    ok = ok && vfs_mount("user", at("/user"), false) && vfs_mount("cache", at("/cache"), false);
    ok = ok && system_start(event_system_init, 0) && system_start(resource_system_init, &(RESOURCE_SYSTEM_CONFIG){.max_loader_count = 16, .asset_base_path = at("/project/assets")}) &&
         system_start(job_system_init, &(JOB_SYSTEM_CONFIG){.frame_worker_count = 1, .io_worker_count = 1}) && system_start(asset_system_init, 0);
    const UI_PLUGIN plugin = {.api_version = UI_PLUGIN_API_VERSION, .name = "ywmaa_ui", .init = plugin_init, .shutdown = plugin_end, .frame_begin = plugin_frame_begin, .frame_end = plugin_end,
                              .wants = plugin_wants, .contains_point = plugin_contains_point, .common = ui_common_widgets_get()};
    ok = ok && ui_host_create(&(UI_HOST_API){.allocate = host_allocate, .free = host_free}, &host);
    ui_host_set_current(&host);
    if (!ok || !ui_host_plugin_add(&plugin, 0, 0)) {
        printf("  The project in " FOLDER " couldn't be made.\n");
        painter_problems++;
    }
}

static PAINTER_SCREEN painter_screen(u32 index, void (*build)(void)) {
    const SCREEN* s = &screens[index];
    return (PAINTER_SCREEN){.width = s->width, .height = s->height, .scale = s->scale, .build = build, .use = s->use, .max_boxes = 8192, .is_touch = s->density == TOUCH && build};
}

u32 screens_count(void) { return sizeof(screens) / sizeof(screens[0]); }
const char* screens_name(u32 index) { return screens[index].name; }
void screens_size(u32 index, u32* out_width, u32* out_height) {
    const PAINTER_SCREEN paints = painter_screen(index, 0);
    painter_size(&paints, out_width, out_height);
}

static void screen_build(void) {
    host.in_frame = true;
    if (screen->is_in_game) game_part_build("before", 40.0f);
    if (editor) editor_build(editor);
    if (screen->build) screen->build();
    if (screen->is_in_game) game_part_build("after", 380.0f);
    host.in_frame = false;
    work_wait();  // what it asked for, such as the size of a model, is there in the next frame
}

static void editor_begin(void) {
    // Read when it starts, as in a program.
    const EDITOR_SETTINGS settings = {.theme = screen->theme ? screen->theme : EDITOR_THEME_DARK, .density = screen->density, .idle_rendering = true};
    editor_settings_save("user://editor.cfg", &settings);
    filesystem_remove(local_path);
    editor = editor_create(&(EDITOR_CONFIG){.project = screen->has_no_project ? 0 : project_folder, .is_embedded = screen->is_in_game});
    work_wait();
    if (screen->is_in_game) {
        game_tree = scene_tree_create(&(SCENE_TREE_CONFIG){0});
        const ENTITY_HANDLE root = scene_file_load(game_tree, MAIN, ENTITY_HANDLE_INVALID);
        scene_tree_update(game_tree);
        editor_scene_set(editor, game_tree);
        editor_active_set(editor, true);
        edit_selection_set(&editor->edit, root);
    }
    // What went wrong until now, and then what is the same every time.
    if (editor->console.first_error[0]) {
        printf("  %s\n", editor->console.first_error);
        painter_problems++;
    }
    editor_console_destroy(&editor->console);
    editor_console_create(&editor->console);
    editor->console.first = editor->console.count = 0;
    editor_console_line_add(&editor->console, LOG_LEVEL_INFO, "[INFO]: Opened the project 'Example'.");
    editor_console_line_add(&editor->console, LOG_LEVEL_WARNING, "[WARN]: The model 'crate.obj' has no normals.");
    editor_console_line_add(&editor->console, LOG_LEVEL_ERROR, "[ERROR]: The scene 'door.y_scene' can't be read: line 12.");
    editor_console_line_add(&editor->console, LOG_LEVEL_DEBUG, "[DEBUG]: 3 assets were imported.");
    PANEL_HELP_STATE* help = &editor->help;
    help->code_font = INVALID_ID;  // the other one: there is only one here
    help->book.pages = darray_create(HELP_PAGE);
    for (u32 i = 0; i < sizeof(help_texts) / sizeof(help_texts[0]); ++i) {
        HELP_PAGE page = {0};
        snprintf(page.name, sizeof(page.name), "%s", help_texts[i][0]);
        help_doc_parse(help_texts[i][1], strlen(help_texts[i][1]), &page.doc);
        help_doc_plain(&page.doc, page.doc.blocks[0].text, page.title, sizeof(page.title));
        darray_push(help->book.pages, page);
    }
    help->book.project_first = (u32)darray_length(help->book.pages);
    if (screen->begin) screen->begin();
}

static void editor_end(void) {
    if (screen->is_in_game) {
        editor_scene_set(editor, 0);
        scene_tree_destroy(game_tree);
        game_tree = 0;
    }
    if (editor->has_project) editor->project = editor->project_saved;
    editor_destroy(editor);
    editor = 0;
    code_end();
    anim_graph_end();
#if defined(YSCRIPT_GRAPH_ENABLED) && YSCRIPT_GRAPH_ENABLED
    script_graph_end();
#endif
    work_wait();
}

// Everything beside the editor has to be as without it.
static void game_check(u32 index, const u8* rgba) {
    u32 width, height;
    screens_size(index, &width, &height);
    u8* alone = yallocate_aligned((u64)width * height * 4, 8, MEMORY_TAG_UI);
    const PAINTER_SCREEN paints = painter_screen(index, screen_build);
    EDITOR* with = editor;
    editor = 0;
    PAINTER_SCREEN game_only = paints;
    game_only.is_touch = false;
    painter_draw(&game_only, alone);
    editor = with;
    const u32 left = screen->width * 6 / 10;
    u32 different = 0;
    for (u32 y = 0; y < height; ++y) different += memcmp(alone + ((u64)y * width + left) * 4, rgba + ((u64)y * width + left) * 4, (u64)(width - left) * 4) != 0;
    if (different) {
        printf("  The editor changes %u lines of the game's own UI.\n", different);
        painter_problems++;
    }
    yfree(alone);
}

// Only whether fingers can press everything. The numbers in the Memory window are other ones each time, and the menu of components
// is longer after each new one, so there are no pictures of them.
static void more_check(u32 index, void (*use)(u32 now, UI_INPUT* input)) {
    u32 width, height;
    screens_size(index, &width, &height);
    u8* rgba = yallocate_aligned((u64)width * height * 4, 8, MEMORY_TAG_UI);
    PAINTER_SCREEN paints = painter_screen(index, screen_build);
    paints.use = use;
    painter_draw(&paints, rgba);
    yfree(rgba);
}

b8 screens_draw(u32 index, u8* rgba) {
    screen = &screens[index];
    painter_problems = 0;
    const UI_THEME game_theme = screen->build ? alone_theme() : ui_theme_default_dark();
    ui_theme_set(&game_theme);
    ui_direction_set(screen->is_rtl ? UI_DIRECTION_RTL : UI_DIRECTION_LTR);
    if (screen->build) alone_begin();
    else editor_begin();
    PAINTER_SCREEN paints = painter_screen(index, screen_build);
    if (screen->is_in_game) paints.is_touch = false;  // the game's own buttons aren't as large
    painter_draw(&paints, rgba);
    if (screen->is_in_game) game_check(index, rgba);
    if (screen->density == TOUCH && screen->begin == events_begin) {
        editor->memory_overlay.open = true;
        more_check(index, 0);
        editor->memory_overlay.open = false;
        edit_selection_set(&editor->edit, named("House"));
        more_check(index, add_component_use);
    }
    if (screen->build) alone_end();
    else editor_end();
    return painter_problems == 0;
}
//END For main.zig
