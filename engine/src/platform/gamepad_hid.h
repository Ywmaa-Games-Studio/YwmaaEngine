/**
 * @file gamepad_hid.h
 * @brief Turns the reports of HID gamepads into the engine's layout: PlayStation ones by their known
 * formats, others by what they say about themselves. Knows nothing of Windows, so tests can run it
 * anywhere.
 *
 * The PlayStation formats are those of Linux's drivers/hid/hid-playstation.c, and of SDL's
 * SDL_hidapi_ps4.c and SDL_hidapi_ps5.c for the short Bluetooth reports.
 */
#pragma once

#include "defines.h"
#include "input/input.h"

/** @brief Windows puts "IG_" into the names of devices that XInput has, too. */
b8 hid_name_is_xinput(const char* device_name);

//START PlayStation
typedef enum E_PLAYSTATION_GAMEPAD {
    PLAYSTATION_DUALSHOCK4,
    PLAYSTATION_DUALSENSE,
    PLAYSTATION_DUALSENSE_EDGE
} E_PLAYSTATION_GAMEPAD;

typedef struct PLAYSTATION_GAMEPAD {
    E_PLAYSTATION_GAMEPAD type;
    b8 bluetooth;  // other report formats, with a checksum
    u8 sequence;   // counts the DualSense's Bluetooth output reports
} PLAYSTATION_GAMEPAD;

/** @brief The longest rumble report. */
#define PLAYSTATION_RUMBLE_SIZE 78

/**
 * @param input_report_size The longest input report with its id, as the device describes it. Tells USB
 * from Bluetooth.
 * @return False if it isn't a PlayStation gamepad, or doesn't send its reports (a program or driver
 * in between).
 */
b8 playstation_gamepad_init(u16 vendor, u16 product, u32 input_report_size, PLAYSTATION_GAMEPAD* out_gamepad);
const char* playstation_gamepad_name(const PLAYSTATION_GAMEPAD* gamepad);
/**
 * @param report Starts with the report's id. May be longer than what the gamepad sent.
 * @param out_buttons One bit per E_GAMEPAD_BUTTONS.
 * @param out_axes GAMEPAD_AXIS_COUNT values.
 * @return False for reports that are unknown, cut off or damaged. Nothing is written then.
 */
b8 playstation_gamepad_translate(const PLAYSTATION_GAMEPAD* gamepad, const u8* report, u32 size, u32* out_buttons, f32* out_axes);
/**
 * @brief Makes the report that sets the motors. They run until the next one.
 * @param low The strength of the heavy motor, 0..1.
 * @param high The strength of the light motor, 0..1.
 * @return Its size.
 */
u32 playstation_gamepad_rumble(PLAYSTATION_GAMEPAD* gamepad, f32 low, f32 high, u8 out_report[PLAYSTATION_RUMBLE_SIZE]);
/** @brief The same without any change to make, which only switches Bluetooth to the full reports. */
u32 playstation_gamepad_wake(PLAYSTATION_GAMEPAD* gamepad, u8 out_report[PLAYSTATION_RUMBLE_SIZE]);
//END PlayStation

//START Others
typedef enum E_HID_AXIS {
    HID_AXIS_X,
    HID_AXIS_Y,
    HID_AXIS_Z,
    HID_AXIS_RX,
    HID_AXIS_RY,
    HID_AXIS_RZ,
    HID_AXIS_HAT,
    HID_AXIS_BRAKE,
    HID_AXIS_ACCELERATOR,
    HID_AXIS_COUNT
} E_HID_AXIS;

/** @brief What a device says about itself. */
typedef struct HID_GAMEPAD_CAPS {
    u16 vendor;        // USB id
    b8 is_joystick;    // calls itself a joystick: flight sticks do, but also many gamepads
    b8 has_other_axes; // sliders, dials and the like
    u32 button_count;  // the highest button's number
    u32 axes;          // one bit per E_HID_AXIS
    i32 axis_min[HID_AXIS_COUNT];
    i32 axis_max[HID_AXIS_COUNT];
} HID_GAMEPAD_CAPS;

typedef struct HID_GAMEPAD {
    HID_GAMEPAD_CAPS caps;
    const i8* button_targets;  // E_GAMEPAD_BUTTONS by button number
    u32 button_target_count;
    u32 trigger_buttons[2];    // used without analog triggers
    b8 digital_triggers;
    /** @brief The gamepad axis + 1 for each device axis, or 0. */
    u8 axis_targets[HID_AXIS_COUNT];
} HID_GAMEPAD;

/** @brief The axis for a HID usage, or -1. */
i32 hid_axis_from_usage(u16 usage_page, u16 usage);
/** @brief Adds an axis. Takes the limits as Windows gives them, where 65535 in 16 bits becomes -1. */
void hid_gamepad_caps_axis(HID_GAMEPAD_CAPS* caps, u16 usage_page, u16 usage, u32 bits, i32 min, i32 max);
/** @brief False if its buttons and sticks don't look like a gamepad with a known layout. */
b8 hid_gamepad_init(const HID_GAMEPAD_CAPS* caps, HID_GAMEPAD* out_gamepad);
/** @brief An axis' value from its bits in the report. */
i32 hid_axis_value(const HID_GAMEPAD* gamepad, E_HID_AXIS axis, u32 raw, u32 bits);
/**
 * @param buttons One bit per button, the lowest is button 1.
 * @param values HID_AXIS_COUNT values.
 */
void hid_gamepad_translate(const HID_GAMEPAD* gamepad, u32 buttons, const i32* values, u32* out_buttons, f32* out_axes);
//END Others
