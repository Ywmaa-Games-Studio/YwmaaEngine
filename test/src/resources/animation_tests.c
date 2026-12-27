#include "animation_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <core/logger.h>
#include <core/ymemory.h>
#include <math/ymath.h>
#include <memory/scratch_arena.h>
#include <platform/platform.h>
#include <math.h>
#include <systems/animation_clip.h>
#include <systems/animation_system.h>
#include <systems/job_system.h>

#ifndef YANIM_STANDALONE
#include <io/filesystem.h>
#include <io/vfs.h>
#include <resources/loaders/mesh_loader.h>
#include <systems/geometry_system.h>
#include <systems/resource_system.h>
#endif

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(YMEMORY_NO_THREADS) && !defined(YPLATFORM_NONE) && !(defined(YPLATFORM_WEB) && !defined(YJOB_WEB_THREADS))
#include <stdatomic.h>
#define YANIM_TEST_THREADED 1
#else
#define YANIM_TEST_THREADED 0
#endif

#ifndef YANIM_STANDALONE
// The build folder, which exists wherever the tests are run from the project's root.
#define TEST_DIR ".zig-cache/animation_test"
#define TEST_GLTF_PATH TEST_DIR "/models/animation_test.gltf"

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

static u8 check_load(RESOURCE_LOADER* loader) {
    MESH_RESOURCE_PARAMS params = {0};
    RESOURCE resource = {0};
    expect_to_be_true(loader->load(loader, "animation_test", &params, &resource));
    expect_to_be_true(strstr(resource.full_path, "animation_test.gltf") != 0);
    expect_to_be_true(check_geometry(&resource));
    expect_to_be_true(check_poses(params.out_skeleton));

    skeleton_destroy(params.out_skeleton);
    loader->unload(loader, &resource);
    return true;
}

static u8 test_animation_import_and_poses(void) {
    expect_to_be_true(filesystem_create_parent_folders(TEST_GLTF_PATH));
    expect_to_be_true(sample_model_write());

    expect_to_be_true(vfs_mount("cache", TEST_DIR "/cache", false));
    RESOURCE_SYSTEM_CONFIG config = {.max_loader_count = 16, .asset_base_path = TEST_DIR};
    u64 memory_requirement = 0;
    resource_system_init(&memory_requirement, 0, &config);
    void* state = yallocate(memory_requirement, MEMORY_TAG_ARRAY);
    expect_to_be_true(resource_system_init(&memory_requirement, state, &config));

    RESOURCE_LOADER loader = mesh_resource_loader_create();
    // The first load cooks the glTF file, the second one finds it cooked.
    b8 imported = check_load(&loader);
    b8 reloaded = imported && check_load(&loader);

    resource_system_shutdown(state);
    yfree(state);
    remove(TEST_GLTF_PATH);
    vfs_unmount("cache");
    expect_to_be_true(imported);
    expect_to_be_true(reloaded);
    return true;
}
#endif  // YANIM_STANDALONE

// ============================================================================
// Parallel CPU skeletal animation batch tests
// ============================================================================

static b8 anim_jobs_start(u8 frame_workers, u8 io_workers, b8 single_threaded, void** out_state) {
    JOB_SYSTEM_CONFIG cfg = {0};
    cfg.frame_worker_count = frame_workers;
    cfg.io_worker_count = io_workers;
    cfg.single_threaded = single_threaded;
    u64 mem_req = 0;
    if (!job_system_init(&mem_req, 0, &cfg)) {
        return false;
    }
    void* state = yallocate_aligned(mem_req, 64, MEMORY_TAG_ENGINE);
    if (!state) {
        return false;
    }
    if (!job_system_init(&mem_req, state, &cfg)) {
        yfree(state);
        return false;
    }
    *out_state = state;
    return true;
}

static void anim_jobs_stop(void* state) {
    job_system_shutdown(state);
    yfree(state);
}

static void anim_fnv_mix(u64* hash, const void* data, u64 size) {
    const u8* bytes = (const u8*)data;
    u64 h = *hash;
    for (u64 i = 0; i < size; ++i) {
        h ^= (u64)bytes[i];
        h *= 0x100000001B3ULL;
    }
    *hash = h;
}

static SKELETON* synthetic_skeleton_create(u32 joint_count) {
    SKELETON* sk = yallocate_aligned(sizeof(SKELETON), 16, MEMORY_TAG_ARRAY);
    if (!sk) {
        return 0;
    }
    yzero_memory(sk, sizeof(SKELETON));
    sk->joint_count = joint_count;
    sk->joints = yallocate_aligned(sizeof(SKELETON_JOINT) * joint_count, 16, MEMORY_TAG_ARRAY);
    yzero_memory(sk->joints, sizeof(SKELETON_JOINT) * joint_count);

    for (u32 j = 0; j < joint_count; ++j) {
        SKELETON_JOINT* joint = &sk->joints[j];
        snprintf(joint->name, sizeof(joint->name), "joint_%u", j);
        // Hierarchical skeleton where parents always precede children.
        joint->parent = (j == 0) ? -1 : (i32)((j - 1U) / 2U);
        f32 px = (f32)((j % 5U) + 1U) * 0.15f;
        f32 py = (f32)(j % 3U) * 0.25f;
        f32 pz = (f32)((j % 7U) - 3) * 0.1f;
        joint->parent_offset = Matrice4_translation(Vector3_create(px, py, pz));
        joint->inverse_bind = Matrice4_translation(Vector3_create(-px * 0.5f, -py * 0.5f, -pz * 0.5f));
        joint->translation = Vector3_create(0.05f * (f32)(j & 3U), 0.1f, 0.0f);
        f32 angle = 0.08f * (f32)((j % 5U) + 1U);
        joint->rotation = Quaternion_from_axis_angle(Vector3_create(0.0f, 0.0f, 1.0f), angle, false);
        joint->scale = Vector3_create(1.0f, 1.0f, 1.0f);
    }

    // Three clips covering LINEAR (translation + rotation), STEP (translation), and CUBIC (scale).
    sk->clip_count = 3;
    sk->clips = yallocate_aligned(sizeof(ANIMATION_CLIP) * 3, 16, MEMORY_TAG_ARRAY);
    yzero_memory(sk->clips, sizeof(ANIMATION_CLIP) * 3);

    // Clip 0: LINEAR rotation + translation on every other joint (partial channels).
    {
        ANIMATION_CLIP* clip = &sk->clips[0];
        snprintf(clip->name, sizeof(clip->name), "linear_walk");
        clip->duration = 1.5f;
        u32 chan_count = joint_count;
        clip->channel_count = chan_count;
        clip->channels = yallocate_aligned(sizeof(ANIMATION_CHANNEL) * chan_count, 16, MEMORY_TAG_ARRAY);
        yzero_memory(clip->channels, sizeof(ANIMATION_CHANNEL) * chan_count);

        for (u32 i = 0; i < chan_count; ++i) {
            ANIMATION_CHANNEL* ch = &clip->channels[i];
            ch->joint = i;
            ch->interpolation = ANIMATION_INTERPOLATION_LINEAR;
            ch->key_count = 3;
            ch->times = yallocate_aligned(sizeof(f32) * 3, 16, MEMORY_TAG_ARRAY);
            ch->times[0] = 0.0f;
            ch->times[1] = 0.75f;
            ch->times[2] = 1.5f;
            if ((i & 1U) == 0U) {
                ch->path = ANIMATION_PATH_ROTATION;
                ch->values = yallocate_aligned(sizeof(f32) * 12, 16, MEMORY_TAG_ARRAY);
                Quaternion q0 = Quaternion_identity();
                Quaternion q1 = Quaternion_from_axis_angle(Vector3_create(0.0f, 1.0f, 0.0f), 0.35f + 0.02f * (f32)(i % 9U), false);
                Quaternion q2 = Quaternion_from_axis_angle(Vector3_create(1.0f, 0.0f, 0.0f), -0.45f + 0.03f * (f32)(i % 7U), false);
                memcpy(ch->values + 0, q0.elements, sizeof(f32) * 4);
                memcpy(ch->values + 4, q1.elements, sizeof(f32) * 4);
                memcpy(ch->values + 8, q2.elements, sizeof(f32) * 4);
            } else {
                ch->path = ANIMATION_PATH_TRANSLATION;
                ch->values = yallocate_aligned(sizeof(f32) * 9, 16, MEMORY_TAG_ARRAY);
                f32 amp = 0.25f + 0.05f * (f32)(i % 5U);
                ch->values[0] = 0.0f; ch->values[1] = 0.0f; ch->values[2] = 0.0f;
                ch->values[3] = amp;  ch->values[4] = amp * 0.5f; ch->values[5] = -amp * 0.25f;
                ch->values[6] = -amp; ch->values[7] = 0.1f; ch->values[8] = amp * 0.5f;
            }
        }
    }

    // Clip 1: STEP translation on subset of joints.
    {
        ANIMATION_CLIP* clip = &sk->clips[1];
        snprintf(clip->name, sizeof(clip->name), "step_hop");
        clip->duration = 1.0f;
        u32 chan_count = (joint_count + 1U) / 2U;
        clip->channel_count = chan_count;
        clip->channels = yallocate_aligned(sizeof(ANIMATION_CHANNEL) * chan_count, 16, MEMORY_TAG_ARRAY);
        yzero_memory(clip->channels, sizeof(ANIMATION_CHANNEL) * chan_count);

        for (u32 i = 0; i < chan_count; ++i) {
            ANIMATION_CHANNEL* ch = &clip->channels[i];
            ch->joint = i * 2U;
            ch->path = ANIMATION_PATH_TRANSLATION;
            ch->interpolation = ANIMATION_INTERPOLATION_STEP;
            ch->key_count = 3;
            ch->times = yallocate_aligned(sizeof(f32) * 3, 16, MEMORY_TAG_ARRAY);
            ch->times[0] = 0.0f;
            ch->times[1] = 0.4f;
            ch->times[2] = 0.9f;
            ch->values = yallocate_aligned(sizeof(f32) * 9, 16, MEMORY_TAG_ARRAY);
            f32 s = 0.1f * (f32)((i % 6U) + 1U);
            ch->values[0] = 0.0f; ch->values[1] = 0.0f; ch->values[2] = 0.0f;
            ch->values[3] = s;    ch->values[4] = s * 2.0f; ch->values[5] = 0.0f;
            ch->values[6] = 0.0f; ch->values[7] = -s; ch->values[8] = s;
        }
    }

    // Clip 2: CUBIC scale on every third joint.
    {
        ANIMATION_CLIP* clip = &sk->clips[2];
        snprintf(clip->name, sizeof(clip->name), "cubic_pulse");
        clip->duration = 2.0f;
        u32 chan_count = (joint_count + 2U) / 3U;
        clip->channel_count = chan_count;
        clip->channels = yallocate_aligned(sizeof(ANIMATION_CHANNEL) * chan_count, 16, MEMORY_TAG_ARRAY);
        yzero_memory(clip->channels, sizeof(ANIMATION_CHANNEL) * chan_count);

        for (u32 i = 0; i < chan_count; ++i) {
            ANIMATION_CHANNEL* ch = &clip->channels[i];
            ch->joint = i * 3U;
            ch->path = ANIMATION_PATH_SCALE;
            ch->interpolation = ANIMATION_INTERPOLATION_CUBIC;
            ch->key_count = 2;
            ch->times = yallocate_aligned(sizeof(f32) * 2, 16, MEMORY_TAG_ARRAY);
            ch->times[0] = 0.0f;
            ch->times[1] = 2.0f;
            // Cubic layout: [in_tangent, value, out_tangent] per key.
            ch->values = yallocate_aligned(sizeof(f32) * 18, 16, MEMORY_TAG_ARRAY);
            f32 peak = 1.15f + 0.05f * (f32)(i % 4U);
            f32 vals[18] = {
                0.0f, 0.0f, 0.0f,  1.0f, 1.0f, 1.0f,   0.4f, 0.2f, 0.1f,
                -0.2f, 0.1f, 0.3f, peak, peak, 1.0f,   0.0f, 0.0f, 0.0f,
            };
            memcpy(ch->values, vals, sizeof(vals));
        }
    }

    return sk;
}

static void scalar_step_item(const SKELETON* sk, ANIMATION_PLAYER* player, f32 dt, b8 force_eval, JOINT_POSE* out_pose, Matrice4* out_joints, Matrice4* out_skin, b8* out_eval) {
    if (!sk || !player || sk->joint_count == 0) {
        if (out_eval) *out_eval = false;
        return;
    }
    b8 is_moving = dt != 0.0f && ((player->current.clip >= 0 && player->speed != 0.0f) || player->fade_time < player->fade_duration);
    if (is_moving) {
        f32 time_before = player->current.time;
        b8 is_fading = player->fade_time < player->fade_duration;
        animation_player_update(player, sk, dt);
        is_moving = is_fading || player->current.time != time_before;
    }
    if (!is_moving && !force_eval) {
        if (out_eval) *out_eval = false;
        return;
    }
    JOINT_POSE* scratch = yallocate_aligned(sizeof(JOINT_POSE) * sk->joint_count, 16, MEMORY_TAG_ARRAY);
    JOINT_POSE* pose = out_pose ? out_pose : yallocate_aligned(sizeof(JOINT_POSE) * sk->joint_count, 16, MEMORY_TAG_ARRAY);
    Matrice4* joints = out_joints ? out_joints : yallocate_aligned(sizeof(Matrice4) * sk->joint_count, 16, MEMORY_TAG_ARRAY);
    animation_player_pose(player, sk, scratch, pose);
    if (out_joints || out_skin) {
        animation_pose_matrices(sk, pose, joints, out_skin);
    }
    yfree(scratch);
    if (!out_pose) yfree(pose);
    if (!out_joints) yfree(joints);
    if (out_eval) *out_eval = true;
}

static void init_diverse_players(u32 count, const SKELETON* small_sk, const SKELETON* large_sk, ANIMATION_PLAYER* players, const SKELETON** skels, b8 mix_large) {
    for (u32 i = 0; i < count; ++i) {
        const SKELETON* sk = (mix_large && (i % 3U == 2U)) ? large_sk : small_sk;
        skels[i] = sk;
        ANIMATION_PLAYER* p = &players[i];
        animation_player_init(p);

        i32 mode = (i32)(i % 7U);
        switch (mode) {
            case 0:
                animation_player_play(p, sk, 0, true, 0.0f);
                p->current.time = 0.07f * (f32)(i % 13U);
                p->speed = 1.0f;
                break;
            case 1:
                animation_player_play(p, sk, 1, true, 0.0f);
                p->current.time = 0.11f * (f32)(i % 9U);
                p->speed = -0.85f;
                break;
            case 2:
                animation_player_play(p, sk, 2, false, 0.0f);
                p->current.time = 0.25f * (f32)(i % 8U);
                p->speed = 1.25f;
                break;
            case 3:
                // Active cross-fade between clip 0 and clip 1.
                animation_player_play(p, sk, 0, true, 0.0f);
                p->current.time = 0.3f + 0.05f * (f32)(i % 11U);
                animation_player_play(p, sk, 1, true, 0.6f);
                p->fade_time = 0.15f + 0.02f * (f32)(i % 10U);
                p->speed = 1.0f;
                break;
            case 4:
                // Active cross-fade from clip 2 to clip 0 with negative speed.
                animation_player_play(p, sk, 2, true, 0.0f);
                p->current.time = 1.1f;
                animation_player_play(p, sk, 0, true, 0.8f);
                p->fade_time = 0.2f;
                p->speed = -1.0f;
                break;
            case 5:
                // Rest pose fading into clip 2.
                animation_player_play(p, sk, 2, true, 0.5f);
                p->fade_time = 0.1f;
                p->speed = 0.5f;
                break;
            default:
                // Pure rest pose / paused clip.
                if ((i & 1U) == 0U) {
                    animation_player_play(p, sk, 0, true, 0.0f);
                    p->current.time = 0.4f;
                    p->speed = 0.0f;
                }
                break;
        }
    }
}

static u8 test_animation_batch_unit_and_edge_cases(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    void* job_state = 0;
    expect_to_be_true(anim_jobs_start(2, 1, false, &job_state));

    SKELETON* sk_small = synthetic_skeleton_create(24);
    SKELETON* sk_large = synthetic_skeleton_create(192);
    expect_to_be_true(sk_small != 0 && sk_large != 0);

    // Null / empty batch calls must be safe no-ops.
    animation_batch_evaluate(0, 0, 0.016f, 4, ANIMATION_JOB_OWNER_TAG);
    animation_batch_evaluate(0, 10, 0.016f, 4, ANIMATION_JOB_OWNER_TAG);

    SKELETON sk_zero = {0};
    ANIMATION_PLAYER players[8];
    for (u32 i = 0; i < 8; ++i) {
        animation_player_init(&players[i]);
    }
    animation_player_play(&players[0], sk_small, 0, true, 0.0f);
    animation_player_play(&players[1], sk_small, 0, false, 0.0f);
    players[1].current.time = sk_small->clips[0].duration;  // clamped at end
    animation_player_play(&players[2], sk_small, 1, true, 0.0f);
    animation_player_play(&players[3], sk_large, 0, true, 0.0f);
    animation_player_play(&players[3], sk_large, 2, true, 0.5f);  // active fade on large skeleton
    animation_player_play(&players[4], sk_small, 0, true, 0.0f);
    animation_player_play(&players[5], sk_small, 0, true, 0.0f);

    JOINT_POSE* pose_out = yallocate_aligned(sizeof(JOINT_POSE) * 192, 16, MEMORY_TAG_ARRAY);
    Matrice4* joint_out = yallocate_aligned(sizeof(Matrice4) * 192, 16, MEMORY_TAG_ARRAY);
    Matrice4* skin_out = yallocate_aligned(sizeof(Matrice4) * 192, 16, MEMORY_TAG_ARRAY);
    JOINT_POSE* ref_pose = yallocate_aligned(sizeof(JOINT_POSE) * 192, 16, MEMORY_TAG_ARRAY);
    Matrice4* ref_joint = yallocate_aligned(sizeof(Matrice4) * 192, 16, MEMORY_TAG_ARRAY);
    Matrice4* ref_skin = yallocate_aligned(sizeof(Matrice4) * 192, 16, MEMORY_TAG_ARRAY);

    ANIMATION_PLAYER ref_p3 = players[3];
    ANIMATION_PLAYER ref_p4 = players[4];
    ANIMATION_PLAYER ref_p5 = players[5];

    ANIMATION_BATCH_ITEM items[8];
    yzero_memory(items, sizeof(items));

    // Item 0: delta = 0, force_evaluate = false -> skipped.
    items[0] = (ANIMATION_BATCH_ITEM){.skeleton = sk_small, .player = &players[0], .out_skin_matrices = skin_out, .force_evaluate = false, .evaluated = true};
    // Item 1: non-looping clip clamped at end -> skipped when force_evaluate = false.
    items[1] = (ANIMATION_BATCH_ITEM){.skeleton = sk_small, .player = &players[1], .out_skin_matrices = skin_out, .force_evaluate = false, .evaluated = true};
    // Item 2: zero-joint skeleton -> skipped safely.
    items[2] = (ANIMATION_BATCH_ITEM){.skeleton = &sk_zero, .player = &players[2], .force_evaluate = true, .evaluated = true};
    // Item 3: null skeleton -> skipped safely.
    items[3] = (ANIMATION_BATCH_ITEM){.skeleton = 0, .player = &players[2], .force_evaluate = true, .evaluated = true};
    // Item 4: null player -> skipped safely.
    items[4] = (ANIMATION_BATCH_ITEM){.skeleton = sk_small, .player = 0, .force_evaluate = true, .evaluated = true};
    // Item 5: force_evaluate = true with delta = 0 and only out_pose.
    items[5] = (ANIMATION_BATCH_ITEM){.skeleton = sk_small, .player = &players[0], .out_pose = pose_out, .force_evaluate = true};

    animation_batch_evaluate(items, 6, 0.0f, 1, ANIMATION_JOB_OWNER_TAG);
    expect_to_be_false(items[0].evaluated);
    expect_to_be_false(items[1].evaluated);
    expect_to_be_false(items[2].evaluated);
    expect_to_be_false(items[3].evaluated);
    expect_to_be_false(items[4].evaluated);
    expect_to_be_true(items[5].evaluated);

    // Output pointer combinations vs scalar reference (fading large skeleton + joint/skin matrices).
    items[0] = (ANIMATION_BATCH_ITEM){.skeleton = sk_large, .player = &players[3], .out_joint_matrices = joint_out, .out_skin_matrices = skin_out, .out_pose = pose_out, .force_evaluate = false};
    animation_batch_evaluate(items, 1, 0.05f, 1, 0);  // default grain/owner_tag
    expect_to_be_true(items[0].evaluated);
    b8 ref_eval = false;
    scalar_step_item(sk_large, &ref_p3, 0.05f, false, ref_pose, ref_joint, ref_skin, &ref_eval);
    expect_to_be_true(ref_eval);
    expect_should_be(0, memcmp(&players[3], &ref_p3, sizeof(ANIMATION_PLAYER)));
    expect_should_be(0, memcmp(pose_out, ref_pose, sizeof(JOINT_POSE) * 192));
    expect_should_be(0, memcmp(joint_out, ref_joint, sizeof(Matrice4) * 192));
    expect_should_be(0, memcmp(skin_out, ref_skin, sizeof(Matrice4) * 192));

    // Only out_joint_matrices (no out_skin_matrices, no out_pose).
    items[0] = (ANIMATION_BATCH_ITEM){.skeleton = sk_small, .player = &players[4], .out_joint_matrices = joint_out};
    animation_batch_evaluate(items, 1, 0.03f, 1, ANIMATION_JOB_OWNER_TAG);
    expect_to_be_true(items[0].evaluated);
    scalar_step_item(sk_small, &ref_p4, 0.03f, false, 0, ref_joint, 0, &ref_eval);
    expect_should_be(0, memcmp(joint_out, ref_joint, sizeof(Matrice4) * 24));

    // Only out_skin_matrices (no out_joint_matrices, no out_pose).
    items[0] = (ANIMATION_BATCH_ITEM){.skeleton = sk_small, .player = &players[5], .out_skin_matrices = skin_out};
    animation_batch_evaluate(items, 1, 0.03f, 1, ANIMATION_JOB_OWNER_TAG);
    expect_to_be_true(items[0].evaluated);
    scalar_step_item(sk_small, &ref_p5, 0.03f, false, 0, 0, ref_skin, &ref_eval);
    expect_should_be(0, memcmp(skin_out, ref_skin, sizeof(Matrice4) * 24));

    // Scoped quiesce for ANIMATION_JOB_OWNER_TAG completes cleanly.
    job_system_quiesce(ANIMATION_JOB_OWNER_TAG);
    expect_to_be_true(job_system_is_idle());

    yfree(pose_out);
    yfree(joint_out);
    yfree(skin_out);
    yfree(ref_pose);
    yfree(ref_joint);
    yfree(ref_skin);
    skeleton_destroy(sk_small);
    skeleton_destroy(sk_large);
    anim_jobs_stop(job_state);
    scratch_arena_shutdown();
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_animation_batch_unit_and_edge_cases"));
    return true;
}

typedef struct DET_RUN_RESULT {
    u64 checksum;
    Matrice4* skin_flat;
    u32 total_joints;
} DET_RUN_RESULT;

static b8 run_animation_determinism_pass(
    u32 count,
    u32 ticks,
    const SKELETON* small_sk,
    const SKELETON* large_sk,
    b8 use_scalar,
    b8 init_jobs,
    u8 workers,
    b8 single_threaded,
    u32 grain,
    DET_RUN_RESULT* out) {
    void* job_state = 0;
    if (init_jobs && !anim_jobs_start(workers, 1, single_threaded, &job_state)) {
        return false;
    }

    ANIMATION_PLAYER* players = yallocate_aligned(sizeof(ANIMATION_PLAYER) * count, 16, MEMORY_TAG_ARRAY);
    const SKELETON** skels = yallocate_aligned(sizeof(const SKELETON*) * count, 16, MEMORY_TAG_ARRAY);
    ANIMATION_BATCH_ITEM* items = yallocate_aligned(sizeof(ANIMATION_BATCH_ITEM) * count, 16, MEMORY_TAG_ARRAY);
    u32* offsets = yallocate_aligned(sizeof(u32) * count, 16, MEMORY_TAG_ARRAY);
    init_diverse_players(count, small_sk, large_sk, players, skels, true);

    u32 total_joints = 0;
    for (u32 i = 0; i < count; ++i) {
        offsets[i] = total_joints;
        total_joints += skels[i]->joint_count;
    }

    Matrice4* skins = yallocate_aligned(sizeof(Matrice4) * total_joints, 16, MEMORY_TAG_ARRAY);
    yzero_memory(skins, sizeof(Matrice4) * total_joints);

    for (u32 t = 0; t < ticks; ++t) {
        // Trigger new cross-fades mid-run.
        if (t == 7) {
            for (u32 i = 0; i < count; i += 5) {
                animation_player_play(&players[i], skels[i], (i32)((i + t) % 3U), true, 0.35f);
            }
        }
        if (t == 14) {
            for (u32 i = 1; i < count; i += 6) {
                animation_player_play(&players[i], skels[i], -1, false, 0.25f);
            }
        }

        f32 dt = 1.0f / 60.0f + (f32)(t % 3U) * 0.005f;
        if (use_scalar) {
            for (u32 i = 0; i < count; ++i) {
                b8 eval = false;
                scalar_step_item(skels[i], &players[i], dt, (t == 0), 0, 0, skins + offsets[i], &eval);
                items[i].evaluated = eval;
            }
        } else {
            for (u32 i = 0; i < count; ++i) {
                items[i] = (ANIMATION_BATCH_ITEM){
                    .skeleton = skels[i],
                    .player = &players[i],
                    .out_joint_matrices = 0,
                    .out_skin_matrices = skins + offsets[i],
                    .out_pose = 0,
                    .force_evaluate = (t == 0),
                    .evaluated = false,
                };
            }
            animation_batch_evaluate(items, count, dt, grain, ANIMATION_JOB_OWNER_TAG);
        }
    }

    u64 hash = 0xCBF29CE484222325ULL;
    for (u32 i = 0; i < count; ++i) {
        anim_fnv_mix(&hash, &items[i].evaluated, sizeof(items[i].evaluated));
        anim_fnv_mix(&hash, &players[i], sizeof(players[i]));
    }
    anim_fnv_mix(&hash, skins, sizeof(Matrice4) * total_joints);

    out->checksum = hash;
    out->skin_flat = skins;
    out->total_joints = total_joints;

    yfree(players);
    yfree(skels);
    yfree(items);
    yfree(offsets);
    if (job_state) {
        anim_jobs_stop(job_state);
    }
    scratch_arena_shutdown();
    return true;
}

static u8 test_animation_batch_determinism_1_vs_n(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    SKELETON* sk_small = synthetic_skeleton_create(24);
    SKELETON* sk_large = synthetic_skeleton_create(192);
    expect_to_be_true(sk_small != 0 && sk_large != 0);

    const u32 count = 128U;
    const u32 ticks = 20U;
    DET_RUN_RESULT ref = {0}, cur = {0};

    // Scalar reference.
    expect_to_be_true(run_animation_determinism_pass(count, ticks, sk_small, sk_large, true, false, 0, true, 1, &ref));

    // Uninitialized job_system fallback.
    expect_to_be_true(run_animation_determinism_pass(count, ticks, sk_small, sk_large, false, false, 0, true, 4, &cur));
    expect_should_be(ref.checksum, cur.checksum);
    expect_should_be(0, memcmp(ref.skin_flat, cur.skin_flat, sizeof(Matrice4) * ref.total_joints));
    yfree(cur.skin_flat);

    // Runtime single_threaded = true.
    expect_to_be_true(run_animation_determinism_pass(count, ticks, sk_small, sk_large, false, true, 0, true, 4, &cur));
    expect_should_be(ref.checksum, cur.checksum);
    expect_should_be(0, memcmp(ref.skin_flat, cur.skin_flat, sizeof(Matrice4) * ref.total_joints));
    yfree(cur.skin_flat);

    // Inline count <= grain (grain = 256).
    expect_to_be_true(run_animation_determinism_pass(count, ticks, sk_small, sk_large, false, true, 4, false, 256, &cur));
    expect_should_be(ref.checksum, cur.checksum);
    expect_should_be(0, memcmp(ref.skin_flat, cur.skin_flat, sizeof(Matrice4) * ref.total_joints));
    yfree(cur.skin_flat);

#if YANIM_TEST_THREADED
    static const u8 worker_counts[] = {2, 4, 8};
    static const u32 grains[] = {1, 4};
    for (u32 wi = 0; wi < 3; ++wi) {
        for (u32 gi = 0; gi < 2; ++gi) {
            expect_to_be_true(run_animation_determinism_pass(count, ticks, sk_small, sk_large, false, true, worker_counts[wi], false, grains[gi], &cur));
            expect_should_be(ref.checksum, cur.checksum);
            expect_should_be(0, memcmp(ref.skin_flat, cur.skin_flat, sizeof(Matrice4) * ref.total_joints));
            yfree(cur.skin_flat);
        }
    }
#endif

    yfree(ref.skin_flat);
    skeleton_destroy(sk_small);
    skeleton_destroy(sk_large);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_animation_batch_determinism_1_vs_n"));
    return true;
}

#if YANIM_TEST_THREADED
typedef struct SCRATCH_WARM_CTX {
    _Atomic u32 warmed_mask;
    u32 full_mask;
    f64 end_time;
} SCRATCH_WARM_CTX;

static b8 scratch_warm_is_done(SCRATCH_WARM_CTX* ctx) {
    return atomic_load_explicit(&ctx->warmed_mask, memory_order_acquire) == ctx->full_mask || platform_get_absolute_time() > ctx->end_time;
}

// Keeps its worker until all have one of these jobs, so that none is left out, also on a busy computer.
static void scratch_warm_job(void* ctx_ptr, u32 worker_index) {
    SCRATCH_WARM_CTX* ctx = (SCRATCH_WARM_CTX*)ctx_ptr;
    SCRATCH_SCOPE scope = scratch_arena_begin(0);
    if (scope.arena) {
        (void)scratch_allocate_aligned(&scope, KIBIBYTES(32), 16);
        scratch_arena_end(scope);
        atomic_fetch_or_explicit(&ctx->warmed_mask, 1U << worker_index, memory_order_release);
    }
    while (worker_index != 0U && !scratch_warm_is_done(ctx)) platform_sleep(1);
}

static b8 warm_all_worker_scratch_arenas(u32 worker_count) {
    SCRATCH_WARM_CTX warm = {.full_mask = (1U << (worker_count + 1U)) - 1U, .end_time = platform_get_absolute_time() + 20.0};
    atomic_init(&warm.warmed_mask, 0U);
    // Main thread warms slot 0 directly.
    scratch_warm_job(&warm, 0U);
    YJOB_COUNTER c;
    job_counter_init(&c);
    for (u32 i = 0; i < worker_count; ++i) {
        job_dispatch(scratch_warm_job, &warm, &c, ANIMATION_JOB_OWNER_TAG);
    }
    // Not in job_counter_wait yet: that would take jobs away from the workers.
    while (!scratch_warm_is_done(&warm)) platform_sleep(1);
    job_counter_wait(&c);
    return atomic_load_explicit(&warm.warmed_mask, memory_order_acquire) == warm.full_mask;
}
#endif

static u8 test_animation_batch_zero_steady_allocs(void) {
    YMEMORY_CHECKPOINT cp_life = ymemory_checkpoint_begin();
    void* job_state = 0;
    expect_to_be_true(anim_jobs_start(4, 1, false, &job_state));

    SKELETON* sk_small = synthetic_skeleton_create(24);
    SKELETON* sk_large = synthetic_skeleton_create(192);
    expect_to_be_true(sk_small != 0 && sk_large != 0);

    const u32 count = 128U;
    ANIMATION_PLAYER* players = yallocate_aligned(sizeof(ANIMATION_PLAYER) * count, 16, MEMORY_TAG_ARRAY);
    const SKELETON** skels = yallocate_aligned(sizeof(const SKELETON*) * count, 16, MEMORY_TAG_ARRAY);
    ANIMATION_BATCH_ITEM* items = yallocate_aligned(sizeof(ANIMATION_BATCH_ITEM) * count, 16, MEMORY_TAG_ARRAY);
    Matrice4* skins_small = yallocate_aligned(sizeof(Matrice4) * count * 24U, 16, MEMORY_TAG_ARRAY);
    Matrice4* skins_large = yallocate_aligned(sizeof(Matrice4) * count * 192U, 16, MEMORY_TAG_ARRAY);

    // 1. Small skeleton (24 joints, stack path): strictly ZERO allocations even on COLD workers.
    init_diverse_players(count, sk_small, sk_small, players, skels, false);
    for (u32 i = 0; i < count; ++i) {
        items[i] = (ANIMATION_BATCH_ITEM){.skeleton = sk_small, .player = &players[i], .out_skin_matrices = skins_small + (u64)i * 24U};
    }
    {
        YMEMORY_CHECKPOINT cp_hot = ymemory_checkpoint_begin();
        MEMORY_HEAP_STATS hbefore, hafter;
        ymemory_heap_stats(&hbefore);
        memory_system_lock(true);
        for (u32 f = 0; f < 50; ++f) {
            animation_batch_evaluate(items, count, 1.0f / 60.0f, 4, ANIMATION_JOB_OWNER_TAG);
        }
        memory_system_lock(false);
        ymemory_heap_stats(&hafter);
        expect_should_be(hbefore.total_allocations, hafter.total_allocations);
        expect_to_be_true(ymemory_checkpoint_end(&cp_hot, "animation stack path zero allocs (cold)"));
    }

    // 2. Large skeleton (192 joints, scratch_arena path): warm once, then strictly ZERO allocations.
    init_diverse_players(count, sk_large, sk_large, players, skels, false);
    for (u32 i = 0; i < count; ++i) {
        items[i] = (ANIMATION_BATCH_ITEM){.skeleton = sk_large, .player = &players[i], .out_skin_matrices = skins_large + (u64)i * 192U};
    }
#if YANIM_TEST_THREADED
    expect_to_be_true(warm_all_worker_scratch_arenas(job_system_worker_count()));
#else
    animation_batch_evaluate(items, count, 1.0f / 60.0f, 4, ANIMATION_JOB_OWNER_TAG);
#endif
    {
        YMEMORY_CHECKPOINT cp_hot = ymemory_checkpoint_begin();
        MEMORY_HEAP_STATS hbefore, hafter;
        ymemory_heap_stats(&hbefore);
        memory_system_lock(true);
        for (u32 f = 0; f < 50; ++f) {
            animation_batch_evaluate(items, count, 1.0f / 60.0f, 4, ANIMATION_JOB_OWNER_TAG);
        }
        memory_system_lock(false);
        ymemory_heap_stats(&hafter);
        expect_should_be(hbefore.total_allocations, hafter.total_allocations);
        expect_to_be_true(ymemory_checkpoint_end(&cp_hot, "animation scratch_arena path zero allocs (warm)"));
    }

    yfree(players);
    yfree(skels);
    yfree(items);
    yfree(skins_small);
    yfree(skins_large);
    skeleton_destroy(sk_small);
    skeleton_destroy(sk_large);
    anim_jobs_stop(job_state);
    scratch_arena_shutdown();
    expect_to_be_true(ymemory_checkpoint_end(&cp_life, "test_animation_batch_zero_steady_allocs"));
    return true;
}

static int anim_cmp_f64(const void* a, const void* b) {
    f64 da = *(const f64*)a;
    f64 db = *(const f64*)b;
    return (da > db) - (da < db);
}

static b8 bench_anim_100(u32 joint_count, u8 workers, b8 single_threaded, f64* out_median_ms, u64* out_checksum) {
    void* job_state = 0;
    if (!anim_jobs_start(workers, 1, single_threaded, &job_state)) {
        return false;
    }
    SKELETON* sk = synthetic_skeleton_create(joint_count);
    const u32 count = 100U;
    ANIMATION_PLAYER* players = yallocate_aligned(sizeof(ANIMATION_PLAYER) * count, 16, MEMORY_TAG_ARRAY);
    const SKELETON** skels = yallocate_aligned(sizeof(const SKELETON*) * count, 16, MEMORY_TAG_ARRAY);
    ANIMATION_BATCH_ITEM* items = yallocate_aligned(sizeof(ANIMATION_BATCH_ITEM) * count, 16, MEMORY_TAG_ARRAY);
    Matrice4* skins = yallocate_aligned(sizeof(Matrice4) * count * joint_count, 16, MEMORY_TAG_ARRAY);

    init_diverse_players(count, sk, sk, players, skels, false);
    for (u32 i = 0; i < count; ++i) {
        items[i] = (ANIMATION_BATCH_ITEM){.skeleton = sk, .player = &players[i], .out_skin_matrices = skins + (u64)i * joint_count, .force_evaluate = true};
    }

    // Warmup.
    for (u32 i = 0; i < 5; ++i) {
        animation_batch_evaluate(items, count, 1.0f / 60.0f, 4, ANIMATION_JOB_OWNER_TAG);
    }

    // Reset to identical initial state for checksum parity across thread counts.
    init_diverse_players(count, sk, sk, players, skels, false);
    enum { ROUNDS = 31 };
    f64 times_ms[ROUNDS];
    for (u32 r = 0; r < ROUNDS; ++r) {
        f64 t0 = platform_get_absolute_time();
        animation_batch_evaluate(items, count, 1.0f / 60.0f, 4, ANIMATION_JOB_OWNER_TAG);
        f64 t1 = platform_get_absolute_time();
        times_ms[r] = (t1 - t0) * 1000.0;
    }

    qsort(times_ms, ROUNDS, sizeof(f64), anim_cmp_f64);
    *out_median_ms = times_ms[ROUNDS / 2];

    u64 hash = 0xCBF29CE484222325ULL;
    anim_fnv_mix(&hash, skins, sizeof(Matrice4) * count * joint_count);
    *out_checksum = hash;

    yfree(players);
    yfree(skels);
    yfree(items);
    yfree(skins);
    skeleton_destroy(sk);
    anim_jobs_stop(job_state);
    scratch_arena_shutdown();
    return true;
}

static u8 test_animation_batch_tsan_and_scaling_stress(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    SKELETON* sk_small = synthetic_skeleton_create(24);
    SKELETON* sk_large = synthetic_skeleton_create(192);
    expect_to_be_true(sk_small != 0 && sk_large != 0);

    // High-contention 256-character grain=1 stress across small (stack) & large (scratch_arena) skeletons.
    {
        void* job_state = 0;
        expect_to_be_true(anim_jobs_start(4, 1, false, &job_state));
        const u32 count = 256U;
        ANIMATION_PLAYER* players = yallocate_aligned(sizeof(ANIMATION_PLAYER) * count, 16, MEMORY_TAG_ARRAY);
        const SKELETON** skels = yallocate_aligned(sizeof(const SKELETON*) * count, 16, MEMORY_TAG_ARRAY);
        ANIMATION_BATCH_ITEM* items = yallocate_aligned(sizeof(ANIMATION_BATCH_ITEM) * count, 16, MEMORY_TAG_ARRAY);
        u32* offsets = yallocate_aligned(sizeof(u32) * count, 16, MEMORY_TAG_ARRAY);
        init_diverse_players(count, sk_small, sk_large, players, skels, true);

        u32 total_joints = 0;
        for (u32 i = 0; i < count; ++i) {
            offsets[i] = total_joints;
            total_joints += skels[i]->joint_count;
        }
        Matrice4* skins = yallocate_aligned(sizeof(Matrice4) * total_joints, 16, MEMORY_TAG_ARRAY);

        for (u32 f = 0; f < 16; ++f) {
            for (u32 i = 0; i < count; ++i) {
                if (f == 8 && (i % 4U == 0U)) {
                    animation_player_play(&players[i], skels[i], (i32)((i + f) % 3U), true, 0.3f);
                }
                items[i] = (ANIMATION_BATCH_ITEM){.skeleton = skels[i], .player = &players[i], .out_skin_matrices = skins + offsets[i]};
            }
            animation_batch_evaluate(items, count, 1.0f / 60.0f, 1, ANIMATION_JOB_OWNER_TAG);
        }

        yfree(players);
        yfree(skels);
        yfree(items);
        yfree(offsets);
        yfree(skins);
        anim_jobs_stop(job_state);
        scratch_arena_shutdown();
    }

    skeleton_destroy(sk_small);
    skeleton_destroy(sk_large);

    // 100-character 1-thread vs N-thread CPU batch benchmark (24-joint Fox-scale & 64-joint humanoid-scale).
    static const u32 bench_joints[] = {24U, 64U};
    for (u32 bi = 0; bi < 2; ++bi) {
        u32 jc = bench_joints[bi];
        f64 ms_1 = 0.0, ms_n = 0.0;
        u64 sum_1 = 0, sum_n = 0;
        expect_to_be_true(bench_anim_100(jc, 0, true, &ms_1, &sum_1));
#if YANIM_TEST_THREADED
        i32 cores = platform_get_processor_count();
        u8 workers = (cores > 2) ? (u8)(cores - 1 > 8 ? 8 : cores - 1) : 2;
        expect_to_be_true(bench_anim_100(jc, workers, false, &ms_n, &sum_n));
        expect_should_be(sum_1, sum_n);
        PRINT_INFO("[ANIM BENCH] 100 chars x %u joints: 1T=%.3f ms, %uW+caller=%.3f ms, speedup=%.2fx, checksum=MATCH",
                   jc, ms_1, (u32)workers, ms_n, ms_n > 0.0 ? (ms_1 / ms_n) : 0.0);
#else
        (void)ms_n;
        (void)sum_n;
        PRINT_INFO("[ANIM BENCH] 100 chars x %u joints: 1T=%.3f ms (no-threads build)", jc, ms_1);
#endif
    }

    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_animation_batch_tsan_and_scaling_stress"));
    return true;
}

//START Events and own clips
typedef struct TOLD {
    char names[256];
    u32 count;
} TOLD;

static void event_write(const ANIMATION_EVENT* event, void* user_data) {
    TOLD* told = user_data;
    if (told->count < sizeof(told->names) - 1) told->names[told->count++] = event->name[0];
}

static b8 events_are(TOLD* told, const char* names) {
    const b8 same = strcmp(told->names, names) == 0;
    if (!same) PRINT_ERROR("'%s' was told instead of '%s'.", told->names, names);
    memset(told, 0, sizeof(*told));
    return same;
}

static b8 events_clip_make(ANIMATION_CLIP* clip) {
    animation_clip_init(clip, "walk");
    // Not in their order.
    return animation_clip_event_add(clip, &(ANIMATION_EVENT){.time = 1.0f, .name = "end"}) && animation_clip_event_add(clip, &(ANIMATION_EVENT){.time = 0.25f, .name = "left"}) &&
           animation_clip_event_add(clip, &(ANIMATION_EVENT){.time = 0.75f, .name = "right"}) && animation_clip_event_add(clip, &(ANIMATION_EVENT){.time = 0.0f, .name = "start"}) &&
           !animation_clip_event_add(clip, &(ANIMATION_EVENT){.time = -1.0f}) && !animation_clip_event_add(clip, &(ANIMATION_EVENT){.time = NAN});
}

static u8 test_animation_events(void) {
    ANIMATION_CLIP clip;
    expect_to_be_true(events_clip_make(&clip) && clip.event_count == 4 && clip.duration == 1.0f);
    TOLD told = {0};

    // Once, from the beginning to the end, and nothing after it.
    ANIMATION_LAYER layer = {.clip = 0, .loop = false};
    expect_to_be_false(animation_layer_advance(&layer, &clip, 0.25f, event_write, &told));
    expect_to_be_true(events_are(&told, "s"));  // The one at 0.25 is told when the time leaves it.
    expect_to_be_false(animation_layer_advance(&layer, &clip, 0.0f, event_write, &told));
    expect_to_be_true(events_are(&told, ""));
    expect_to_be_false(animation_layer_advance(&layer, &clip, 0.25f, event_write, &told));
    expect_to_be_true(events_are(&told, "l"));
    expect_to_be_true(animation_layer_advance(&layer, &clip, 5.0f, event_write, &told) && layer.time == 1.0f);
    expect_to_be_true(events_are(&told, "re"));
    expect_to_be_true(animation_layer_advance(&layer, &clip, 5.0f, event_write, &told));
    expect_to_be_true(events_are(&told, ""));

    // Backwards.
    expect_to_be_true(animation_layer_advance(&layer, &clip, -5.0f, event_write, &told) && layer.time == 0.0f);
    expect_to_be_true(events_are(&told, "erls"));

    // Round and round in one step.
    layer = (ANIMATION_LAYER){.clip = 0, .loop = true};
    expect_to_be_false(animation_layer_advance(&layer, &clip, 2.5f, event_write, &told));
    expect_to_be_true(fabsf(layer.time - 0.5f) < 0.0001f && events_are(&told, "slreslresl"));
    expect_to_be_false(animation_layer_advance(&layer, &clip, -1.0f, event_write, &told));
    expect_to_be_true(fabsf(layer.time - 0.5f) < 0.0001f && events_are(&told, "lser"));

    // However the time is cut into steps, forwards and backwards, each is told once per round.
    static const f32 steps[] = {0.25f, 1.0f / 60.0f, 0.1f, 0.013f, 0.9f, 1.0f, 3.7f, 0.0001f};
    for (u32 s = 0; s < sizeof(steps) / sizeof(steps[0]); ++s) {
        for (i32 direction = 1; direction >= -1; direction -= 2) {
            u32 counts[128] = {0};
            // Whole rounds and a half, so that a rounding error doesn't matter.
            layer = (ANIMATION_LAYER){.clip = 0, .loop = true, .time = 0.5f};
            const u32 rounds = steps[s] < 0.001f ? 1 : 10;
            f64 left = rounds;
            while (left > 0.0) {
                const f32 step = left < (f64)steps[s] ? (f32)left : steps[s];
                animation_layer_advance(&layer, &clip, step * (f32)direction, event_write, &told);
                left -= (f64)steps[s];
                for (u32 i = 0; i < told.count; ++i) ++counts[(u8)told.names[i]];
                memset(&told, 0, sizeof(told));
            }
            expect_to_be_true(counts['s'] == rounds && counts['l'] == rounds && counts['r'] == rounds && counts['e'] == rounds);
        }
    }

    // Turning around in the middle: what was told isn't told again until the time comes back to it.
    layer = (ANIMATION_LAYER){.clip = 0, .loop = true, .time = 0.2f};
    animation_layer_advance(&layer, &clip, 0.1f, event_write, &told);
    expect_to_be_true(events_are(&told, "l"));
    animation_layer_advance(&layer, &clip, -0.02f, event_write, &told);
    expect_to_be_true(events_are(&told, ""));
    animation_layer_advance(&layer, &clip, -0.1f, event_write, &told);
    expect_to_be_true(events_are(&told, "l"));

    // Without anything to tell, without a length, and with a time that is no number.
    layer = (ANIMATION_LAYER){.clip = 0, .loop = true, .time = 0.0f};
    animation_layer_advance(&layer, &clip, 100000.0f, 0, 0);
    expect_to_be_true(layer.time >= 0.0f && layer.time <= 1.0f);
    ANIMATION_CLIP empty;
    animation_clip_init(&empty, "empty");
    layer = (ANIMATION_LAYER){.clip = 0, .loop = true};
    animation_layer_advance(&layer, &empty, 1.0f, event_write, &told);
    expect_to_be_true(layer.time == 0.0f && events_are(&told, ""));
    animation_clip_free(&clip);
    return true;
}

static u8 test_animation_own_clips(void) {
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    SKELETON* skeleton = synthetic_skeleton_create(5);
    expect_to_be_true(animation_joint_find(skeleton, "joint_3") == 3 && animation_joint_find(skeleton, "joint_9") == INVALID_ID);
    expect_to_be_true(animation_clip_find(skeleton, "linear_walk") == 0 && animation_clip_find(skeleton, "fly") == -1);

    ANIMATION_CLIP clip;
    animation_clip_init(&clip, "fly");
    const f32 up[3] = {0, 2, 0}, higher[3] = {0, 4, 0}, none[3] = {0, 0, 0}, wrong[3] = {0, NAN, 0};
    expect_to_be_true(animation_clip_key_set(&clip, 1, ANIMATION_PATH_TRANSLATION, 1.0f, up) && animation_clip_key_set(&clip, 1, ANIMATION_PATH_TRANSLATION, 0.0f, none));
    expect_to_be_true(clip.duration == 1.0f && clip.channel_count == 1 && clip.channels[0].key_count == 2);
    expect_to_be_true(!animation_clip_key_set(&clip, 1, ANIMATION_PATH_TRANSLATION, 0.5f, wrong) && !animation_clip_key_set(&clip, 1, ANIMATION_PATH_TRANSLATION, -1.0f, up) && !animation_clip_key_set(&clip, INVALID_ID, ANIMATION_PATH_TRANSLATION, 0.0f, up));
    JOINT_POSE pose[5];
    animation_clip_sample(skeleton, &clip, 0.5f, pose);
    expect_float_to_be(1.0f, pose[1].translation.y);

    // The same time again changes the key.
    expect_to_be_true(animation_clip_key_set(&clip, 1, ANIMATION_PATH_TRANSLATION, 1.0f, higher) && clip.channels[0].key_count == 2);
    const Quaternion turned = Quaternion_from_axis_angle(Vector3_create(0, 0, 1), 1.0f, true);
    expect_to_be_true(animation_clip_key_set(&clip, 2, ANIMATION_PATH_ROTATION, 0.5f, turned.elements));
    // A joint that this skeleton doesn't have.
    expect_to_be_true(animation_clip_key_set(&clip, 77, ANIMATION_PATH_SCALE, 0.5f, up));
    expect_to_be_true(animation_clip_event_add(&clip, &(ANIMATION_EVENT){.time = 0.5f, .name = "flap"}));

    ANIMATION_CLIP copy;
    expect_to_be_true(animation_clip_copy(&clip, &copy) && copy.channel_count == 3 && copy.event_count == 1 && copy.channels != clip.channels && copy.channels[0].times != clip.channels[0].times);
    animation_clip_free(&clip);
    expect_to_be_true(!clip.channels && !clip.events && !clip.duration);
    animation_clip_sample(skeleton, &copy, 0.5f, pose);
    expect_float_to_be(2.0f, pose[1].translation.y);
    expect_float_to_be(turned.z, pose[2].rotation.z);

    expect_to_be_true(animation_clip_key_remove(&copy, 0, 0) && !animation_clip_key_remove(&copy, 0, 1) && !animation_clip_key_remove(&copy, 9, 0));
    animation_clip_sample(skeleton, &copy, 0.0f, pose);
    expect_float_to_be(4.0f, pose[1].translation.y);
    expect_to_be_true(animation_clip_key_remove(&copy, 0, 0) && copy.channel_count == 2 && animation_clip_channel_find(&copy, 1, ANIMATION_PATH_TRANSLATION) == INVALID_ID && animation_clip_channel_find(&copy, 2, ANIMATION_PATH_ROTATION) == 0);
    expect_to_be_true(animation_clip_event_remove(&copy, 0) && !animation_clip_event_remove(&copy, 0));
    animation_clip_free(&copy);

    // A copy of a cubic one, where a new key gets flat tangents.
    expect_to_be_true(animation_clip_copy(&skeleton->clips[2], &copy));
    u32 cubic = 0;
    while (cubic < copy.channel_count && copy.channels[cubic].interpolation != ANIMATION_INTERPOLATION_CUBIC) ++cubic;
    expect_to_be_true(cubic < copy.channel_count);
    const u32 joint = copy.channels[cubic].joint;
    const E_ANIMATION_PATH path = (E_ANIMATION_PATH)copy.channels[cubic].path;
    expect_to_be_true(animation_clip_key_set(&copy, joint, path, 20.0f, path == ANIMATION_PATH_ROTATION ? turned.elements : up));
    animation_clip_sample(skeleton, &copy, 20.0f, pose);
    expect_float_to_be(path == ANIMATION_PATH_SCALE ? 2.0f : path == ANIMATION_PATH_TRANSLATION ? 2.0f : turned.z, path == ANIMATION_PATH_SCALE ? pose[joint].scale.y : path == ANIMATION_PATH_TRANSLATION ? pose[joint].translation.y : pose[joint].rotation.z);
    animation_clip_free(&copy);
    skeleton_destroy(skeleton);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "test_animation_own_clips"));
    return true;
}
//END Events and own clips

void animation_register_tests(void) {
#ifndef YANIM_STANDALONE
    test_manager_register_test(test_animation_import_and_poses, "Animation: a glTF skeleton is imported, saved, loaded and posed");
#endif
    test_manager_register_test(test_animation_events, "Animation: events are told once, in both directions and round and round");
    test_manager_register_test(test_animation_own_clips, "Animation: clips made and changed in code");
    test_manager_register_test(test_animation_batch_unit_and_edge_cases, "Animation: batch unit & edge cases");
    test_manager_register_test(test_animation_batch_determinism_1_vs_n, "Animation: 1-thread vs N-thread bit-exact determinism");
    test_manager_register_test(test_animation_batch_zero_steady_allocs, "Animation: zero steady-state heap allocations");
    test_manager_register_test(test_animation_batch_tsan_and_scaling_stress, "Animation: TSan contention stress & 100-char CPU benchmark");
}
