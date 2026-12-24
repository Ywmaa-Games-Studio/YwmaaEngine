#include "platform/pen_pointer.h"

#include "platform/platform_pen.h"

// The values of winuser.h.
enum {
    POINTER_IN_CONTACT = 0x4,
    POINTER_CANCELED = 0x8000,
    PEN_BARREL = 0x1,
    PEN_INVERTED = 0x2,  // the eraser's end points down, also above the screen
    PEN_ERASER = 0x4,    // the eraser is used, on some pens by a button
    PEN_HAS_PRESSURE = 0x1,
    PEN_HAS_TILT_X = 0x4,
    PEN_HAS_TILT_Y = 0x8,
};

void pen_pointer_process(const PEN_POINTER* pointers, u32 count) {
    while (count--) {
        const PEN_POINTER* pointer = &pointers[count];
        if (pointer->pointer_flags & POINTER_CANCELED) {
            platform_pen_cancelled();
            continue;
        }
        const INPUT_PEN_SAMPLE sample = {
            .position = {{{pointer->x, pointer->y}}},
            .pressure = pointer->pen_mask & PEN_HAS_PRESSURE ? (f32)pointer->pressure / 1024.0f : 1.0f,
            .tilt = {{{pointer->pen_mask & PEN_HAS_TILT_X ? (f32)pointer->tilt_x : 0.0f, pointer->pen_mask & PEN_HAS_TILT_Y ? (f32)pointer->tilt_y : 0.0f}}},
            .timestamp = pointer->timestamp,
            .is_down = (pointer->pointer_flags & POINTER_IN_CONTACT) != 0,
            .is_eraser = (pointer->pen_flags & (PEN_INVERTED | PEN_ERASER)) != 0,
        };
        platform_pen_sample(&sample);
        platform_pen_buttons((pointer->pen_flags & PEN_BARREL) != 0, false);  // Windows knows only one
    }
}
