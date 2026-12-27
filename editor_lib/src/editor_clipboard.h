#pragma once
// Copy, cut, paste and duplicate: of entities, or of files in the Asset Browser. What was copied last is pasted. It stays while other
// scenes are opened, so entities can go from one scene to another. It isn't the clipboard of the system, which has the user's texts.

#include <defines.h>
#include <scene/scene_copy.h>
#include <scene/scene_tree.h>

struct EDITOR;

typedef struct EDITOR_CLIPBOARD {
    SCENE_COPY** entities;  // darrays, one of them is empty. A scene of the editor is one copy, a game's has one for each entity at the top
    char** files;
} EDITOR_CLIPBOARD;

void editor_clipboard_destroy(struct EDITOR* editor);
/** @brief Before the open scene goes. */
void editor_clipboard_scene_forget(struct EDITOR* editor);
/** @brief A file or folder has another path now. */
void editor_clipboard_moved(struct EDITOR* editor, const char* from, const char* to);

//START What the menus and Ctrl+C, X, V and D do
// Of what was clicked last: entities, or files.
b8 editor_can_copy(const struct EDITOR* editor);
b8 editor_can_cut(const struct EDITOR* editor);
b8 editor_can_paste(const struct EDITOR* editor);
b8 editor_can_duplicate(const struct EDITOR* editor);
b8 editor_copy(struct EDITOR* editor);
b8 editor_cut(struct EDITOR* editor);
/** @brief Entities next to the selected one, or at the end of the scene. Files into the folder that is open. */
b8 editor_paste(struct EDITOR* editor);
/** @brief Each copy right behind the first one. */
b8 editor_duplicate(struct EDITOR* editor);
/** @brief Entities below another one. */
b8 editor_paste_below(struct EDITOR* editor, ENTITY_HANDLE parent);
//END What the menus and Ctrl+C, X, V and D do
