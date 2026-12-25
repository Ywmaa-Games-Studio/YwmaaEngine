#include "animation_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <core/ymemory.h>
#include <io/filesystem.h>
#include <resources/loaders/mesh_loader.h>
#include <systems/animation_system.h>
#include <systems/geometry_system.h>
#include <systems/resource_system.h>

#include <stddef.h>
#include <stdio.h>
#include <string.h>

// The build folder, which exists wherever the tests are run from the project's root.
#define TEST_DIR ".zig-cache/animation_test"
#define TEST_GLTF_PATH TEST_DIR "/./animation_test.gltf"
#define TEST_Y_MESH_PATH TEST_DIR "/./animation_test.y_mesh"

#define ROOT 0
#define TIP 1

// The binary buffer of the sample model. Only 4 byte types and whole groups of 4, so no padding.
typedef struct SAMPLE_BUFFER {
    f32 positions[4][3];
    f32 uvs[4][2];
    u8 joints[4][4];
    f32 weights[4][4];
    u16 indices[6];
    f32 inverse_bind[2][16];
    f32 times_one[2];
    f32 rotations[2][4];
    f32 translations[2][3];
    f32 times_two[2];
    f32 scales[6][3];
} SAMPLE_BUFFER;

// Two joints, one above the other, under a node (not a joint) that lifts them by 5 along z. The skin
// lists the child first. Vertex 3 is the same as vertex 0 except for its joint.
static const SAMPLE_BUFFER sample_buffer = {
    .positions = {{0, 0, 5}, {1, 0, 5}, {0, 2, 5}, {0, 0, 5}},
    .uvs = {{0, 0}, {1, 0}, {0, 1}, {0, 0}},
    // Indices into the skin's joints: 0 is the tip, 1 the root.
    .joints = {{1, 0, 0, 0}, {1, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}},
    .weights = {{1, 0, 0, 0}, {0.5f, 0.5f, 0, 0}, {2, 0, 0, 0}, {1, 0, 0, 0}},
    .indices = {0, 2, 1, 3, 2, 1},
    .inverse_bind = {
        {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, -5, 1},
        {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -5, 1}},
    .times_one = {0, 1},
    // No turn, then 90 degrees around z.
    .rotations = {{0, 0, 0, 1}, {0, 0, 0.70710678f, 0.70710678f}},
    .translations = {{0, 0, 0}, {2, 0, 0}},
    .times_two = {0, 2},
    // Cubic: in tangent, value, out tangent for each key.
    .scales = {{0, 0, 0}, {1, 1, 1}, {1, 1, 1}, {2, 2, 2}, {3, 3, 3}, {0, 0, 0}},
};

static const char* sample_json =
    "{\"asset\":{\"version\":\"2.0\"},"
    "\"nodes\":["
    "{\"name\":\"armature\",\"translation\":[0,0,5],\"children\":[1]},"
    "{\"name\":\"root\",\"children\":[2]},"
    "{\"name\":\"tip\",\"translation\":[0,1,0]},"
    "{\"name\":\"body\",\"mesh\":0,\"skin\":0}],"
    "\"meshes\":[{\"name\":\"body\",\"primitives\":[{\"attributes\":{\"POSITION\":0,\"TEXCOORD_0\":1,\"JOINTS_0\":2,\"WEIGHTS_0\":3},\"indices\":4}]}],"
    "\"skins\":[{\"joints\":[2,1],\"inverseBindMatrices\":5}],"
    "\"animations\":["
    "{\"name\":\"bend\",\"samplers\":["
    "{\"input\":6,\"output\":7},{\"input\":6,\"output\":8,\"interpolation\":\"STEP\"}],"
    "\"channels\":["
    "{\"sampler\":0,\"target\":{\"node\":2,\"path\":\"rotation\"}},"
    "{\"sampler\":1,\"target\":{\"node\":1,\"path\":\"translation\"}},"
    "{\"sampler\":1,\"target\":{\"node\":0,\"path\":\"translation\"}}]},"
    "{\"name\":\"grow\",\"samplers\":[{\"input\":9,\"output\":10,\"interpolation\":\"CUBICSPLINE\"}],"
    "\"channels\":[{\"sampler\":0,\"target\":{\"node\":2,\"path\":\"scale\"}}]}],"
    "\"accessors\":["
    "{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\",\"min\":[0,0,5],\"max\":[1,2,5]},"
    "{\"bufferView\":1,\"componentType\":5126,\"count\":4,\"type\":\"VEC2\"},"
    "{\"bufferView\":2,\"componentType\":5121,\"count\":4,\"type\":\"VEC4\"},"
    "{\"bufferView\":3,\"componentType\":5126,\"count\":4,\"type\":\"VEC4\"},"
    "{\"bufferView\":4,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"},"
    "{\"bufferView\":5,\"componentType\":5126,\"count\":2,\"type\":\"MAT4\"},"
    "{\"bufferView\":6,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\"},"
    "{\"bufferView\":7,\"componentType\":5126,\"count\":2,\"type\":\"VEC4\"},"
    "{\"bufferView\":8,\"componentType\":5126,\"count\":2,\"type\":\"VEC3\"},"
    "{\"bufferView\":9,\"componentType\":5126,\"count\":2,\"type\":\"SCALAR\"},"
    "{\"bufferView\":10,\"componentType\":5126,\"count\":6,\"type\":\"VEC3\"}],";

static void base64_encode(const u8* data, u64 size, char* out) {
    static const char* digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (u64 i = 0; i < size; i += 3) {
        u32 left = size - i;
        u32 bits = (u32)data[i] << 16 | (left > 1 ? (u32)data[i + 1] << 8 : 0) | (left > 2 ? (u32)data[i + 2] : 0);
        *out++ = digits[bits >> 18 & 63];
        *out++ = digits[bits >> 12 & 63];
        *out++ = left > 1 ? digits[bits >> 6 & 63] : '=';
        *out++ = left > 2 ? digits[bits & 63] : '=';
    }
    *out = 0;
}

static b8 sample_model_write(void) {
    static char base64[(sizeof(SAMPLE_BUFFER) + 2) / 3 * 4 + 1];
    static char json[8192];
    base64_encode((const u8*)&sample_buffer, sizeof(SAMPLE_BUFFER), base64);

#define VIEW(member) (u32) offsetof(SAMPLE_BUFFER, member), (u32)sizeof(sample_buffer.member)
    const u32 views[11][2] = {
        {VIEW(positions)}, {VIEW(uvs)}, {VIEW(joints)}, {VIEW(weights)}, {VIEW(indices)}, {VIEW(inverse_bind)},
        {VIEW(times_one)}, {VIEW(rotations)}, {VIEW(translations)}, {VIEW(times_two)}, {VIEW(scales)}};
#undef VIEW

    int length = snprintf(json, sizeof(json), "%s\"bufferViews\":[", sample_json);
    for (u32 i = 0; i < 11; ++i) {
        length += snprintf(json + length, sizeof(json) - length, "%s{\"buffer\":0,\"byteOffset\":%u,\"byteLength\":%u}",
                           i ? "," : "", views[i][0], views[i][1]);
    }
    length += snprintf(json + length, sizeof(json) - length,
                       "],\"buffers\":[{\"byteLength\":%u,\"uri\":\"data:application/octet-stream;base64,%s\"}]}",
                       (u32)sizeof(SAMPLE_BUFFER), base64);

    FILE_HANDLE f;
    if (!filesystem_open(TEST_GLTF_PATH, FILE_MODE_WRITE, true, &f)) {
        return false;
    }
    u64 written = 0;
    b8 result = filesystem_write(&f, length, json, &written);
    filesystem_close(&f);
    return result;
}

// Where a vertex, bound to one joint, is in a pose.
static Vector3 skinned(const SKELETON* skeleton, const JOINT_POSE* pose, u32 joint, Vector3 position) {
    Matrice4 joints[2], skin[2];
    animation_pose_matrices(skeleton, pose, joints, skin);
    return Vector3_multiply_Matrice4(position, skin[joint]);
}

#define expect_vector3(ex, ey, ez, actual) \
    {                                      \
        Vector3 v = (actual);              \
        expect_float_to_be(ex, v.x);       \
        expect_float_to_be(ey, v.y);       \
        expect_float_to_be(ez, v.z);       \
    }

static u8 check_geometry(const RESOURCE* resource) {
    expect_should_be(1, (i32)resource->data_size);
    const GEOMETRY_CONFIG* g = (const GEOMETRY_CONFIG*)resource->data;
    // Six corners: the repeated ones are merged, the two that differ only in their joint are not.
    expect_should_be(4, (i32)g->vertex_count);
    expect_should_be(6, (i32)g->index_count);
    expect_to_be_true(g->skin_vertices != 0);

    const Vertex3D* vertices = g->vertices;
    const u32* indices = g->indices;
    for (u32 i = 0; i < 6; ++i) {
        u32 source = sample_buffer.indices[i];
        const SKIN_VERTEX* skin = &g->skin_vertices[indices[i]];
        expect_float_to_be(sample_buffer.positions[source][1], vertices[indices[i]].position.y);
        // glTF counts v from the top. The file has no normals, so they come from the faces.
        expect_float_to_be(1.0f - sample_buffer.uvs[source][1], vertices[indices[i]].texcoord.y);
        expect_float_to_be(-1.0f, vertices[indices[i]].normal.z);
        // The skin's first joint is the skeleton's second one.
        u32 first_joint = sample_buffer.joints[source][0] == 0 ? TIP : ROOT;
        expect_should_be(first_joint, (u32)skin->joints[0]);
        // Weights add up to 1.
        expect_float_to_be(source == 1 ? 0.5f : 1.0f, skin->weights[0]);
        expect_float_to_be(source == 1 ? 0.5f : 0.0f, skin->weights[1]);
    }
    return true;
}

static u8 check_poses(const SKELETON* skeleton) {
    expect_to_be_true(skeleton != 0);
    expect_should_be(2, (i32)skeleton->joint_count);
    expect_to_be_true(strcmp(skeleton->joints[ROOT].name, "root") == 0);
    expect_to_be_true(strcmp(skeleton->joints[TIP].name, "tip") == 0);
    expect_should_be(-1, skeleton->joints[ROOT].parent);
    expect_should_be(ROOT, skeleton->joints[TIP].parent);

    expect_should_be(2, (i32)skeleton->clip_count);
    const ANIMATION_CLIP* bend = &skeleton->clips[0];
    const ANIMATION_CLIP* grow = &skeleton->clips[1];
    expect_to_be_true(strcmp(bend->name, "bend") == 0);
    expect_should_be(2, (i32)bend->channel_count);  // The one moving the armature is left out.
    expect_float_to_be(1.0f, bend->duration);
    expect_float_to_be(2.0f, grow->duration);

    JOINT_POSE pose[2], scratch[2];
    Vector3 top = Vector3_create(0, 2, 5);
    Vector3 side = Vector3_create(1, 0, 5);

    // At rest nothing moves, and the joints are where the armature puts them.
    animation_pose_rest(skeleton, pose);
    expect_vector3(0, 2, 5, skinned(skeleton, pose, TIP, top));
    Matrice4 joints[2];
    animation_pose_matrices(skeleton, pose, joints, 0);
    expect_vector3(0, 1, 5, Vector3_multiply_Matrice4(Vector3_zero(), joints[TIP]));

    // Half way: turned by 45 degrees, and the step has not happened yet.
    animation_clip_sample(skeleton, bend, 0.5f, pose);
    expect_vector3(-0.7071f, 1.7071f, 5, skinned(skeleton, pose, TIP, top));

    animation_clip_sample(skeleton, bend, 1.0f, pose);
    expect_vector3(1, 1, 5, skinned(skeleton, pose, TIP, top));
    // The vertex held by both joints is half way between what each would do.
    Vector3 by_root = skinned(skeleton, pose, ROOT, side);
    Vector3 by_tip = skinned(skeleton, pose, TIP, side);
    expect_vector3(3, 0, 5, by_root);
    expect_vector3(3, 2, 5, by_tip);

    // Outside the keys the first and last ones hold.
    animation_clip_sample(skeleton, bend, 7.0f, pose);
    expect_vector3(1, 1, 5, skinned(skeleton, pose, TIP, top));
    animation_clip_sample(skeleton, bend, -1.0f, pose);
    expect_vector3(0, 2, 5, skinned(skeleton, pose, TIP, top));

    // The cubic spline, with both tangents.
    animation_clip_sample(skeleton, grow, 0.5f, pose);
    expect_float_to_be(1.40625f, pose[TIP].scale.x);
    animation_clip_sample(skeleton, grow, 1.0f, pose);
    expect_float_to_be(1.75f, pose[TIP].scale.y);

    // Playing, then fading from one clip into the other.
    ANIMATION_PLAYER player;
    animation_player_init(&player);
    expect_to_be_false(animation_player_play(&player, skeleton, 2, false, 0.0f));
    expect_to_be_true(animation_player_play(&player, skeleton, 0, false, 0.0f));
    animation_player_update(&player, skeleton, 0.5f);
    animation_player_pose(&player, skeleton, scratch, pose);
    expect_float_to_be(0.382683f, pose[TIP].rotation.z);

    expect_to_be_true(animation_player_play(&player, skeleton, 1, false, 1.0f));
    animation_player_update(&player, skeleton, 0.5f);
    animation_player_pose(&player, skeleton, scratch, pose);
    // Half of each: bend at its end, grow at 0.5 seconds.
    expect_float_to_be(1.0f, pose[ROOT].translation.x);
    expect_float_to_be(0.382683f, pose[TIP].rotation.z);
    expect_float_to_be(1.203125f, pose[TIP].scale.x);

    animation_player_update(&player, skeleton, 0.5f);
    animation_player_pose(&player, skeleton, scratch, pose);
    expect_float_to_be(0.0f, pose[ROOT].translation.x);
    expect_float_to_be(0.0f, pose[TIP].rotation.z);
    expect_float_to_be(1.75f, pose[TIP].scale.x);

    // Looping, forwards and backwards.
    animation_player_init(&player);
    animation_player_play(&player, skeleton, 0, true, 0.0f);
    animation_player_update(&player, skeleton, 2.25f);
    expect_float_to_be(0.25f, player.current.time);
    player.speed = -1.0f;
    animation_player_update(&player, skeleton, 0.5f);
    expect_float_to_be(0.75f, player.current.time);
    return true;
}

static u8 check_load(RESOURCE_LOADER* loader, const char* expected_extension) {
    MESH_RESOURCE_PARAMS params = {0};
    RESOURCE resource = {0};
    expect_to_be_true(loader->load(loader, "animation_test", &params, &resource));
    expect_to_be_true(strstr(resource.full_path, expected_extension) != 0);
    expect_to_be_true(check_geometry(&resource));
    expect_to_be_true(check_poses(params.out_skeleton));

    skeleton_destroy(params.out_skeleton);
    yfree(resource.full_path);
    loader->unload(loader, &resource);
    return true;
}

static u8 test_animation_import_and_poses(void) {
    remove(TEST_Y_MESH_PATH);
    expect_to_be_true(filesystem_create_parent_folders(TEST_GLTF_PATH));
    expect_to_be_true(sample_model_write());

    RESOURCE_SYSTEM_CONFIG config = {.max_loader_count = 16, .asset_base_path = TEST_DIR};
    u64 memory_requirement = 0;
    resource_system_init(&memory_requirement, 0, &config);
    void* state = yallocate(memory_requirement, MEMORY_TAG_ARRAY);
    expect_to_be_true(resource_system_init(&memory_requirement, state, &config));

    RESOURCE_LOADER loader = mesh_resource_loader_create();
    loader.type_path = ".";
    // The first load imports the glTF file, the second one reads the .y_mesh file that wrote.
    b8 imported = check_load(&loader, ".gltf");
    b8 reloaded = imported && check_load(&loader, ".y_mesh");

    resource_system_shutdown(state);
    yfree(state);
    remove(TEST_GLTF_PATH);
    remove(TEST_Y_MESH_PATH);
    expect_to_be_true(imported);
    expect_to_be_true(reloaded);
    return true;
}

void animation_register_tests(void) {
    test_manager_register_test(test_animation_import_and_poses, "Animation: a glTF skeleton is imported, saved, loaded and posed");
}
