#include "skinning_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <stddef.h>

#include <defines.h>
#include <math/ymath.h>
#include <renderer/skinning.h>

#define TEST_VERTICES 500u
#define TEST_JOINTS 9u

static u32 random_state;

static f32 random_between(f32 low, f32 high) {
    random_state = random_state * 1664525u + 1013904223u;
    return low + (high - low) * ((f32)(random_state >> 8) / 16777216.0f);
}

static Vector3 random_vector3(f32 size) {
    f32 x = random_between(-size, size);
    f32 y = random_between(-size, size);
    f32 z = random_between(-size, size);
    return (Vector3){{{x, y, z}}};
}

// Weights as files have them: they add up to about 1, and unused joints have none.
static SKIN_VERTEX random_skin(void) {
    SKIN_VERTEX skin = {0};
    f32 total = 0.0f;
    u32 used = 1u + (u32)random_between(0.0f, 3.99f);
    for (u32 i = 0; i < used; ++i) {
        skin.joints[i] = (u16)random_between(0.0f, (f32)TEST_JOINTS - 1.01f);  // The last joint moves nothing.
        skin.weights[i] = random_between(0.01f, 1.0f);
        total += skin.weights[i];
    }
    for (u32 i = 0; i < used; ++i) {
        skin.weights[i] /= total;
    }
    return skin;
}

static Matrice4 random_matrix(void) {
    Vector3 scale = random_vector3(1.0f);
    scale = (Vector3){{{scale.x + 1.5f, scale.y + 1.5f, scale.z + 1.5f}}};
    Vector3 angles = random_vector3(3.0f);
    Matrice4 turned = Matrice4_multiply(Matrice4_scale(scale), Matrice4_euler_xyz(angles.x, angles.y, angles.z));
    return Matrice4_multiply(turned, Matrice4_translation(random_vector3(20.0f)));
}

static f32 row_dot(Vector4 row, Vector3 v) {
    return row.x * v.x + row.y * v.y + row.z * v.z + row.w;
}

static u8 test_skinning_layouts(void) {
    // The shader has these written in it.
    expect_should_be(52, sizeof(SKIN_SOURCE_VERTEX));
    expect_should_be(16, sizeof(SKIN_CHUNK));
    expect_should_be(48, sizeof(SKIN_JOINT_ROWS));
    expect_should_be(60, sizeof(Vertex3D));
    expect_should_be(12, offsetof(Vertex3D, normal));
    expect_should_be(48, offsetof(Vertex3D, tangent));
    return true;
}

static u8 test_skinning_weights_add_up(void) {
    random_state = 1;
    Vertex3D vertex = {0};
    vertex.position = (Vector3){{{1.0f, 2.0f, 3.0f}}};
    for (u32 i = 0; i < 10000; ++i) {
        SKIN_VERTEX skin = random_skin();
        SKIN_SOURCE_VERTEX packed;
        skinning_source_vertex_pack(&vertex, &skin, &packed);
        u32 total = 0;
        for (u32 j = 0; j < SKIN_JOINTS_PER_VERTEX; ++j) {
            total += packed.weights[j];
            expect_should_be(skin.joints[j], packed.joints[j]);
            expect_to_be_true(yabs((f32)packed.weights[j] / 65535.0f - skin.weights[j]) < 4.0f / 65535.0f);
        }
        expect_should_be(65535, total);
        expect_float_to_be(3.0f, packed.position.z);
    }
    return true;
}

static u8 test_skinning_rows_match_matrix(void) {
    random_state = 2;
    for (u32 i = 0; i < 100; ++i) {
        Matrice4 matrix = random_matrix();
        Vector3 v = random_vector3(5.0f);
        Vector3 expected = Vector3_transform(v, matrix);
        SKIN_JOINT_ROWS rows;
        skinning_joint_rows(&matrix, &rows);
        expect_to_be_true(yabs(row_dot(rows.rows[0], v) - expected.x) < 1e-4f);
        expect_to_be_true(yabs(row_dot(rows.rows[1], v) - expected.y) < 1e-4f);
        expect_to_be_true(yabs(row_dot(rows.rows[2], v) - expected.z) < 1e-4f);
    }
    return true;
}

static u8 test_skinning_extents_hold_every_vertex(void) {
    random_state = 3;
    static Vertex3D vertices[TEST_VERTICES];
    static SKIN_VERTEX skin[TEST_VERTICES];
    for (u32 i = 0; i < TEST_VERTICES; ++i) {
        vertices[i] = (Vertex3D){0};
        vertices[i].position = random_vector3(2.0f);
        skin[i] = random_skin();
    }

    SKIN_JOINT_BOX boxes[TEST_JOINTS];
    u32 box_count = skinning_joint_boxes(TEST_VERTICES, vertices, skin, 0);
    expect_should_be(TEST_JOINTS - 1u, box_count);
    expect_should_be(box_count, skinning_joint_boxes(TEST_VERTICES, vertices, skin, boxes));

    for (u32 pose = 0; pose < 50; ++pose) {
        Matrice4 matrices[TEST_JOINTS];
        for (u32 j = 0; j < TEST_JOINTS; ++j) {
            matrices[j] = random_matrix();
        }
        Extents3D extents = skinning_posed_extents(box_count, boxes, matrices);
        for (u32 i = 0; i < TEST_VERTICES; ++i) {
            Vector3 posed = Vector3_zero();
            for (u32 j = 0; j < SKIN_JOINTS_PER_VERTEX; ++j) {
                Vector3 at = Vector3_transform(vertices[i].position, matrices[skin[i].joints[j]]);
                posed = Vector3_add(posed, Vector3_multiply_scalar(at, skin[i].weights[j]));
            }
            const f32 slack = 1e-3f;
            expect_to_be_true(posed.x >= extents.min.x - slack && posed.x <= extents.max.x + slack);
            expect_to_be_true(posed.y >= extents.min.y - slack && posed.y <= extents.max.y + slack);
            expect_to_be_true(posed.z >= extents.min.z - slack && posed.z <= extents.max.z + slack);
        }
    }
    return true;
}

void skinning_register_tests(void) {
    test_manager_register_test(test_skinning_layouts, "Skinning: struct sizes match the shader");
    test_manager_register_test(test_skinning_weights_add_up, "Skinning: packed weights add up to exactly 1");
    test_manager_register_test(test_skinning_rows_match_matrix, "Skinning: joint rows match the matrix");
    test_manager_register_test(test_skinning_extents_hold_every_vertex, "Skinning: posed extents hold every vertex");
}
