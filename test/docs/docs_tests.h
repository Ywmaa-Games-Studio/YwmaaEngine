#pragma once
// Compiles and runs every example of docs/scripting (engine/tools/docs_tool.c takes them out of the pages).

#include <defines.h>
#include <input/input.h>
#include <memory/yheap.h>

/** @brief The examples of the engine's headers: reference_examples.c. */
u8 docs_reference_examples_run(void);

// For them:
b8 docs_file_write(const char* path, const char* text);
b8 docs_heap_create(YHEAP* out_heap);
void docs_heap_destroy(YHEAP* heap);
/** @brief The key is pressed for one frame, after this many others. */
void docs_key_press_later(E_KEYS key, u32 frames);
void docs_input_frame(void);
void docs_input_frame_end(void);
