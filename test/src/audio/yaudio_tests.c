#include "yaudio_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <audio/yaudio.h>
#include <core/ymemory.h>
#include <core/ythread.h>

#include <math.h>
#include <stdatomic.h>
#include <string.h>

#define RATE 48000U
static f32 samples[RATE * 2];
static f32 other_samples[RATE * 2];

static YAUDIO_CONTEXT* mono_create(u32 max_voices, u32 command_capacity, u32 event_capacity) {
    return yaudio_create(&(YAUDIO_CONFIG){.sample_rate = RATE, .channel_count = 1, .max_voices = max_voices, .command_capacity = command_capacity, .event_capacity = event_capacity});
}

static f32 loudest(const f32* values, u32 count) {
    f32 result = 0.0f;
    for (u32 i = 0; i < count; ++i) result = fabsf(values[i]) > result ? fabsf(values[i]) : result;
    return result;
}

static f32 largest_step(const f32* values, u32 count) {
    f32 result = 0.0f;
    for (u32 i = 1; i < count; ++i) result = fabsf(values[i] - values[i - 1]) > result ? fabsf(values[i] - values[i - 1]) : result;
    return result;
}

// A sine is what the formula says, and mixing it allocates nothing: the heap is locked meanwhile.
static u8 sine_is_exact_without_allocating(void) {
    YAUDIO_CONTEXT* audio = mono_create(0, 0, 0);
    expect_to_be_true(audio != 0);
    YAUDIO_VOICE_HANDLE voice;
    MEMORY_HEAP_STATS before, after;
    ymemory_heap_stats(&before);
    memory_system_lock(true);
    b8 worked = yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 440.0f, .gain = 0.5f}, &voice);
    worked = yaudio_render_frames(audio, samples, RATE) && worked;
    yaudio_update(audio);
    memory_system_lock(false);
    ymemory_heap_stats(&after);
    expect_to_be_true(worked);
    expect_should_be(before.total_allocations, after.total_allocations);
    expect_should_be(before.failed_count, after.failed_count);

    f32 error = 0.0f;
    u32 crossings = 0;
    for (u32 i = YAUDIO_RAMP_FRAMES; i < RATE; ++i) {
        const f32 difference = fabsf(samples[i] - 0.5f * (f32)sin(2.0 * 3.14159265358979323846 * 440.0 * i / RATE));
        if (difference > error) error = difference;
        if (samples[i - 1] < 0.0f && samples[i] >= 0.0f) crossings++;
    }
    expect_to_be_true(error < 0.0001f);
    expect_to_be_true(crossings >= 436 && crossings <= 440);
    yaudio_destroy(audio);
    expect_should_be(0ULL, ymemory_get_tag_usage(MEMORY_TAG_AUDIO));
    return true;
}

// A device may ask for any number of frames at once.
static u8 result_does_not_depend_on_size_of_requests(void) {
    f32* results[2] = {samples, other_samples};
    for (u32 pass = 0; pass < 2; ++pass) {
        YAUDIO_CONTEXT* audio = yaudio_create(0);
        expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 333.0f, .gain = 0.4f, .pan = 0.3f, .duration_frames = 9000}, 0));
        expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 1234.0f, .gain = 0.3f, .pan = -1.0f}, 0));
        const u32 sizes[5] = {1, 7, 128, 441, 1000};
        for (u32 done = 0, i = 0; done < 12000; ++i) {
            const u32 size = pass ? YMIN(sizes[i % 5], (12000 - done)) : 12000;
            expect_to_be_true(yaudio_render_frames(audio, results[pass] + done * 2, size));
            done += size;
        }
        yaudio_destroy(audio);
    }
    expect_should_be(0, memcmp(samples, other_samples, sizeof(f32) * 24000));
    return true;
}

static u8 voices_end_and_their_handles_with_them(void) {
    YAUDIO_CONTEXT* audio = mono_create(2, 0, 0);
    const YAUDIO_VOICE_DESC desc = {.frequency = 440.0f, .gain = 0.5f, .duration_frames = 1000};
    YAUDIO_VOICE_HANDLE first, second, third;
    expect_to_be_true(yaudio_voice_play(audio, &desc, &first));
    expect_to_be_true(yaudio_voice_play(audio, &desc, &second));
    expect_to_be_false(yaudio_voice_play(audio, &desc, &third));
    expect_to_be_false(yaudio_voice_is_active(audio, third));
    expect_to_be_true(yaudio_render_frames(audio, samples, 2000));
    expect_to_be_true(loudest(samples, 1000) > 0.9f);
    expect_to_be_true(loudest(samples + 1000, 1000) == 0.0f);
    expect_to_be_true(yaudio_voice_is_active(audio, first));
    yaudio_update(audio);
    expect_to_be_false(yaudio_voice_is_active(audio, first));
    expect_to_be_false(yaudio_voice_is_active(audio, second));

    // The same place again: the old handle doesn't reach the new voice.
    expect_to_be_true(yaudio_voice_play(audio, &desc, &first));
    expect_to_be_true(yaudio_voice_play(audio, &desc, &third));
    expect_to_be_true(third.index == second.index || first.index == second.index);
    expect_to_be_false(yaudio_voice_stop(audio, second));
    yaudio_destroy(audio);
    return true;
}

// The steepest step of a full 440 Hz sine is 0.058. Switching it on or off at once would be up to 1.
static u8 changes_do_not_click(void) {
    YAUDIO_CONTEXT* audio = mono_create(0, 0, 0);
    YAUDIO_VOICE_HANDLE voice;
    expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 440.0f, .gain = 1.0f}, &voice));
    expect_to_be_true(yaudio_render_frames(audio, samples, 1027));
    expect_to_be_true(yaudio_voice_gain_set(audio, voice, 0.1f));
    expect_to_be_true(yaudio_render_frames(audio, samples + 1027, 1000));
    expect_to_be_true(loudest(samples + 1500, 500) < 0.101f);
    expect_to_be_true(yaudio_voice_gain_set(audio, voice, 1.0f));
    expect_to_be_true(yaudio_voice_frequency_set(audio, voice, 300.0f));
    expect_to_be_true(yaudio_render_frames(audio, samples + 2027, 1000));
    expect_to_be_true(yaudio_master_gain_set(audio, 0.5f));
    expect_to_be_true(yaudio_render_frames(audio, samples + 3027, 1000));
    expect_to_be_true(yaudio_voice_stop(audio, voice));
    expect_to_be_true(yaudio_render_frames(audio, samples + 4027, 1000));
    expect_to_be_true(largest_step(samples, 5027) < 0.07f);
    expect_to_be_true(loudest(samples + 4027 + YAUDIO_RAMP_FRAMES, 1000 - YAUDIO_RAMP_FRAMES) == 0.0f);
    yaudio_update(audio);
    expect_to_be_false(yaudio_voice_is_active(audio, voice));
    yaudio_destroy(audio);
    return true;
}

static u8 pan_and_limits(void) {
    YAUDIO_CONTEXT* audio = yaudio_create(0);
    YAUDIO_VOICE_HANDLE voice;
    expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 440.0f, .gain = 0.8f, .pan = -1.0f}, &voice));
    expect_to_be_true(yaudio_render_frames(audio, samples, 2000));
    f32 left = 0.0f, right = 0.0f;
    for (u32 i = 0; i < 2000; ++i) {
        left = fabsf(samples[i * 2]) > left ? fabsf(samples[i * 2]) : left;
        right = fabsf(samples[i * 2 + 1]) > right ? fabsf(samples[i * 2 + 1]) : right;
    }
    expect_to_be_true(left > 0.79f && right < 0.0001f);

    // Louder than possible: cut off at 1.
    for (u32 i = 0; i < 8; ++i) expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 440.0f, .gain = 5.0f}, 0));
    expect_to_be_true(yaudio_render_frames(audio, samples, 2000));
    expect_to_be_true(loudest(samples, 4000) == 1.0f);

    const YAUDIO_VOICE_DESC wrong[] = {
        {.frequency = 0.0f, .gain = 1.0f},
        {.frequency = 30000.0f, .gain = 1.0f},
        {.frequency = NAN, .gain = 1.0f},
        {.frequency = 440.0f, .gain = NAN},
        {.frequency = 440.0f, .gain = INFINITY},
        {.frequency = 440.0f, .gain = -1.0f},
        {.frequency = 440.0f, .gain = 1.0f, .pan = 2.0f},
        {.frequency = 440.0f, .gain = 1.0f, .pan = NAN},
        {.source = YAUDIO_SOURCE_MAX, .frequency = 440.0f, .gain = 1.0f},
    };
    for (u32 i = 0; i < sizeof(wrong) / sizeof(wrong[0]); ++i) expect_to_be_false(yaudio_voice_play(audio, &wrong[i], 0));
    expect_to_be_false(yaudio_voice_gain_set(audio, voice, NAN));
    expect_to_be_false(yaudio_master_gain_set(audio, INFINITY));
    expect_to_be_true(yaudio_create(&(YAUDIO_CONFIG){.channel_count = 3}) == 0);
    yaudio_destroy(audio);
    return true;
}

// Nothing is lost when a ring is full: a command says so, and the end of a voice is told later.
static u8 full_rings(void) {
    YAUDIO_CONTEXT* audio = mono_create(16, 4, 2);
    const YAUDIO_VOICE_DESC desc = {.frequency = 440.0f, .gain = 0.01f, .duration_frames = 100};
    YAUDIO_STATS stats;
    for (u32 i = 0; i < 4; ++i) expect_to_be_true(yaudio_voice_play(audio, &desc, 0));
    expect_to_be_false(yaudio_voice_play(audio, &desc, 0));
    yaudio_stats(audio, &stats);
    expect_should_be(4, stats.voices_used);
    expect_should_be(1, stats.commands_dropped);
    expect_to_be_true(yaudio_render_frames(audio, samples, 500));
    yaudio_update(audio);
    yaudio_stats(audio, &stats);
    expect_should_be(2, stats.voices_used);
    expect_to_be_true(yaudio_render_frames(audio, samples, 128));
    yaudio_update(audio);
    yaudio_stats(audio, &stats);
    expect_should_be(0, stats.voices_used);
    expect_should_be(628ULL, stats.frames_rendered);
    yaudio_destroy(audio);
    return true;
}

typedef struct MIX_THREAD {
    YAUDIO_CONTEXT* audio;
    _Atomic u32 should_end;
    b8 is_in_range;
} MIX_THREAD;

static u32 mix_thread_run(void* data) {
    MIX_THREAD* mix = data;
    f32 block[256 * 2];
    mix->is_in_range = true;
    while (!atomic_load(&mix->should_end)) {
        yaudio_render_frames(mix->audio, block, 256);
        for (u32 i = 0; i < 512; ++i) {
            if (!(block[i] >= -1.0f && block[i] <= 1.0f)) mix->is_in_range = false;
        }
    }
    return 0;
}

// One thread mixes like a device would, the other starts, changes and stops voices as fast as it can.
static u8 two_threads(void) {
    YAUDIO_CONTEXT* audio = yaudio_create(&(YAUDIO_CONFIG){.max_voices = 8, .command_capacity = 16, .event_capacity = 4});
    MIX_THREAD mix = {.audio = audio};
    YTHREAD thread = {0};
    expect_to_be_true(ythread_create(mix_thread_run, &mix, false, &thread));
    YAUDIO_VOICE_HANDLE voices[8] = {0};
    u32 started = 0;
    for (u32 i = 0; i < 200000; ++i) {
        YAUDIO_VOICE_HANDLE* voice = &voices[i % 8];
        if (!yaudio_voice_is_active(audio, *voice)) {
            started += yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 100.0f + (f32)(i % 1000), .gain = 0.5f, .duration_frames = i % 3 ? i % 500 : 0}, voice);
        } else if (i % 5 == 0) {
            yaudio_voice_stop(audio, *voice);
        } else {
            yaudio_voice_gain_set(audio, *voice, (f32)(i % 10) * 0.1f);
        }
        yaudio_update(audio);
    }
    // Every voice comes to its end and is given back.
    YAUDIO_STATS stats = {.voices_used = 1};
    for (u32 wait = 0; wait < 5000 && stats.voices_used; ++wait) {
        for (u32 i = 0; i < 8; ++i) yaudio_voice_stop(audio, voices[i]);
        ythread_sleep(&thread, 1);
        yaudio_update(audio);
        yaudio_stats(audio, &stats);
    }
    atomic_store(&mix.should_end, 1);
    ythread_join(&thread);
    yaudio_destroy(audio);
    expect_should_be(0, stats.voices_used);
    expect_to_be_true(started > 8);
    expect_to_be_true(mix.is_in_range);
    return true;
}

void yaudio_register_tests(void) {
    test_manager_register_test(sine_is_exact_without_allocating, "Audio: a sine is exact, and mixing allocates nothing.");
    test_manager_register_test(result_does_not_depend_on_size_of_requests, "Audio: the result doesn't depend on how many frames are asked for.");
    test_manager_register_test(voices_end_and_their_handles_with_them, "Audio: voices end, and old handles don't reach new voices.");
    test_manager_register_test(changes_do_not_click, "Audio: starting, stopping and changing a voice doesn't click.");
    test_manager_register_test(pan_and_limits, "Audio: pan, too loud and wrong values.");
    test_manager_register_test(full_rings, "Audio: full rings lose nothing.");
    test_manager_register_test(two_threads, "Audio: voices are changed while another thread mixes.");
}
