/**
 * @file input_stream.h
 * @brief The byte format of input recordings. Internal to the input system.
 *
 * A stream is a list of records: a type byte, then that type's fields, packed. An
 * INPUT_RECORD_TICK ends each tick; the first one ends the list of what was already held.
 */
#pragma once

#include "defines.h"

// Saved in files: only add to the end, and raise INPUT_RECORDING_VERSION on other changes.
typedef enum E_INPUT_RECORD {
    INPUT_RECORD_TICK,            // f32 delta_time
    INPUT_RECORD_KEY,             // u16 key, u8 pressed
    INPUT_RECORD_KEY_REPEAT,      // u16 key, u32 codepoint
    INPUT_RECORD_CHAR,            // u32 codepoint
    INPUT_RECORD_BUTTON,          // u8 button, u8 pressed, f64 time
    INPUT_RECORD_MOUSE_MOVE,      // i16 x, i16 y, f64 time
    INPUT_RECORD_MOUSE_WHEEL,     // i8 vertical steps; from before INPUT_RECORD_MOUSE_SCROLL, still read
    INPUT_RECORD_PEN,             // f32 x, y, pressure, tilt x, tilt y, f64 time, u8 flags
    INPUT_RECORD_TOUCH_PRESSED,   // u32 id, i16 x, i16 y
    INPUT_RECORD_TOUCH_MOVED,     // the same
    INPUT_RECORD_TOUCH_RELEASED,  // the same
    INPUT_RECORD_XR_ACTIVE,       // u8 active
    INPUT_RECORD_XR_HEAD,         // u8 tracked, f32 position[3], f32 orientation[4]
    INPUT_RECORD_XR_CONTROLLER,   // u8 hand, u8 flags, f32 position[3], orientation[4], thumbstick[2], trigger, grip
    INPUT_RECORD_CANCELLED,             // nothing; the releases follow as their own records
    INPUT_RECORD_GAMEPAD_CONNECTED,     // u8 index, u16 vendor, u16 product
    INPUT_RECORD_GAMEPAD_DISCONNECTED,  // u8 index
    INPUT_RECORD_GAMEPAD,               // u8 index, u32 buttons, f32 axes[6]
    INPUT_RECORD_MOUSE_MOTION,          // f32 x, y
    INPUT_RECORD_MOUSE_LOCKED,          // u8 locked
    INPUT_RECORD_MOUSE_SCROLL,          // f32 x, y
    INPUT_RECORD_COMPOSITION,           // u32 length, u32 cursor start, u32 cursor end, the text
    INPUT_RECORD_TOUCHPAD_PINCH,        // u8 INPUT_PINCH_RECORD, f32 pan x, pan y, scale, rotation
    INPUT_RECORD_XR_HAND                // u8 hand, u8 flags; if active: f32 pinch[4], aim[7], 26 joints of f32[8]
} E_INPUT_RECORD;

// Saved in files too.
typedef enum INPUT_PINCH_RECORD {
    INPUT_PINCH_RECORD_BEGAN,
    INPUT_PINCH_RECORD_MOVED,
    INPUT_PINCH_RECORD_ENDED,
    INPUT_PINCH_RECORD_CANCELLED
} INPUT_PINCH_RECORD;

typedef struct INPUT_WRITER {
    u8* data;
    u64 size;
    u64 capacity;
} INPUT_WRITER;

typedef struct INPUT_READER {
    const u8* data;
    u64 size;
    u64 offset;
    b8 failed;  // read past the end
} INPUT_READER;

void input_stream_write(INPUT_WRITER* writer, const void* bytes, u64 size);
void input_stream_write_u8(INPUT_WRITER* writer, u8 value);
/** @brief Leaves the value zeroed and sets failed when there isn't enough data. */
void input_stream_read(INPUT_READER* reader, void* out_bytes, u64 size);
u8 input_stream_read_u8(INPUT_READER* reader);
