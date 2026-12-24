#pragma once
// Flexbox-subset layout for RENDERED panels. Every feature has a direct CSS equivalent
// (see UISystem.md, section 4). No renderer or platform includes.

#include "ui_types.h"

/**
 * @brief Lays out the tree under root: sets natural, size_final, text_height, content_size and
 * rect on every box, and clamps scroll offsets. The root is placed at (0, 0).
 *
 * @param boxes The box pool; children are found through first_child/next_sibling.
 * @param root Pool index of the root box.
 * @param measure_text Text measurement used by UI_ROLE_TEXT boxes. May be 0 if there is no text.
 * @param measure_user_data Passed to measure_text.
 */
YAPI void ui_layout_compute(UI_BOX* boxes, u32 root, PFN_ui_measure_text measure_text, void* measure_user_data);
