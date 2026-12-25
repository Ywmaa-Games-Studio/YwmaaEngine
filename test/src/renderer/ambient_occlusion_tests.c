#include "ambient_occlusion_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <math/ymath.h>
#include <renderer/ambient_occlusion.h>

// Projects points and gets them back as the shader does.
static u8 positions_check(const RENDER_EYES* eyes) {
    AMBIENT_OCCLUSION_VIEW view = ambient_occlusion_view_create(eyes);
    for (u32 eye = 0; eye < RENDER_MAX_EYES; ++eye) {
        const f32* p = eyes->projections[eye < eyes->count ? eye : 0].data;
        for (u32 i = 0; i < 20; ++i) {
            f32 distance = 0.5f + 2.0f * (f32)i;
            f32 x = 0.1f * (f32)i - 0.9f;
            f32 y = 0.8f - 0.07f * (f32)i;
            f32 w = -distance * p[11] + p[15];  // row vectors: w = z * p[11] + p[15], and z = -distance
            f32 screen_x = (x * p[0] - distance * p[8] + p[12]) / w;
            f32 screen_y = (y * p[5] - distance * p[9] + p[13]) / w;
            f32 depth = (-distance * p[10] + p[14]) / w;

            Vector4 d = view.depth_params;
            f32 found = (d.x * depth + d.y) / (d.z * depth + d.w);
            f32 scale = view.is_perspective ? found : 1.0f;
            Vector4 e = view.eye_params[eye];
            expect_to_be_true(yabs(found - distance) < 0.01f * distance);
            expect_to_be_true(yabs((screen_x + e.z) * e.x * scale - x) < 0.02f);
            expect_to_be_true(yabs((screen_y + e.w) * e.y * scale - y) < 0.02f);
        }
    }
    return true;
}

static u8 test_ambient_occlusion_perspective(void) {
    RENDER_EYES eyes = {.count = 1};
    eyes.projections[0] = Matrice4_perspective(deg_to_rad(60.0f), 16.0f / 9.0f, 0.1f, 1000.0f);
    return positions_check(&eyes);
}

static u8 test_ambient_occlusion_eyes(void) {
    // As headsets have them, the middle of the view isn't the middle of the picture.
    RENDER_EYES eyes = {.count = 2};
    for (u32 eye = 0; eye < 2; ++eye) {
        eyes.projections[eye] = Matrice4_perspective(deg_to_rad(95.0f), 0.95f, 0.1f, 1000.0f);
        eyes.projections[eye].data[8] = eye == 0 ? -0.2f : 0.2f;
        eyes.projections[eye].data[9] = 0.1f;
    }
    return positions_check(&eyes);
}

static u8 test_ambient_occlusion_orthographic(void) {
    RENDER_EYES eyes = {.count = 1};
    eyes.projections[0] = Matrice4_orthographic(-8.0f, 6.0f, -4.0f, 5.0f, 0.1f, 100.0f);
    return positions_check(&eyes);
}

void ambient_occlusion_register_tests(void) {
    test_manager_register_test(test_ambient_occlusion_perspective, "Ambient occlusion: positions from the depth buffer");
    test_manager_register_test(test_ambient_occlusion_eyes, "Ambient occlusion: positions for both XR eyes");
    test_manager_register_test(test_ambient_occlusion_orthographic, "Ambient occlusion: positions with orthographic cameras");
}
