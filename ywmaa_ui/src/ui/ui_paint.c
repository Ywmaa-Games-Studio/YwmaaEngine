#include "ui_paint.h"
#include "ui_core.h"
#include "core/ymemory.h"
#include "core/ystring.h"

#define UI_PAINT_HASH_START 0xCBF29CE484222325ull

static u64 hash_bytes(u64 hash, const void* data, u64 size) {
    const u8* bytes = (const u8*)data;
    for (u64 i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 0x100000001B3ull;
    }
    return hash;
}

static UI_PAINT_CMD* cmd_push(UI_PAINT_LIST* list, E_UI_PAINT_OP op) {
    if (!list || list->count >= list->capacity) return 0;
    UI_PAINT_CMD* cmd = &list->cmds[list->count++];
    yzero_memory(cmd, sizeof(UI_PAINT_CMD));
    cmd->op = (u32)op;
    return cmd;
}

static void cmd_hash(UI_PAINT_LIST* list, const UI_PAINT_CMD* cmd) {
    list->hash = hash_bytes(list->hash, cmd, sizeof(UI_PAINT_CMD));
}

UI_PAINT_LIST* ui_paint_list_begin(u32 max_cmds) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || max_cmds == 0) return 0;
    context->frame_memory.allocated = (context->frame_memory.allocated + 7) & ~(u64)7;
    UI_PAINT_LIST* list = linear_allocator_allocate(&context->frame_memory, sizeof(UI_PAINT_LIST));
    if (!list) return 0;
    context->frame_memory.allocated = (context->frame_memory.allocated + 7) & ~(u64)7;
    list->cmds = linear_allocator_allocate(&context->frame_memory, sizeof(UI_PAINT_CMD) * max_cmds);
    if (!list->cmds) return 0;
    list->text = linear_allocator_allocate(&context->frame_memory, UI_PAINT_TEXT_CAPACITY);
    list->count = 0;
    list->capacity = max_cmds;
    list->text_length = 0;
    list->text_capacity = list->text ? UI_PAINT_TEXT_CAPACITY : 0;
    list->hash = UI_PAINT_HASH_START;
    return list;
}

void ui_paint_rect(UI_PAINT_LIST* list, f32 x, f32 y, f32 w, f32 h, f32 radius, Color color) {
    UI_PAINT_CMD* c = cmd_push(list, UI_PAINT_RECT);
    if (!c) return;
    c->p[0] = x; c->p[1] = y; c->p[2] = w; c->p[3] = h;
    c->thickness = radius;
    c->color = color;
    cmd_hash(list, c);
}

void ui_paint_rect_outline(UI_PAINT_LIST* list, f32 x, f32 y, f32 w, f32 h, f32 radius, f32 thickness, Color color) {
    UI_PAINT_CMD* c = cmd_push(list, UI_PAINT_RECT_OUTLINE);
    if (!c) return;
    c->p[0] = x; c->p[1] = y; c->p[2] = w; c->p[3] = h;
    c->thickness = thickness;
    c->param = radius;
    c->color = color;
    cmd_hash(list, c);
}

void ui_paint_circle(UI_PAINT_LIST* list, f32 cx, f32 cy, f32 r, Color color) {
    UI_PAINT_CMD* c = cmd_push(list, UI_PAINT_CIRCLE);
    if (!c) return;
    c->p[0] = cx; c->p[1] = cy; c->p[2] = r;
    c->color = color;
    cmd_hash(list, c);
}

void ui_paint_dots(UI_PAINT_LIST* list, f32 x, f32 y, f32 step, f32 size, f32 area_w, f32 area_h, Color color) {
    if (step < 2.0f || size <= 0.0f) return;  // they would touch
    UI_PAINT_CMD* c = cmd_push(list, UI_PAINT_DOTS);
    if (!c) return;
    c->p[0] = x; c->p[1] = y; c->p[2] = step; c->p[3] = size; c->p[4] = area_w; c->p[5] = area_h;
    c->color = color;
    cmd_hash(list, c);
}

void ui_paint_line(UI_PAINT_LIST* list, f32 x0, f32 y0, f32 x1, f32 y1, f32 thickness, Color color) {
    UI_PAINT_CMD* c = cmd_push(list, UI_PAINT_LINE);
    if (!c) return;
    c->p[0] = x0; c->p[1] = y0; c->p[2] = x1; c->p[3] = y1;
    c->thickness = thickness;
    c->color = color;
    cmd_hash(list, c);
}

void ui_paint_bezier(UI_PAINT_LIST* list, f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, f32 x3, f32 y3, f32 thickness, Color color) {
    UI_PAINT_CMD* c = cmd_push(list, UI_PAINT_BEZIER);
    if (!c) return;
    c->p[0] = x0; c->p[1] = y0; c->p[2] = x1; c->p[3] = y1;
    c->p[4] = x2; c->p[5] = y2; c->p[6] = x3; c->p[7] = y3;
    c->thickness = thickness;
    c->color = color;
    cmd_hash(list, c);
}

void ui_paint_gradient_rect(UI_PAINT_LIST* list, f32 x, f32 y, f32 w, f32 h, Color tl, Color tr, Color br, Color bl) {
    UI_PAINT_CMD* c = cmd_push(list, UI_PAINT_GRADIENT_RECT);
    if (!c) return;
    c->p[0] = x; c->p[1] = y; c->p[2] = w; c->p[3] = h;
    c->color = tl; c->color2 = tr; c->color3 = br; c->color4 = bl;
    cmd_hash(list, c);
}

void ui_paint_text(UI_PAINT_LIST* list, f32 x, f32 y, f32 font_size, Color color, const char* text) {
    if (!text) return;
    UI_PAINT_CMD* c = cmd_push(list, UI_PAINT_TEXT);
    if (!c) return;
    u32 len = (u32)string_length(text);
    if (list->text && list->text_length + len <= list->text_capacity) {
        c->text_offset = list->text_length;
        c->text_length = len;
        ycopy_memory(list->text + list->text_length, text, len);
        list->text_length += len;
        list->hash = hash_bytes(list->hash, text, len);
    }
    c->p[0] = x; c->p[1] = y;
    c->thickness = font_size > 0.0f ? font_size : 14.0f;
    c->color = color;
    cmd_hash(list, c);
}
