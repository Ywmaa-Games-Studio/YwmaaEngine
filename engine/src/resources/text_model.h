#pragma once
// Text in the 3D world, as a model: a flat rectangle for each letter, which looks along +Z. So it is culled, picked, hidden by
// what is in front of it and drawn in both eyes like everything else.
//
// The letters come from pictures of a font, one for each 128 characters of Unicode, that texts share. They are distance
// fields, which stay sharp up close. A model, a material and a picture are made by their name alone, which says all about them, so
// the asset system loads, shares and frees them like those of files, also when the renderer starts again.
//
// Not yet: letters that are joined, from right to left, or put together from several characters, such as Arabic.

#include "assets/asset_types.h"
#include "core/uuid.h"
#include "math/math_types.h"
#include "resources/resource_types.h"

struct GEOMETRY_CONFIG;

/** @brief With the 0 at the end, UTF-8. */
#define TEXT_MODEL_TEXT_MAX 256
/** @brief Of the name of a model with a text. */
#define TEXT_MODEL_NAME_MAX 448
// What such a name begins with, and what stands in it for the engine's font.
#define TEXT_MODEL_NAME "builtin.text:"
#define TEXT_MODEL_NO_FONT "-"

typedef enum E_TEXT_ALIGNMENT {
    TEXT_ALIGNMENT_LEFT,
    TEXT_ALIGNMENT_CENTER,
    TEXT_ALIGNMENT_RIGHT,
} E_TEXT_ALIGNMENT;

/** @brief The text's middle is where the model is. */
typedef struct TEXT_MODEL_DESC {
    const char* text;
    /** @brief A .ttf or .ttc file. ASSET_ID_NONE: the engine's. */
    ASSET_ID font;
    /** @brief In meters, from the top of a high letter to the bottom of a low one. */
    f32 size;
    /** @brief In meters: longer lines go on in the next one. 0: only where the text says so. */
    f32 width;
    /** @brief Times the size, from one line to the next. */
    f32 line_height;
    E_TEXT_ALIGNMENT alignment;
    /** @brief As on the screen (sRGB). */
    Color color;
} TEXT_MODEL_DESC;

/** @brief What model_acquire() makes the text of. */
YAPI void text_model_name_write(const TEXT_MODEL_DESC* desc, char out_name[TEXT_MODEL_NAME_MAX]);

//START For the loaders, on any thread. Each has its own kind of name
YAPI b8 text_model_name_is(const char* name);
/** @param out_geometries A darray, one for each picture that has letters of it. @param out_font_path VFS_PATH_MAX bytes. */
YAPI b8 text_model_load(const char* name, struct GEOMETRY_CONFIG** out_geometries, char* out_font_path);
YAPI b8 text_model_material_name_is(const char* name);
void text_model_material_make(const char* name, MATERIAL_CONFIG* config);
b8 text_model_picture_name_is(const char* name);
/** @returns The pixels from malloc(), or 0. */
YAPI u8* text_model_picture_draw(const char* name, u32* out_width, u32* out_height);
//END For the loaders
