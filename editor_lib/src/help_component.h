#pragma once
// The page of a component for the Help pane, made from what it was registered with. engine/tools/docs_tool.c writes those of the
// engine into docs/scripting/reference/components/ with it, and the editor makes those of the project's library while it runs.

#include <defines.h>
#include <scene/yworld.h>

typedef struct HELP_WRITER {
    char* text;  // with its end. Free it with yfree
    u64 length, capacity;
} HELP_WRITER;

void help_write(HELP_WRITER* writer, const char* format, ...);
/** @brief Text from somewhere else, so that nothing in it means something in Markdown. */
void help_write_plain(HELP_WRITER* writer, const char* text);

/** @brief Whether people add it to entities. The others are only for code. */
b8 help_component_is_shown(const COMPONENT_DESC* desc);
/** @param in_code Markdown for behind the properties, about using it in code. Can be 0. */
void help_component_write(HELP_WRITER* writer, const COMPONENT_DESC* desc, const char* owner, const char* in_code);
