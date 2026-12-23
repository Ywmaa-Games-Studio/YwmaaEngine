#include "ibl_baker_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <core/ymemory.h>
#include <renderer/ibl_baker.h>

static u8 test_ibl_bake_brdf_lut_properties(void) {
    const u32 size = 16;
    u8 lut[16 * 16 * 4];
    yzero_memory(lut, sizeof(lut));

    ibl_bake_brdf_lut(size, 64, lut);

    // Every texel must have opaque alpha and zero unused blue channel.
    for (u32 i = 0; i < size * size; ++i) {
        expect_should_be(0, lut[i * 4 + 2]);
        expect_should_be(255, lut[i * 4 + 3]);
    }

    // Smooth surface head-on (high NdotV, low roughness) should have strong scale (R > 200) and tiny bias.
    u32 smooth_front = (0 * size + (size - 1)) * 4;
    expect_to_be_true(lut[smooth_front + 0] > 200);
    expect_to_be_true(lut[smooth_front + 1] < 25);

    // Smooth grazing angle (low NdotV, low roughness) should have higher Fresnel bias than head-on.
    u32 smooth_grazing = (0 * size + 0) * 4;
    expect_to_be_true(lut[smooth_grazing + 1] > lut[smooth_front + 1]);

    return true;
}

static u8 test_ibl_bake_cubemaps_uniform_and_hemisphere(void) {
    const u32 src_size = 8;
    const u32 irr_size = 4;
    const u32 pref_size = 4;

    u8 faces[6][8 * 8 * 4];
    const u8* face_ptrs[6];
    for (u32 f = 0; f < 6; ++f) {
        for (u32 p = 0; p < src_size * src_size; ++p) {
            // Uniform neutral grey (180, 180, 180).
            faces[f][p * 4 + 0] = 180;
            faces[f][p * 4 + 1] = 180;
            faces[f][p * 4 + 2] = 180;
            faces[f][p * 4 + 3] = 255;
        }
        face_ptrs[f] = faces[f];
    }

    u8 irr[6 * 4 * 4 * 4];
    u8 pref[6 * 4 * 4 * 4];
    expect_to_be_true(ibl_bake_cubemaps_from_faces(face_ptrs, src_size, src_size, 4, irr_size, pref_size, 0.45f, irr, pref));

    // Uniform environment must remain close to 180 in both irradiance and prefiltered cubemaps.
    expect_to_be_true(irr[0] >= 176 && irr[0] <= 184);
    expect_to_be_true(pref[0] >= 176 && pref[0] <= 184);

    // Bright sky (+Y face index 2) vs dark ground (-Y face index 3).
    for (u32 p = 0; p < src_size * src_size; ++p) {
        faces[2][p * 4 + 0] = 240;
        faces[2][p * 4 + 1] = 245;
        faces[2][p * 4 + 2] = 255;
        faces[3][p * 4 + 0] = 20;
        faces[3][p * 4 + 1] = 20;
        faces[3][p * 4 + 2] = 20;
    }
    expect_to_be_true(ibl_bake_cubemaps_from_faces(face_ptrs, src_size, src_size, 4, irr_size, pref_size, 0.45f, irr, pref));

    // Center texel of +Y irradiance face must be brighter than center texel of -Y irradiance face.
    u32 up_idx = (2 * irr_size * irr_size + 5) * 4;
    u32 down_idx = (3 * irr_size * irr_size + 5) * 4;
    expect_to_be_true(irr[up_idx + 2] > irr[down_idx + 2]);
    expect_to_be_true(pref[up_idx + 2] > pref[down_idx + 2]);

    return true;
}

void ibl_baker_register_tests(void) {
    test_manager_register_test(test_ibl_bake_brdf_lut_properties, "IBL baker: BRDF LUT produces valid scale/bias response");
    test_manager_register_test(test_ibl_bake_cubemaps_uniform_and_hemisphere, "IBL baker: irradiance and prefilter preserve uniform energy and sky contrast");
}
