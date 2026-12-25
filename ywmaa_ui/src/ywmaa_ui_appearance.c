#include "ywmaa_ui_plugin_main.h"

#include "core/engine.h"
#include "core/event.h"
#include "platform/platform_shell.h"

static struct {
    b8 is_followed;
    UI_THEME light, dark;
    E_PLATFORM_COLORS colors;  // as last applied
} appearance;

static void frames_request(void) {
    engine_request_redraw();
    engine_request_frame();  // the other windows
}

static void appearance_apply(void) {
    const PLATFORM_APPEARANCE now = platform_appearance_get();
    if (now.colors != appearance.colors && now.colors != PLATFORM_COLORS_UNKNOWN) {
        ui_theme_set(now.colors == PLATFORM_COLORS_DARK ? &appearance.dark : &appearance.light);
        appearance.colors = now.colors;
    }
    ui_motion_reduce_set(now.motion == PLATFORM_MOTION_REDUCED);
    frames_request();
}

static b8 on_appearance(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    (void)code, (void)sender, (void)listener, (void)context;
    if (appearance.is_followed) appearance_apply();
    return false;
}

void ui_theme_follow_system(const UI_THEME* light, const UI_THEME* dark) {
    if (!light || !dark) return;
    appearance.light = *light;
    appearance.dark = *dark;
    appearance.colors = PLATFORM_COLORS_UNKNOWN;
    if (!appearance.is_followed) event_register(EVENT_CODE_APPEARANCE, &appearance, on_appearance);
    appearance.is_followed = true;
    appearance_apply();
}

void ui_theme_follow_stop(void) {
    if (!appearance.is_followed) return;
    appearance.is_followed = false;
    event_unregister(EVENT_CODE_APPEARANCE, &appearance, on_appearance);
    ui_motion_reduce_set(false);
    frames_request();
}

b8 ui_theme_follows_system(void) {
    return appearance.is_followed;
}
