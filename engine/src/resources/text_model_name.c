// Apart from text_model.c, so that programs without models can have scenes.
#include "text_model.h"

#include <stdio.h>

void text_model_name_write(const TEXT_MODEL_DESC* desc, char out_name[TEXT_MODEL_NAME_MAX]) {
    char font[UUID_TEXT_SIZE] = TEXT_MODEL_NO_FONT;
    if (asset_id_is_valid(desc->font)) asset_id_to_string(desc->font, font);
    snprintf(out_name, TEXT_MODEL_NAME_MAX, TEXT_MODEL_NAME "%s:%.4g:%.4g:%.4g:%u:%.3g:%.3g:%.3g:%.3g:%.*s", font, (f64)desc->size, (f64)desc->width, (f64)desc->line_height,
             (u32)desc->alignment, (f64)desc->color.r, (f64)desc->color.g, (f64)desc->color.b, (f64)desc->color.a, TEXT_MODEL_TEXT_MAX - 1, desc->text);
}
