#include "ui_xr_ray.h"

b8 ui_xr_ray_update(UI_XR_RAY* ray, E_UI_XR_RAY_SOURCE source, b8 is_pressed) {
    const E_UI_XR_RAY_SOURCE before = ray->source;
    if (source != before) {
        ray->source = source;
        ray->is_down = false;
        if (source != UI_XR_RAY_NONE) {
            ray->is_waiting = source == UI_XR_RAY_HAND || ray->was_hand;
            ray->was_hand = source == UI_XR_RAY_HAND;
        }
        if (before != UI_XR_RAY_NONE) return false;
    }
    if (source == UI_XR_RAY_NONE) return false;
    if (!is_pressed) ray->is_waiting = false;
    ray->is_down = is_pressed && !ray->is_waiting;
    return true;
}
