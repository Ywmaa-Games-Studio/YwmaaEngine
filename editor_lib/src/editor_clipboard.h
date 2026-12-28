#pragma once
// Copy, cut, paste and duplicate in the editor: of entities, which is the work of edit_context.h, or of files in the Asset Browser.
// What was copied last is pasted. It isn't the clipboard of the system, which has the user's texts.

#include <defines.h>

struct EDITOR;

void editor_clipboard_destroy(struct EDITOR* editor);
/** @brief A file or folder has another path now. */
void editor_clipboard_moved(struct EDITOR* editor, const char* from, const char* to);

//START What the menus and Ctrl+C, X, V and D do
// Of what was clicked last: entities, or files.
b8 editor_can_copy(const struct EDITOR* editor);
b8 editor_can_cut(const struct EDITOR* editor);
b8 editor_can_paste(const struct EDITOR* editor);
/** @brief Whether files were copied last, and can go into the folder that is open. */
b8 editor_can_paste_files(const struct EDITOR* editor);
b8 editor_can_duplicate(const struct EDITOR* editor);
b8 editor_copy(struct EDITOR* editor);
b8 editor_cut(struct EDITOR* editor);
/** @brief Entities next to the selected one, or at the end of the scene. Files into the folder that is open. */
b8 editor_paste(struct EDITOR* editor);
/** @brief Each copy right behind the first one. */
b8 editor_duplicate(struct EDITOR* editor);
//END What the menus and Ctrl+C, X, V and D do
