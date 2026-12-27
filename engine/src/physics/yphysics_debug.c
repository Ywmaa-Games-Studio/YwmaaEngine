#include "physics/yphysics_debug.h"

#include "physics/yphysics.h"
#include "renderer/debug_lines.h"

static const Vector4 kind_colors[YPHYS_LINE_KIND_COUNT] = {
    [YPHYS_LINE_KIND_STATIC] = {{{0.7f, 0.7f, 0.7f, 0.7f}}},
    [YPHYS_LINE_KIND_KINEMATIC] = {{{0.3f, 0.6f, 1.0f, 1.0f}}},
    [YPHYS_LINE_KIND_AWAKE] = {{{1.0f, 0.6f, 0.1f, 1.0f}}},
    [YPHYS_LINE_KIND_ASLEEP] = {{{0.3f, 0.8f, 0.3f, 1.0f}}},
    [YPHYS_LINE_KIND_SENSOR] = {{{0.9f, 0.4f, 1.0f, 0.8f}}},
};

static void line_draw(void* context, Vector3 from, Vector3 to, E_YPHYS_LINE_KIND kind) {
    DEBUG_LINE_STYLE* style = context;
    style->color = kind_colors[kind];
    debug_line(from, to, style);
}

void yphysics_debug_draw(YPHYSICS_WORLD world, const YPHYSICS_DEBUG_STYLE* style) {
    DEBUG_LINE_STYLE line = {0};
    if (style) {
        line.width = style->width;
        line.overlay = style->overlay;
    }
    yphysics_world_lines_get(world, style ? style->box : 0, line_draw, &line);
}
