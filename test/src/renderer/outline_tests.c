#include "outline_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <math/geometry_utils.h>
#include <math/ymath.h>
#include <string.h>
#include <systems/geometry_system.h>

// Reads the way like outline_way() in shader.wgsl.
static Vector3 way_read(const Vertex3D* vertex) {
    const f32 lengths[2] = {Vector3_length(vertex->normal), Vector3_length(vertex->tangent)};
    const Vector3 normal = Vector3_normalized(vertex->normal);
    if (YMIN(lengths[0], lengths[1]) < 0.4f) return normal;
    f32 steps[2], at[2];
    for (u32 i = 0; i < 2; ++i) {
        steps[i] = (f32)(i32)(ylog2(lengths[i] * 2.0f) * 0.5f + 0.1f);
        at[i] = (lengths[i] / (f32)(1u << (2u * (u32)steps[i])) - 1.0f) * 2.0f;
    }
    Vector3 way = {{{at[0], at[1], 1.0f - yabs(at[0]) - yabs(at[1])}}};
    if (way.z < 0.0f) {
        way.x = (1.0f - yabs(at[1])) * (at[0] >= 0.0f ? 1.0f : -1.0f);
        way.y = (1.0f - yabs(at[0])) * (at[1] >= 0.0f ? 1.0f : -1.0f);
    }
    way = Vector3_multiply_scalar(Vector3_normalized(way), 1.0f + (steps[0] + 4.0f * steps[1]) / 15.0f);
    const Vector3 unit = Vector3_normalized(vertex->tangent);
    const Vector3 tangent = Vector3_normalized(Vector3_sub(unit, Vector3_multiply_scalar(normal, Vector3_dot(unit, normal))));
    const Vector3 bitangent = Vector3_cross(normal, tangent);
    return Vector3_add(Vector3_add(Vector3_multiply_scalar(tangent, way.x), Vector3_multiply_scalar(bitangent, way.y)), Vector3_multiply_scalar(normal, way.z));
}

static b8 is_near(Vector3 a, Vector3 b, f32 tolerance) {
    const b8 result = Vector3_length(Vector3_sub(a, b)) <= tolerance;
    if (!result) PRINT_ERROR("%f %f %f isn't %f %f %f.", a.x, a.y, a.z, b.x, b.y, b.z);
    return result;
}

// The corners of a box: the faces' own vertices go the same way, so the outline has no gaps, and each side is one width away.
static u8 test_outline_box(void) {
    GEOMETRY_CONFIG box = geometry_system_generate_cube_config(2.0f, 4.0f, 6.0f, 1.0f, 1.0f, 0, 0);
    Vertex3D* vertices = box.vertices;
    Vertex3D before[24];
    ycopy_memory(before, vertices, sizeof(before));
    geometry_outline_ways_write(box.vertex_count, vertices, box.index_count, box.indices);
    for (u32 v = 0; v < 24; ++v) {
        const Vector3 at = vertices[v].position;
        const Vector3 expected = {{{at.x > 0 ? 1.0f : -1.0f, at.y > 0 ? 1.0f : -1.0f, at.z > 0 ? 1.0f : -1.0f}}};
        expect_to_be_true(is_near(way_read(&vertices[v]), expected, 0.01f));
        // Whatever draws only sees what it saw before.
        expect_to_be_true(is_near(Vector3_normalized(vertices[v].normal), before[v].normal, 1e-5f));
    }
    // Again, it stays the same to the last bit.
    ycopy_memory(before, vertices, sizeof(before));
    geometry_outline_ways_write(box.vertex_count, vertices, box.index_count, box.indices);
    expect_to_be_true(memcmp(before, vertices, sizeof(before)) == 0);
    geometry_system_config_dispose(&box);
    return true;
}

// A cloth of two by two squares: inside along the normal, and past the end at the edges. It has no tangents of its own.
static u8 test_outline_cloth(void) {
    Vertex3D vertices[9] = {0};
    u32 indices[24], count = 0;
    for (u32 i = 0; i < 9; ++i) {
        vertices[i].position = (Vector3){{{(f32)(i % 3) - 1.0f, (f32)(i / 3) - 1.0f, 0.0f}}};
        vertices[i].normal = (Vector3){{{0.0f, 0.0f, 1.0f}}};
    }
    for (u32 y = 0; y < 2; ++y) {
        for (u32 x = 0; x < 2; ++x) {
            const u32 at = y * 3 + x, square[6] = {at, at + 1, at + 4, at, at + 4, at + 3};
            for (u32 i = 0; i < 6; ++i) indices[count++] = square[i];
        }
    }
    geometry_outline_ways_write(9, vertices, count, indices);
    for (u32 i = 0; i < 9; ++i) {
        const Vector3 way = way_read(&vertices[i]), at = vertices[i].position;
        if (i == 4) {
            expect_to_be_true(is_near(way, vertices[i].normal, 1e-5f));
            continue;
        }
        // One width past each edge it is at, or a bit more, because lengths are rounded.
        if (at.x != 0.0f) expect_to_be_true(yabs(way.x * at.x - 1.0f) < 0.05f);
        if (at.y != 0.0f) expect_to_be_true(yabs(way.y * at.y - 1.0f) < 0.05f);
        expect_to_be_true(way.z > 0.2f);
    }
    return true;
}

// What can't be worked out stays as it is, also what isn't a mesh.
static u8 test_outline_odd_meshes(void) {
    Vertex3D vertices[4] = {0};
    for (u32 i = 0; i < 4; ++i) vertices[i].position.x = (f32)i;
    vertices[1].normal = (Vector3){{{0.0f, 5.0f, 0.0f}}};
    const u32 line[3] = {0, 1, 2}, outside[3] = {0, 1, 9};
    geometry_outline_ways_write(4, vertices, 3, outside);
    expect_float_to_be(5.0f, vertices[1].normal.y);
    geometry_outline_ways_write(4, vertices, 3, line);
    // Its length would mean something, so it is 1 now.
    expect_float_to_be(1.0f, vertices[1].normal.y);
    expect_float_to_be(0.0f, Vector3_length(vertices[0].normal));
    geometry_outline_ways_write(0, 0, 0, 0);
    // A tip so sharp that the outline would go very far: it is twice as wide there at most.
    const f32 thin = 0.01f;
    vertices[0].position = (Vector3){{{0.0f, 10.0f, 0.0f}}};
    vertices[1].position = (Vector3){{{-thin, 0.0f, thin}}};
    vertices[2].position = (Vector3){{{thin, 0.0f, thin}}};
    vertices[3].position = (Vector3){{{0.0f, 0.0f, -thin}}};
    for (u32 i = 0; i < 4; ++i) vertices[i].normal = Vector3_normalized(Vector3_sub(vertices[i].position, (Vector3){{{0.0f, 1.0f, 0.0f}}}));
    const u32 tip[12] = {0, 1, 2, 0, 2, 3, 0, 3, 1, 1, 3, 2};
    geometry_outline_ways_write(4, vertices, 12, tip);
    const Vector3 way = way_read(&vertices[0]);
    expect_to_be_true(way.y > 1.9f && Vector3_length(way) < 2.01f);
    return true;
}

void outline_register_tests(void) {
    test_manager_register_test(test_outline_box, "Outlines: no gaps at hard edges");
    test_manager_register_test(test_outline_cloth, "Outlines: past the end of cloth");
    test_manager_register_test(test_outline_odd_meshes, "Outlines: meshes without faces, and sharp tips");
}
