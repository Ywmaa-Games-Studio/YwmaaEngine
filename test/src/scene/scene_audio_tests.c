// The sounds of scenes, from files, mixed into memory: no device is opened.
#include "scene_audio_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <audio/audio_system.h>
#include <audio/yaudio_bus.h>
#include <core/console.h>
#include <core/event.h>
#include <core/ymemory.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <math.h>
#include <math/ymath.h>
#include <renderer/camera.h>
#include <scene/scene_audio.h>
#include <stdio.h>
#include <string.h>
#include <systems/asset_system.h>
#include <systems/job_system.h>
#include <systems/resource_system.h>

#ifdef YAUDIO_MINIAUDIO  // Without it, there is nothing that reads files.

#define FOLDER ".zig-cache/scene_audio_test"
#define FRAME 0.02f
#define FRAME_SAMPLES 960U
#define MIDDLE 0.70710678f  // What each side has of something in front.

static const ASSET_ID steady_id = {.hi = 0x5555555500004000ULL, .lo = 0x8000000000000001ULL};  // 0.5 for 0.1 s
static const ASSET_ID steps_id = {.hi = 0x5555555500004000ULL, .lo = 0x8000000000000002ULL};   // 0.25 for 0.5 s, then 0.5 for 0.5 s
static const ASSET_ID stereo_id = {.hi = 0x5555555500004000ULL, .lo = 0x8000000000000003ULL};  // 0.5 on the left only, 0.1 s
static const ASSET_ID long_id = {.hi = 0x5555555500004000ULL, .lo = 0x8000000000000004ULL};    // 0.5 for 13 s, which is streamed
static const ASSET_ID broken_id = {.hi = 0x5555555500004000ULL, .lo = 0x8000000000000005ULL};

//START Helpers
static struct {
    void *console, *events, *resources, *jobs, *assets, *audio;
    SCENE_TREE* tree;
    Camera camera;
    SCENE_AUDIO* sounds;
    f32 left, right;  // The last ones that were mixed.
} test;

static void* system_start(b8 (*init)(u64*, void*, void*), void* config) {
    u64 size = 0;
    init(&size, 0, config);
    void* state = yallocate_aligned(size ? size : 1, 64, MEMORY_TAG_ENGINE);
    yzero_memory(state, size);
    if (init(&size, state, config)) return state;
    yfree(state);
    return 0;
}

static b8 sound_write(const char* name, u32 id, u32 frame_count, u32 channels, f32 first, f32 second) {
    const u32 bytes = frame_count * channels * 2;
    const u32 header[11] = {0x46464952, 36 + bytes, 0x45564157, 0x20746D66, 16, 1 | channels << 16, 48000, 96000 * channels, 2 * channels | 16 << 16, 0x61746164, bytes};
    u8* file = yallocate(sizeof(header) + bytes, MEMORY_TAG_ENGINE);
    memcpy(file, header, sizeof(header));
    i16* samples = (i16*)(file + sizeof(header));
    for (u32 i = 0; i < frame_count * channels; ++i) samples[i] = (i16)((channels == 2 ? (i % 2 ? second : first) : i < frame_count / 2 ? first : second) * 32768.0f);
    char path[128], text[128];
    snprintf(path, sizeof(path), FOLDER "/assets/sounds/%s.wav", name);
    b8 ok = filesystem_create_parent_folders(path) && filesystem_write_file(path, file, sizeof(header) + bytes);
    snprintf(path, sizeof(path), FOLDER "/assets/sounds/%s.wav.import", name);
    const int length = snprintf(text, sizeof(text), "!version = 1\nid = \"55555555-0000-4000-8000-00000000000%u\"\n", id);
    ok = ok && filesystem_write_file(path, text, (u64)length);
    yfree(file);
    return ok;
}

static b8 begin(u32 max_voices) {
    memset(&test, 0, sizeof(test));
    if (!sound_write("steady", 1, 4800, 1, 0.5f, 0.5f) || !sound_write("steps", 2, 48000, 1, 0.25f, 0.5f) || !sound_write("stereo", 3, 4800, 2, 0.5f, 0.0f) || !sound_write("long", 4, 624000, 1, 0.5f, 0.5f)) return false;
    if (!sound_write("broken", 5, 1, 1, 0, 0) || !filesystem_write_file(FOLDER "/assets/sounds/broken.wav", "nothing", 7) || !vfs_mount("cache", FOLDER "/cache", false)) return false;
    test.console = system_start(console_init, 0);
    test.events = system_start(event_system_init, 0);
    test.resources = system_start(resource_system_init, &(RESOURCE_SYSTEM_CONFIG){.max_loader_count = 16, .asset_base_path = FOLDER "/assets"});
    test.jobs = system_start(job_system_init, &(JOB_SYSTEM_CONFIG){.frame_worker_count = 1, .io_worker_count = 2});
    test.assets = system_start(asset_system_init, 0);
    test.audio = system_start(audio_system_init, &(YAUDIO_CONFIG){.max_voices = max_voices, .max_streams = 2});
    test.tree = scene_tree_create(0);
    test.camera = camera_create();
    if (!test.console || !test.events || !test.resources || !test.jobs || !test.assets || !test.audio || !test.tree) return false;
    test.sounds = scene_audio_create(&(SCENE_AUDIO_CONFIG){.tree = test.tree, .camera = &test.camera, .leaves_output_closed = true});
    return test.sounds != 0;
}

static b8 end(void) {
    scene_audio_destroy(test.sounds);
    scene_tree_destroy(test.tree);
    job_system_drain();
    asset_system_shutdown(test.assets);
    audio_system_shutdown(test.audio);
    job_system_shutdown(test.jobs);
    resource_system_shutdown(test.resources);
    event_system_shutdown(test.events);
    console_shutdown(test.console);
    vfs_unmount("cache");
    void* const states[] = {test.console, test.events, test.resources, test.jobs, test.assets, test.audio};
    for (u32 i = 0; i < 6; ++i) yfree(states[i]);
    return ymemory_get_tag_usage(MEMORY_TAG_AUDIO) == 0;
}

static void frames(u32 count) {
    static f32 samples[FRAME_SAMPLES * 2];
    for (u32 i = 0; i < count; ++i) {
        scene_tree_update(test.tree);
        scene_audio_update(test.sounds, FRAME);
        yaudio_render_frames(audio_system_context(), samples, FRAME_SAMPLES);
        audio_system_update(false);
        test.left = samples[FRAME_SAMPLES * 2 - 2];
        test.right = samples[FRAME_SAMPLES * 2 - 1];
    }
}

// Loads what the scene has so far. The time doesn't go on.
static void sounds_load(void) {
    scene_tree_update(test.tree);
    scene_audio_update(test.sounds, 0.0f);
    job_system_drain();
    asset_system_update();
}

static ENTITY_HANDLE source_add(AUDIO_SOURCE_COMP source, f32 x, f32 z) {
    TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
    place.position = (Vector3){{{x, 0.0f, z}}};
    return yworld_spawn(test.tree->world, (COMPONENT_VALUE[]){{test.tree->transform, &place}, {test.tree->audio_source, &source}}, 2);
}

static void move(ENTITY_HANDLE entity, f32 x, f32 z) {
    yworld_property_set(test.tree->world, entity, test.tree->transform, yname_hash("position"), &(Vector3){{{x, 0.0f, z}}});
}

static AUDIO_SOURCE_COMP source_make(ASSET_ID sound) {
    AUDIO_SOURCE_COMP source = AUDIO_SOURCE_COMP_DEFAULT;
    source.sound = sound;
    return source;
}

static b8 hears(f32 left, f32 right) {
    if (fabsf(test.left - left) < 0.001f && fabsf(test.right - right) < 0.001f) return true;
    PRINT_ERROR("Heard %f %f instead of %f %f.", (f64)test.left, (f64)test.right, (f64)left, (f64)right);
    return false;
}

static b8 is_side(f32 gain, f32 pan) {
    return hears(gain * cosf((pan + 1.0f) * Y_PI * 0.25f), gain * sinf((pan + 1.0f) * Y_PI * 0.25f));
}
//END Helpers

static u8 sounds_come_from_where_they_are(void) {
    expect_to_be_true(begin(0));
    AUDIO_SOURCE_COMP source = source_make(steady_id);
    source.is_looping = source.plays_at_start = true;
    const ENTITY_HANDLE bee = source_add(source, 10.0f, 0.0f);
    sounds_load();
    frames(2);
    const f32 far = 0.1f * (1.0f - powf(9.0f / 49.0f, 4.0f));
    expect_to_be_true(is_side(0.5f * far, 0.9f));
    move(bee, -10.0f, 0.0f);
    frames(2);
    expect_to_be_true(is_side(0.5f * far, -0.9f));
    // In front and behind sound the same.
    move(bee, 0.0f, -2.0f);
    frames(2);
    expect_to_be_true(is_side(0.5f * scene_audio_falloff(&source, 2.0f), 0.0f));
    // At the ear there are no sides.
    move(bee, 0.1f, 0.0f);
    frames(2);
    expect_to_be_true(is_side(0.5f, 0.09f));
    // The camera turns around and goes away.
    move(bee, 10.0f, 0.0f);
    camera_rotation_euler_set(&test.camera, (Vector3){{{0.0f, Y_PI, 0.0f}}});
    frames(2);
    expect_to_be_true(is_side(0.5f * far, -0.9f));
    camera_position_set(&test.camera, (Vector3){{{100.0f, 0.0f, 0.0f}}});
    frames(2);
    expect_to_be_true(hears(0.0f, 0.0f) && scene_audio_is_playing(test.sounds, bee) && scene_audio_stats(test.sounds).heard == 0);
    // A listener goes before it. One that isn't active doesn't.
    TRANSFORM_COMP ear = TRANSFORM_COMP_DEFAULT;
    ear.scale = (Vector3){{{3.0f, 3.0f, 3.0f}}};
    const ENTITY_HANDLE off = yworld_spawn(test.tree->world, (COMPONENT_VALUE[]){{test.tree->transform, &ear}, {test.tree->audio_listener, &(AUDIO_LISTENER_COMP){0}}}, 2);
    frames(2);
    expect_to_be_true(hears(0.0f, 0.0f));
    const ENTITY_HANDLE on = yworld_spawn(test.tree->world, (COMPONENT_VALUE[]){{test.tree->transform, &ear}, {test.tree->audio_listener, 0}}, 2);
    frames(3);
    expect_to_be_true(is_side(0.5f * far, 0.9f));
    yworld_despawn(test.tree->world, on);
    yworld_despawn(test.tree->world, off);
    frames(3);
    expect_to_be_true(hears(0.0f, 0.0f));
    // The same everywhere, and with values that make no sense.
    AUDIO_SOURCE_COMP* now = yworld_get(test.tree->world, bee, test.tree->audio_source);
    now->is_3d = false;
    now->volume = 0.5f;
    frames(3);
    expect_to_be_true(hears(0.25f * MIDDLE, 0.25f * MIDDLE));
    now->volume = NAN;
    now->pitch = NAN;
    frames(3);
    expect_to_be_true(hears(0.0f, 0.0f));
    return end();
}

static u8 distances(void) {
    AUDIO_SOURCE_COMP source = AUDIO_SOURCE_COMP_DEFAULT;
    source.max_distance = 0.0f;
    expect_float_to_be(1.0f, scene_audio_falloff(&source, 0.0f));
    expect_float_to_be(1.0f, scene_audio_falloff(&source, 1.0f));
    expect_float_to_be(0.001f, scene_audio_falloff(&source, 1000.0f));
    source.max_distance = 11.0f;
    f32 before = 1.0f;
    for (f32 distance = 1.0f; distance < 12.0f; distance += 0.05f) {
        const f32 now = scene_audio_falloff(&source, distance);
        expect_to_be_true(now <= before && before - now < 0.06f);
        before = now;
    }
    expect_to_be_true(before == 0.0f);
    source.falloff = AUDIO_FALLOFF_LINEAR;
    expect_float_to_be(0.5f, scene_audio_falloff(&source, 6.0f));
    source.max_distance = 0.5f;  // Less than the other one.
    expect_float_to_be(1.0f, scene_audio_falloff(&source, 1.0f));
    expect_float_to_be(0.0f, scene_audio_falloff(&source, 1.1f));
    return true;
}

static u8 sounds_start_and_end(void) {
    expect_to_be_true(begin(0));
    AUDIO_SOURCE_COMP source = source_make(steady_id);
    source.is_3d = false;
    const ENTITY_HANDLE bell = source_add(source, 0.0f, 0.0f);
    const ENTITY_HANDLE none = source_add(source_make(ASSET_ID_NONE), 0.0f, 0.0f), broken = source_add(source_make(broken_id), 0.0f, 0.0f);
    sounds_load();
    frames(2);
    expect_to_be_true(hears(0.0f, 0.0f) && !scene_audio_is_playing(test.sounds, bell));
    expect_to_be_false(scene_audio_play(test.sounds, none));
    expect_to_be_false(scene_audio_play(test.sounds, ENTITY_HANDLE_INVALID));
    scene_audio_play(test.sounds, broken);
    frames(1);
    expect_to_be_false(scene_audio_is_playing(test.sounds, broken));

    // Once, for 0.1 s.
    expect_to_be_true(scene_audio_play(test.sounds, bell) && scene_audio_is_playing(test.sounds, bell));
    frames(4);
    expect_to_be_true(hears(0.5f * MIDDLE, 0.5f * MIDDLE));
    frames(3);
    expect_to_be_true(hears(0.0f, 0.0f) && !scene_audio_is_playing(test.sounds, bell));
    // Again before it ends: only the new one is left.
    scene_audio_play(test.sounds, bell);
    frames(2);
    scene_audio_play(test.sounds, bell);
    frames(1);
    expect_to_be_true(hears(0.5f * MIDDLE, 0.5f * MIDDLE) && scene_audio_stats(test.sounds).playing == 1);
    // Three at once, and a fourth takes the place of the first.
    AUDIO_SOURCE_COMP* now = yworld_get(test.tree->world, bell, test.tree->audio_source);
    now->max_voices = 3;
    now->volume = 0.5f;
    for (u32 i = 0; i < 3; ++i) scene_audio_play(test.sounds, bell);
    frames(1);
    expect_to_be_true(hears(0.75f * MIDDLE, 0.75f * MIDDLE) && scene_audio_stats(test.sounds).heard == 3);
    expect_to_be_true(scene_audio_stop(test.sounds, bell));
    expect_to_be_false(scene_audio_stop(test.sounds, bell));
    frames(1);
    expect_to_be_true(hears(0.0f, 0.0f));

    // A sound goes with its entity. One that belongs to none stays, also if it was made to loop.
    now->is_looping = true;
    now->max_voices = 1;
    now->volume = 1.0f;
    const AUDIO_SOURCE_COMP copy = *now;
    scene_audio_play(test.sounds, bell);
    frames(8);
    expect_to_be_true(hears(0.5f * MIDDLE, 0.5f * MIDDLE));
    yworld_despawn(test.tree->world, bell);
    frames(2);
    expect_to_be_true(hears(0.0f, 0.0f) && scene_audio_stats(test.sounds).playing == 0);
    expect_to_be_true(scene_audio_play_once(test.sounds, &copy, Vector3_zero()));
    frames(2);
    expect_to_be_true(hears(0.5f * MIDDLE, 0.5f * MIDDLE));
    frames(5);
    expect_to_be_true(hears(0.0f, 0.0f) && scene_audio_stats(test.sounds).playing == 0);

    // A component that is taken away and added again starts again.
    source.plays_at_start = source.is_looping = true;
    const ENTITY_HANDLE siren = source_add(source, 0.0f, 0.0f);
    frames(1);
    expect_to_be_true(scene_audio_is_playing(test.sounds, siren));
    yworld_remove(test.tree->world, siren, test.tree->audio_source);
    frames(1);
    expect_to_be_false(scene_audio_is_playing(test.sounds, siren));
    yworld_add(test.tree->world, siren, test.tree->audio_source, &source);
    frames(1);
    expect_to_be_true(scene_audio_is_playing(test.sounds, siren));
    return end();
}

static u8 time_goes_on_unheard(void) {
    expect_to_be_true(begin(0));
    AUDIO_SOURCE_COMP source = source_make(steps_id);
    source.is_looping = source.plays_at_start = true;
    const ENTITY_HANDLE river = source_add(source, 0.0f, 0.0f);
    source.is_looping = false;
    const ENTITY_HANDLE shout = source_add(source, 500.0f, 0.0f);
    sounds_load();
    frames(5);
    expect_to_be_true(hears(0.25f * MIDDLE, 0.25f * MIDDLE));
    // 0.1 s here, 0.6 s away: it is in its second half now.
    move(river, 500.0f, 0.0f);
    frames(30);
    expect_to_be_true(hears(0.0f, 0.0f) && scene_audio_stats(test.sounds).heard == 0 && scene_audio_stats(test.sounds).playing == 2);
    move(river, 0.0f, 0.0f);
    frames(2);
    expect_to_be_true(hears(0.5f * MIDDLE, 0.5f * MIDDLE));
    // Round, into its first half, and the other one is over.
    move(river, 500.0f, 0.0f);
    frames(20);
    expect_to_be_true(scene_audio_is_playing(test.sounds, river) && !scene_audio_is_playing(test.sounds, shout));
    move(river, 0.0f, 0.0f);
    frames(2);
    expect_to_be_true(hears(0.25f * MIDDLE, 0.25f * MIDDLE));
    // Paused, it doesn't go on.
    scene_audio_pause(test.sounds, ENTITY_HANDLE_INVALID, true);
    frames(30);
    expect_to_be_true(hears(0.0f, 0.0f) && scene_audio_is_playing(test.sounds, river));
    scene_audio_pause(test.sounds, river, false);
    frames(2);
    expect_to_be_true(hears(0.25f * MIDDLE, 0.25f * MIDDLE));
    return end();
}

static u8 the_loudest_are_heard(void) {
    expect_to_be_true(begin(4));
    AUDIO_SOURCE_COMP source = source_make(steady_id);
    source.is_looping = source.plays_at_start = true;
    source.volume = 0.1f;
    ENTITY_HANDLE torches[20];
    for (u32 i = 0; i < 20; ++i) torches[i] = source_add(source, 0.0f, 2.0f + (f32)i);
    sounds_load();
    frames(5);
    f32 sum = 0.0f;
    for (u32 i = 0; i < 4; ++i) sum += 0.05f * scene_audio_falloff(&source, 2.0f + (f32)i) * MIDDLE;
    expect_to_be_true(hears(sum, sum) && scene_audio_stats(test.sounds).heard == 4 && scene_audio_stats(test.sounds).playing == 20);
    // The nearest go away, and others take their place.
    for (u32 i = 0; i < 4; ++i) move(torches[i], 500.0f, 0.0f);
    frames(5);
    sum = 0.0f;
    for (u32 i = 4; i < 8; ++i) sum += 0.05f * scene_audio_falloff(&source, 2.0f + (f32)i) * MIDDLE;
    expect_to_be_true(hears(sum, sum));
    // Quiet music goes first. Of three long files, two can be heard.
    source.is_3d = false;
    source.sound = long_id;
    source.volume = 0.01f;
    ENTITY_HANDLE music[3];
    for (u32 i = 0; i < 3; ++i) music[i] = source_add(source, 0.0f, 0.0f);
    sounds_load();
    for (u32 i = 0; i < 10; ++i) {
        frames(1);
        job_system_drain();
    }
    sum = 0.01f * MIDDLE;
    for (u32 i = 4; i < 6; ++i) sum += 0.05f * scene_audio_falloff(&source, 2.0f + (f32)i) * MIDDLE;
    source.is_3d = true;
    expect_to_be_true(hears(sum, sum) && scene_audio_stats(test.sounds).heard == 4);
    for (u32 i = 0; i < 3; ++i) expect_to_be_true(scene_audio_is_playing(test.sounds, music[i]));

    // Nothing is allocated while they move.
    MEMORY_HEAP_STATS before, after;
    ymemory_heap_stats(&before);
    for (u32 i = 0; i < 50; ++i) {
        for (u32 k = 0; k < 20; ++k) move(torches[k], (f32)((i * 7 + k * 13) % 60), 1.0f);
        frames(1);
    }
    ymemory_heap_stats(&after);
    expect_should_be(before.total_allocations, after.total_allocations);
    return end();
}

static u8 stereo_files_move_as_one(void) {
    expect_to_be_true(begin(0));
    AUDIO_SOURCE_COMP source = source_make(stereo_id);
    source.is_looping = source.plays_at_start = true;
    const ENTITY_HANDLE radio = source_add(source, 1.0f, 0.0f);
    sounds_load();
    frames(2);
    expect_to_be_true(is_side(0.25f, 0.9f));
    scene_audio_stop(test.sounds, radio);
    ((AUDIO_SOURCE_COMP*)yworld_get(test.tree->world, radio, test.tree->audio_source))->is_3d = false;
    scene_audio_play(test.sounds, radio);
    frames(2);
    expect_to_be_true(hears(0.5f, 0.0f));
    return end();
}

static u8 scene_audio_bus_routing(void) {
    expect_to_be_true(yname_system_init());  // Unless it runs already.
    expect_to_be_true(begin(0));
    YAUDIO_CONTEXT* ctx = audio_system_context();
    const YAUDIO_BUS_HANDLE music = yaudio_bus_find(ctx, YAUDIO_BUS_MUSIC);
    const YAUDIO_BUS_HANDLE sfx = yaudio_bus_find(ctx, YAUDIO_BUS_SFX);
    expect_to_be_true(yaudio_bus_is_valid(ctx, music) && yaudio_bus_is_valid(ctx, sfx));

    AUDIO_SOURCE_COMP source = source_make(steady_id);
    source.is_3d = false;
    source.is_looping = source.plays_at_start = true;
    source.volume = 0.5f;
    source.bus = yname_create("Music");
    const ENTITY_HANDLE track = source_add(source, 0.0f, 0.0f);
    sounds_load();
    frames(2);
    expect_to_be_true(hears(0.25f * MIDDLE, 0.25f * MIDDLE));

    expect_to_be_true(yaudio_bus_gain_set(ctx, music, 0.5f));
    frames(2);
    expect_to_be_true(hears(0.125f * MIDDLE, 0.125f * MIDDLE));

    expect_to_be_true(yaudio_bus_mute_set(ctx, music, true));
    frames(2);
    expect_to_be_true(hears(0.0f, 0.0f));

    // Switch live to SFX bus while playing.
    AUDIO_SOURCE_COMP* now = yworld_get(test.tree->world, track, test.tree->audio_source);
    now->bus = yname_create("SFX");
    frames(2);
    expect_to_be_true(hears(0.25f * MIDDLE, 0.25f * MIDDLE));

    // Soloing Music (still muted) silences SFX.
    expect_to_be_true(yaudio_bus_solo_set(ctx, music, true));
    frames(2);
    expect_to_be_true(hears(0.0f, 0.0f));
    expect_to_be_true(yaudio_bus_solo_set(ctx, music, false));
    expect_to_be_true(yaudio_bus_mute_set(ctx, music, false));
    frames(2);
    expect_to_be_true(hears(0.25f * MIDDLE, 0.25f * MIDDLE));
    return end();
}

void scene_audio_register_tests(void) {
    test_manager_register_test(distances, "Sounds in scenes: quieter with the distance, without steps.");
    test_manager_register_test(sounds_come_from_where_they_are, "Sounds in scenes: heard from where they are, by the camera or a listener.");
    test_manager_register_test(sounds_start_and_end, "Sounds in scenes: they start, end, and go with their entity.");
    test_manager_register_test(time_goes_on_unheard, "Sounds in scenes: far away and paused.");
    test_manager_register_test(the_loudest_are_heard, "Sounds in scenes: more than the mixer has room for.");
    test_manager_register_test(stereo_files_move_as_one, "Sounds in scenes: stereo files.");
    test_manager_register_test(scene_audio_bus_routing, "Sounds in scenes: mixer bus routing, gain, mute, and solo.");
}
#else
void scene_audio_register_tests(void) {}
#endif
