#pragma once
// The editor (docs/roadmap-editor.md): a menu bar and panes that can be docked, built with ywmaa_ui. It runs as a program of
// its own (editor/), and inside a game (-Deditor=true), where the game goes on next to it.
//
//     EDITOR* editor = editor_create(&(EDITOR_CONFIG){.project = "/home/me/my_game"});
//     ...
//     editor_build(editor);     // every frame, with the rest of the UI
//     ...
//     editor_destroy(editor);   // saves what isn't yet
//
// What belongs to this computer isn't in the project's file: the layout is in .ywmaa/local.cfg of the project, and the theme and
// the last project in user://editor.cfg. Inside a game that file is in the game's own folder.

#include <defines.h>
#include <core/project.h>

struct Camera;
struct RENDER_SCENE;
struct SCENE_TREE;

typedef struct EDITOR EDITOR;

typedef struct EDITOR_CONFIG {
    /** @brief The project to open, a folder or a .yproj file. 0 or "": the last one, or none. */
    const char* project;
    /**
     * @brief It is a part of a running game: it covers only a side of the window, leaves res:// and idle rendering to the
     * game, and can't open another project. It has a theme and sizes of its own, and the game's UI keeps those of the game.
     */
    b8 is_embedded;
    /**
     * @brief Where the scene is drawn: one for the editor alone, for its Viewport pane, or the game's. It has to outlive the
     * editor. 0: the scene can only be edited in the other panes.
     */
    struct RENDER_SCENE* render_scene;
    /** @brief The game's, in whose view entities can be picked and moved. Only inside a game. */
    struct Camera* camera;
    /**
     * @brief The program that plays projects, with its full path: `<program> --run <project>`. 0 or "": there is no Play. It isn't
     * there inside a game either.
     */
    const char* program;
} EDITOR_CONFIG;

EDITOR* editor_create(const EDITOR_CONFIG* config);
/** @brief Saves the project and the layout if they changed. Can be 0. */
void editor_destroy(EDITOR* editor);
void editor_build(EDITOR* editor);

/** @brief False: there is no such project, or it has a mistake. The one before stays open. */
b8 editor_project_open(EDITOR* editor, const char* path);
/** @brief 0: none is open. */
const PROJECT* editor_project_get(const EDITOR* editor);

/**
 * @brief Attaches the editor (without taking ownership) to an external SCENE_TREE, or detaches with 0.
 * Embedded hosts must detach before destroying or replacing their scene tree.
 */
void editor_scene_set(EDITOR* editor, struct SCENE_TREE* tree);
/** @brief Tells the editor whether it is currently open and allowed to handle shortcuts (always true when standalone). */
void editor_active_set(EDITOR* editor, b8 is_active);

//START When the library with this code is reloaded
void editor_code_unload(EDITOR* editor);
void editor_code_load(EDITOR* editor);
//END When the library with this code is reloaded
