// Minimal input_*, ystring, and dynamic-library stubs for standalone scripting tests.
#include <core/ystring.h>
#include <input/input.h>
#include <platform/platform.h>

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#ifndef YSCRIPT_INPUT_STUB_ONLY
u64 string_length(const char* str) { return str ? (u64)strlen(str) : 0; }
b8 strings_equal(const char* str0, const char* str1) {
    if (!str0 || !str1) return str0 == str1;
    return strcmp(str0, str1) == 0;
}
i32 string_format(char* dest, const char* format, ...) {
    va_list args;
    va_start(args, format);
    int n = vsprintf(dest, format, args);
    va_end(args);
    return (i32)n;
}
char* string_ncopy(char* dest, const char* source, i64 length) {
    return strncpy(dest, source, (size_t)length);
}
#endif

u64 input_tick_get(void) { return 0; }
const char* input_keycode_str(E_KEYS key) { (void)key; return ""; }
void input_actions_held_set(void) {}

#ifndef YSCRIPT_INPUT_STUB_ONLY
b8 platform_dynamic_library_load(const char* name, DYNAMIC_LIBRARY* out_library) {
    (void)name;
    if (out_library) memset(out_library, 0, sizeof(*out_library));
    return false;
}
b8 platform_dynamic_library_unload(DYNAMIC_LIBRARY* library) { (void)library; return true; }
b8 platform_dynamic_library_load_function(const char* name, DYNAMIC_LIBRARY* library) { (void)name; (void)library; return false; }
#endif

b8 input_keymaps_suspended(void) { return false; }
b8 input_pointer_suspended(void) { return false; }
b8 input_gamepads_suspended(void) { return false; }

b8 input_is_key_pressed(E_KEYS key) { (void)key; return false; }
b8 input_is_key_just_pressed(E_KEYS key) { (void)key; return false; }
b8 input_is_key_just_released(E_KEYS key) { (void)key; return false; }

b8 input_is_button_pressed(E_BUTTONS button) { (void)button; return false; }
b8 input_is_button_just_pressed(E_BUTTONS button) { (void)button; return false; }
b8 input_is_button_just_released(E_BUTTONS button) { (void)button; return false; }

b8 input_is_gamepad_button_pressed(u32 index, E_GAMEPAD_BUTTONS button) { (void)index; (void)button; return false; }
b8 input_is_gamepad_button_just_pressed(u32 index, E_GAMEPAD_BUTTONS button) { (void)index; (void)button; return false; }
b8 input_is_gamepad_button_just_released(u32 index, E_GAMEPAD_BUTTONS button) { (void)index; (void)button; return false; }

void input_get_mouse_motion(f32* x, f32* y) {
    if (x) *x = 0.0f;
    if (y) *y = 0.0f;
}

void input_get_mouse_wheel(f32* x, f32* y) {
    if (x) *x = 0.0f;
    if (y) *y = 0.0f;
}

void input_get_mouse_wheel_steps(i32* x, i32* y) {
    if (x) *x = 0;
    if (y) *y = 0;
}

f32 input_get_gamepad_axis(u32 index, E_GAMEPAD_AXES axis) { (void)index; (void)axis; return 0.0f; }
f32 input_get_previous_gamepad_axis(u32 index, E_GAMEPAD_AXES axis) { (void)index; (void)axis; return 0.0f; }

void input_get_xr_controller(E_XR_HAND hand, INPUT_XR_CONTROLLER* out_controller) {
    (void)hand;
    if (out_controller) memset(out_controller, 0, sizeof(*out_controller));
}

void input_get_previous_xr_controller(E_XR_HAND hand, INPUT_XR_CONTROLLER* out_controller) {
    (void)hand;
    if (out_controller) memset(out_controller, 0, sizeof(*out_controller));
}
