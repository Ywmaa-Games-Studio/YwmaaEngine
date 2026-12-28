#pragma once
// The scene that is open as a file: opening, saving, what is asked before changes would be lost, and what happens when files
// change on disk. Inside a game there is none of this: the game owns the scene and changes it all the time.

#include <defines.h>
#include <core/uuid.h>
#include <io/vfs.h>
#include <scene/scene_tree.h>

struct EDITOR;

typedef enum E_EDITOR_REQUEST {
    EDITOR_REQUEST_NONE = 0,
    EDITOR_REQUEST_SAVE,     // asks for a name if there is none
    EDITOR_REQUEST_SAVE_AS,  // asks for a name
    //START Save first, without asking. All scenes that are open
    EDITOR_REQUEST_SAVE_ALL,
    EDITOR_REQUEST_PLAY,        // the entry scene
    EDITOR_REQUEST_PLAY_SCENE,  // the open one, which gets a name if it has none
    //END Save first, without asking
    //START In another tab, so nothing is lost
    EDITOR_REQUEST_SCENE_NEW,
    EDITOR_REQUEST_SCENE_INHERIT,
    EDITOR_REQUEST_SCENE_OPEN,
    //END In another tab, so nothing is lost
    //START Ask first if there are unsaved changes
    EDITOR_REQUEST_SCENE_CLOSE,  // the one that is shown. The others need all scenes
    EDITOR_REQUEST_PROJECT_OPEN,
    EDITOR_REQUEST_PROJECT_NEW,
    EDITOR_REQUEST_QUIT,
    //END Ask first if there are unsaved changes
} E_EDITOR_REQUEST;

typedef struct EDITOR_SCENE_FILE {
    char* path;
    u32 watch;
    b8 is_changed;
    b8 is_as_known;  // editor_scene_files_look: no other program has changed it since
    u64 hash;  // of what is in it, 0 if it isn't there
} EDITOR_SCENE_FILE;

typedef struct EDITOR_SCENE_IO {
    char path[VFS_PATH_MAX];  // "": it was never saved
    b8 is_touched;            // changed in a way that undo can't take back
    u64 hash;                 // of the file as it was loaded or saved
    b8 is_as_known;           // as in EDITOR_SCENE_FILE
    char error[512];          // why the last thing failed

    E_EDITOR_REQUEST request;
    char request_path[VFS_PATH_MAX];
    u32 request_wait;     // frames, so that a text field can give its value first
    b8 is_asking;         // about unsaved changes
    b8 waits_for_dialog;  // the request goes on after "Save As"
    b8 is_asking_disk;    // about a file that another program changed
    b8 saves_after_disk;

    EDITOR_SCENE_FILE* files;  // the scene and those that it refers to
    u32 file_count, file_capacity;
    b8 has_file_changes;
} EDITOR_SCENE_IO;

void editor_scene_io_destroy(struct EDITOR* editor);

/** @brief Whether something would be lost without saving. Never inside a game. */
b8 editor_scene_is_unsaved(const struct EDITOR* editor);
/** @brief The same, or a material has changes that aren't saved. Both are saved together. */
b8 editor_is_unsaved(const struct EDITOR* editor);
/** @brief "main.y_scene", or "New Scene". */
const char* editor_scene_name(const struct EDITOR* editor);

//START At once, without asking, in place of the one that is open (editor_scene_tab_open: beside it). False: nothing has changed, and scene_io.error says why.
b8 editor_scene_open(struct EDITOR* editor, const char* path);
b8 editor_scene_new(struct EDITOR* editor);
/** @brief A new scene on top of another one, or a model. */
b8 editor_scene_inherit(struct EDITOR* editor, const char* path);
/** @brief To its file. Without changes the file isn't touched. */
b8 editor_scene_save(struct EDITOR* editor);
b8 editor_scene_save_as(struct EDITOR* editor, const char* path);
/** @brief Puts a scene or a model below an entity, with undo. Also inside a game. */
b8 editor_scene_add(struct EDITOR* editor, const char* path, ENTITY_HANDLE parent);
/** @param before The sibling after it, or none. @param position In the world. 0: where its parent is. */
b8 editor_scene_add_at(struct EDITOR* editor, const char* path, ENTITY_HANDLE parent, ENTITY_HANDLE before, const Vector3* position);
/** @brief Makes an entity with everything below it a scene of its own, which this one refers to from now on. */
b8 editor_scene_branch_save(struct EDITOR* editor, ENTITY_HANDLE entity, const char* path);
/**
 * @brief Loads the open scene again and keeps the selection, what is collapsed and the camera, but not undo.
 * @param from_file False: as it is now, with all changes. For new versions of what it refers to.
 */
b8 editor_scene_reload(struct EDITOR* editor, b8 from_file);
//END At once, without asking

/** @brief Does it at the end of the next frame, and asks first if something would be lost. @param path 0 if it needs none. */
void editor_request(struct EDITOR* editor, E_EDITOR_REQUEST request, const char* path);
/** @brief What the dialog for "Save As" answered. 0: cancelled. */
void editor_scene_save_answer(struct EDITOR* editor, const char* path);
//START Files that the editor changes itself, so that it doesn't ask about them
/** @brief Before that: looks which files are still as they were read. */
void editor_scene_files_look(struct EDITOR* editor);
/** @brief A file or folder has another path. */
void editor_scene_files_moved(struct EDITOR* editor, const char* from, const char* to);
/** @brief A file was written again, with another path or ID in it, and is otherwise the same scene. */
void editor_scene_file_corrected(struct EDITOR* editor, const char* path);
//END Files that the editor changes itself
/** @brief EVENT_CODE_FILE_CHANGED. */
void editor_scene_file_changed(struct EDITOR* editor, u32 watch);
/** @brief Every frame, after the panes: requests, questions and changed files. */
void editor_scene_io_build(struct EDITOR* editor);

/** @brief The open scene's text. Free it with yfree. */
char* editor_scene_text(struct EDITOR* editor, u64* out_length);
/** @brief False, with the reason for editor_error_end, if there is something in it that no file can have, such as a scene in itself. A game's scene is saved by nobody. */
b8 editor_scene_can_be_saved(struct EDITOR* editor);
/** @brief After something was added: watches the files that the scene uses. */
void editor_scene_files_update(struct EDITOR* editor);
/** @brief Around something that can fail: the first error that the engine writes to the log in between is the reason that is shown. */
void editor_error_begin(struct EDITOR* editor);
/** @returns false */
b8 editor_error_end(struct EDITOR* editor, const char* what);
/** @brief Ends what is being dragged or typed. */
void editor_edits_finish(struct EDITOR* editor);
/** @brief "res://..." for a file in the project's assets. False if it is somewhere else. */
b8 editor_asset_path(const struct EDITOR* editor, const char* system_path, char out_path[VFS_PATH_MAX]);
