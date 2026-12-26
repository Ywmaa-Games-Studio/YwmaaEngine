#include "light_system.h"

#include "core/logger.h"
#include "core/systems_manager.h"
#include "core/ymemory.h"
#include "math/ymath.h"
#include "renderer/render_extract.h"

#if defined(RENDER_EXTRACT_NO_THREADS)
static DIRECTIONAL_LIGHT tls_extract_dir_light;
#else
static _Thread_local DIRECTIONAL_LIGHT tls_extract_dir_light;
#endif

// Of the brightness that a light without a range has at the end of the range it gets.
#define DARKEST_VISIBLE 0.0025f
#define LONGEST_RANGE 1000.0f

typedef struct LIGHT_SYSTEM_STATE {
    DIRECTIONAL_LIGHT* dir_light;
    POINT_LIGHT* p_lights[MAX_POINT_LIGHTS];
} LIGHT_SYSTEM_STATE;

b8 light_system_init(u64* memory_requirement, void* memory, void* config) {
    *memory_requirement = sizeof(LIGHT_SYSTEM_STATE);
    if (!memory) {
        return true;
    }

    // NOTE: perform config/init here.
    return true;
}

void light_system_shutdown(void* state) {
    if (state) {
        // NOTE: perform teardown here.
    }
}

b8 light_system_directional_add(DIRECTIONAL_LIGHT* light) {
    if (!light) {
        return false;
    }
    LIGHT_SYSTEM_STATE* state = systems_manager_get_state(Y_SYSTEM_TYPE_LIGHT);
    state->dir_light = light;
    return true;
}

b8 light_system_point_add(POINT_LIGHT* light) {
    if (!light) {
        return false;
    }
    LIGHT_SYSTEM_STATE* state = systems_manager_get_state(Y_SYSTEM_TYPE_LIGHT);
    for (u32 i = 0; i < MAX_POINT_LIGHTS; ++i) {
        if (!state->p_lights[i]) {
            state->p_lights[i] = light;
            return true;
        }
    }

    // We're full, so fail.
    PRINT_ERROR("light_system_point_add already has the max of %u lights. Light not added.", MAX_POINT_LIGHTS);
    return false;
}

b8 light_system_directional_remove(DIRECTIONAL_LIGHT* light) {
    if (!light) {
        return false;
    }
    LIGHT_SYSTEM_STATE* state = systems_manager_get_state(Y_SYSTEM_TYPE_LIGHT);
    if (state->dir_light == light) {
        state->dir_light = 0;
        return true;
    }

    return false;
}

b8 light_system_point_remove(POINT_LIGHT* light) {
    if (!light) {
        return false;
    }
    LIGHT_SYSTEM_STATE* state = systems_manager_get_state(Y_SYSTEM_TYPE_LIGHT);
    for (u32 i = 0; i < MAX_POINT_LIGHTS; ++i) {
        if (state->p_lights[i] == light) {
            state->p_lights[i] = 0;
            return true;
        }
    }

    PRINT_ERROR("light_system_point_remove does not have a light that matches the one passed, thus it cannot be removed.");
    return false;
}

void light_system_extract_snapshot(RENDER_EXTRACT_LIGHT_SNAPSHOT* dst) {
    if (!dst) {
        return;
    }
    LIGHT_SYSTEM_STATE* state = systems_manager_get_state(Y_SYSTEM_TYPE_LIGHT);
    if (!state) {
        dst->has_dir_light = false;
        dst->point_light_count = 0;
        return;
    }
    if (state->dir_light) {
        dst->has_dir_light = true;
        dst->dir_light = state->dir_light->data;
    } else {
        dst->has_dir_light = false;
    }
    u32 count = 0;
    for (u32 i = 0; i < MAX_POINT_LIGHTS; ++i) {
        if (state->p_lights[i]) {
            dst->point_lights[count++] = state->p_lights[i]->data;
        }
    }
    dst->point_light_count = count;
}

DIRECTIONAL_LIGHT* light_system_directional_light_get(void) {
    const RENDER_EXTRACT_FRAME* active = render_extract_active_get();
    if (active) {
        if (!active->lights.has_dir_light) {
            return 0;
        }
        tls_extract_dir_light.name = 0;
        tls_extract_dir_light.data = active->lights.dir_light;
        return &tls_extract_dir_light;
    }
    LIGHT_SYSTEM_STATE* state = systems_manager_get_state(Y_SYSTEM_TYPE_LIGHT);
    return state->dir_light;
}

u32 light_system_point_light_count(void) {
    const RENDER_EXTRACT_FRAME* active = render_extract_active_get();
    if (active) {
        return active->lights.point_light_count;
    }
    LIGHT_SYSTEM_STATE* state = systems_manager_get_state(Y_SYSTEM_TYPE_LIGHT);
    i32 count = 0;
    for (u32 i = 0; i < MAX_POINT_LIGHTS; ++i) {
        if (state->p_lights[i]) {
            count++;
        }
    }

    return count;
}

u32 light_system_point_lights_get(POINT_LIGHT_DATA* out_lights) {
    const RENDER_EXTRACT_FRAME* active = render_extract_active_get();
    if (active) {
        u32 count = YMIN(active->lights.point_light_count, MAX_POINT_LIGHTS);
        if (count > 0 && out_lights) {
            ycopy_memory(out_lights, active->lights.point_lights, (u64)count * sizeof(POINT_LIGHT_DATA));
        }
        return count;
    }
    LIGHT_SYSTEM_STATE* state = systems_manager_get_state(Y_SYSTEM_TYPE_LIGHT);
    u32 count = 0;
    for (u32 i = 0; i < MAX_POINT_LIGHTS; ++i) {
        if (state->p_lights[i]) {
            out_lights[count++] = state->p_lights[i]->data;
        }
    }
    return count;
}

f32 light_system_point_range(const POINT_LIGHT_DATA* light) {
    if (light->range > 0.0f) {
        return light->range;
    }
    // Where brightness / (constant + linear * d + quadratic * d * d) is DARKEST_VISIBLE.
    f32 brightness = YMAX(YMAX(light->color.r, light->color.g), light->color.b);
    f32 rest = brightness / DARKEST_VISIBLE - light->constant_f;
    if (rest <= 0.0f) {
        return 0.0f;
    }
    f32 range = LONGEST_RANGE;
    if (light->quadratic > 0.0f) {
        range = (ysqrt(light->linear * light->linear + 4.0f * light->quadratic * rest) - light->linear) / (2.0f * light->quadratic);
    } else if (light->linear > 0.0f) {
        range = rest / light->linear;
    }
    return YMIN(range, LONGEST_RANGE);
}
