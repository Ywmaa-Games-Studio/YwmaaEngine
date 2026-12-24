/**
 * @file ime_composition.h
 * @brief What an input method on Windows composes, as the engine wants it. Apart from Windows, so
 * tests can run it. Internal to the platform layer.
 */
#pragma once

#include "defines.h"

/**
 * @brief Turns UTF-16 with a caret and marks into UTF-8 with a cursor or selection, in bytes.
 *
 * @param attributes One per unit: the ATTR_ values of imm.h. The part that is being converted, in
 * Japanese, becomes the selection. 0 if there are none.
 * @param caret In units.
 * @param out_text Ends with a 0. What doesn't fit is left out, never half a character.
 * @return The length of out_text in bytes.
 */
YAPI u32 ime_composition_convert(const u16* units, u32 unit_count, const u8* attributes, u32 attribute_count, u32 caret,
                                 char* out_text, u32 capacity, u32* out_cursor_start, u32* out_cursor_end);
