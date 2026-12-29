#include "yaudio_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <audio/yaudio_clip.h>
#include <audio/yaudio_internal.h>
#include <core/ymemory.h>
#include <core/ythread.h>
#include <io/filesystem.h>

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

// ---- Clips ----

static YAUDIO_VOICE_DESC clip_desc(YAUDIO_CLIP_HANDLE clip) {
    return (YAUDIO_VOICE_DESC){.source = YAUDIO_SOURCE_CLIP, .clip = clip, .gain = 1.0f};
}

static u8 clip_from_samples(void) {
    static i16 ramp[1000];
    for (u32 i = 0; i < 1000; ++i) ramp[i] = (i16)(i * 30);
    YAUDIO_CONTEXT* audio = mono_create(0, 0, 0);
    YAUDIO_CLIP_HANDLE clip;
    YAUDIO_VOICE_HANDLE voice;
    expect_to_be_true(yaudio_clip_create(audio, ramp, 1000, 1, RATE, &clip));

    // Sample by sample what was put in, from the first to the last.
    YAUDIO_VOICE_DESC desc = clip_desc(clip);
    expect_to_be_true(yaudio_voice_play(audio, &desc, &voice));
    expect_to_be_true(yaudio_render_frames(audio, samples, 500));
    expect_should_be(500ULL, yaudio_voice_position(audio, voice));
    expect_to_be_true(yaudio_render_frames(audio, samples + 500, 700));
    for (u32 i = 0; i < 1200; ++i) expect_to_be_true(samples[i] == (i < 1000 ? (f32)ramp[i] / 32768.0f : 0.0f));
    yaudio_update(audio);
    expect_to_be_false(yaudio_voice_is_active(audio, voice));

    // Round and round, and faster.
    desc.is_looping = true;
    expect_to_be_true(yaudio_voice_play(audio, &desc, &voice));
    expect_to_be_true(yaudio_render_frames(audio, samples, 2500));
    for (u32 i = 0; i < 2500; ++i) expect_to_be_true(samples[i] == (f32)ramp[i % 1000] / 32768.0f);
    expect_to_be_true(yaudio_voice_looping_set(audio, voice, false));
    expect_to_be_true(yaudio_voice_pitch_set(audio, voice, 2.0f));
    expect_to_be_true(yaudio_render_frames(audio, samples, 300));
    for (u32 i = 0; i < 240; ++i) expect_to_be_true(fabsf(samples[i] - (f32)ramp[500 + i * 2] / 32768.0f) < 0.0001f);
    expect_to_be_true(loudest(samples + 250, 50) == 0.0f);
    yaudio_update(audio);
    expect_to_be_false(yaudio_voice_is_active(audio, voice));

    // Wrong ones.
    expect_to_be_false(yaudio_clip_create(audio, ramp, 0, 1, RATE, &(YAUDIO_CLIP_HANDLE){0}));
    expect_to_be_false(yaudio_clip_create(audio, ramp, 10, 3, RATE, &(YAUDIO_CLIP_HANDLE){0}));
    desc.pitch = 100.0f;
    expect_to_be_false(yaudio_voice_play(audio, &desc, 0));
    yaudio_clip_unload(audio, clip);
    desc.pitch = 1.0f;
    expect_to_be_false(yaudio_voice_play(audio, &desc, 0));
    expect_should_be(YAUDIO_CLIP_NONE, yaudio_clip_state(audio, clip));
    yaudio_destroy(audio);
    expect_should_be(0ULL, ymemory_get_tag_usage(MEMORY_TAG_AUDIO));
    return true;
}

static YAUDIO_CLIP_DATA level_data(u32 frame_count, i16 level) {
    YAUDIO_CLIP_DATA data = {.samples = yallocate(sizeof(i16) * frame_count, MEMORY_TAG_AUDIO), .frame_count = frame_count, .channel_count = 1, .sample_rate = RATE};
    for (u32 i = 0; i < frame_count; ++i) data.samples[i] = level;
    return data;
}

// What plays goes on with the old samples, the next voice has the new ones, and the handle stays.
static u8 clip_gets_new_samples(void) {
    YAUDIO_CONTEXT* audio = yaudio_create(&(YAUDIO_CONFIG){.sample_rate = RATE, .channel_count = 1, .max_clips = 3});
    YAUDIO_CLIP_HANDLE clip;
    YAUDIO_VOICE_HANDLE early, late;
    expect_to_be_true(yaudio_clip_add(audio, &clip) && yaudio_clip_state(audio, clip) == YAUDIO_CLIP_LOADING);
    const YAUDIO_VOICE_DESC desc = clip_desc(clip);
    expect_to_be_true(yaudio_voice_play(audio, &desc, &early));
    yaudio_update(audio);
    expect_to_be_true(yaudio_render_frames(audio, samples, 100) && loudest(samples, 100) == 0.0f);
    YAUDIO_CLIP_DATA data = level_data(1000, 8192);
    expect_to_be_true(yaudio_clip_set(audio, clip, "first", &data) && !data.samples);
    yaudio_update(audio);
    expect_to_be_true(yaudio_render_frames(audio, samples, 400) && samples[0] == 0.25f && samples[399] == 0.25f);

    data = level_data(2000, 4096);
    expect_to_be_true(yaudio_clip_set(audio, clip, "second", &data) && yaudio_clip_state(audio, clip) == YAUDIO_CLIP_READY);
    expect_to_be_true(yaudio_voice_play(audio, &desc, &late));
    expect_to_be_true(yaudio_render_frames(audio, samples, 700));
    expect_to_be_true(samples[0] == 0.375f && samples[599] == 0.375f && samples[600] == 0.125f);
    yaudio_update(audio);
    expect_to_be_true(!yaudio_voice_is_active(audio, early) && yaudio_voice_is_active(audio, late));
    // One that failed leaves it as it is.
    expect_to_be_true(!yaudio_clip_set(audio, clip, "third", 0) && yaudio_clip_state(audio, clip) == YAUDIO_CLIP_READY);

    // Its end is the end of old ones too, also when there is no place for one more.
    data = level_data(3000, 2048);
    expect_to_be_true(yaudio_clip_set(audio, clip, "fourth", &data) && yaudio_voice_play(audio, &desc, 0));
    data = level_data(3000, 1024);
    expect_to_be_true(yaudio_clip_set(audio, clip, "fifth", &data) && yaudio_voice_play(audio, &desc, 0));
    data = level_data(3000, 512);
    expect_to_be_true(!yaudio_clip_set(audio, clip, "sixth", &data) && !data.samples);
    yaudio_clip_unload(audio, clip);
    expect_to_be_true(yaudio_render_frames(audio, samples, 2 * YAUDIO_RAMP_FRAMES));
    yaudio_update(audio);
    expect_to_be_true(yaudio_render_frames(audio, samples, 100) && loudest(samples, 100) == 0.0f);
    expect_to_be_false(yaudio_voice_is_active(audio, late));

    // Unloaded before it got any, and one that never gets any.
    expect_to_be_true(yaudio_clip_add(audio, &clip) && yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.source = YAUDIO_SOURCE_CLIP, .clip = clip, .gain = 1.0f}, &early));
    yaudio_clip_unload(audio, clip);
    yaudio_update(audio);
    expect_to_be_false(yaudio_voice_is_active(audio, early));
    expect_to_be_true(yaudio_clip_add(audio, &clip) && !yaudio_clip_set(audio, clip, "none", 0) && yaudio_clip_state(audio, clip) == YAUDIO_CLIP_FAILED);
    yaudio_destroy(audio);
    expect_should_be(0ULL, ymemory_get_tag_usage(MEMORY_TAG_AUDIO));
    return true;
}

// A clip of another rate, slower and faster than it was recorded, is still the same sine.
static u8 clip_pitch_and_rate(void) {
    static i16 sine[24000];
    for (u32 i = 0; i < 24000; ++i) sine[i] = (i16)lrint(16000.0 * sin(2.0 * 3.14159265358979323846 * 200.0 * i / 24000.0));
    const f32 pitches[4] = {0.3f, 1.0f, 1.7f, 8.0f};
    for (u32 p = 0; p < 4; ++p) {
        YAUDIO_CONTEXT* audio = mono_create(0, 0, 0);
        YAUDIO_CLIP_HANDLE clip;
        expect_to_be_true(yaudio_clip_create(audio, sine, 24000, 1, 24000, &clip));
        YAUDIO_VOICE_DESC desc = clip_desc(clip);
        desc.pitch = pitches[p];
        desc.is_looping = true;
        expect_to_be_true(yaudio_voice_play(audio, &desc, 0));
        // An odd size, down to blocks of a single frame.
        for (u32 done = 0; done < 9030; done += 129) expect_to_be_true(yaudio_render_frames(audio, samples + done, 129));
        f32 error = 0.0f;
        for (u32 i = 0; i < 9030; ++i) {
            const f32 wanted = (f32)(16000.0 / 32768.0 * sin(2.0 * 3.14159265358979323846 * 200.0 * (f64)pitches[p] * i / RATE));
            error = fabsf(samples[i] - wanted) > error ? fabsf(samples[i] - wanted) : error;
        }
        expect_to_be_true(error < 0.002f);
        yaudio_destroy(audio);
    }
    return true;
}

static u8 clip_jumps_do_not_click(void) {
    static i16 sine[RATE];
    for (u32 i = 0; i < RATE; ++i) sine[i] = (i16)(30000.0 * sin(2.0 * 3.14159265358979323846 * 200.0 * i / RATE));
    YAUDIO_CONTEXT* audio = mono_create(0, 0, 0);
    YAUDIO_CLIP_HANDLE clip;
    YAUDIO_VOICE_HANDLE voice;
    expect_to_be_true(yaudio_clip_create(audio, sine, RATE, 1, RATE, &clip));
    const YAUDIO_VOICE_DESC desc = clip_desc(clip);
    expect_to_be_true(yaudio_voice_play(audio, &desc, &voice));
    expect_to_be_true(yaudio_render_frames(audio, samples, 1060));
    expect_to_be_true(yaudio_voice_seek(audio, voice, 30100));
    expect_to_be_true(yaudio_render_frames(audio, samples + 1060, 1000));
    const u64 position = yaudio_voice_position(audio, voice);
    expect_to_be_true(position > 30700 && position <= 31100);
    yaudio_clip_unload(audio, clip);  // while it plays
    expect_to_be_true(yaudio_render_frames(audio, samples + 2060, 1000));
    expect_to_be_true(largest_step(samples, 3060) < 0.04f);
    expect_to_be_true(loudest(samples + 2060 + 300, 700) == 0.0f);
    yaudio_update(audio);
    expect_to_be_false(yaudio_voice_is_active(audio, voice));
    expect_to_be_true(!audio->clips[clip.index].is_used);
    yaudio_destroy(audio);
    expect_should_be(0ULL, ymemory_get_tag_usage(MEMORY_TAG_AUDIO));
    return true;
}

#ifdef YAUDIO_MINIAUDIO

#define TONE_FOLDER "test/audio/files/"
#define LONG_FILE ".zig-cache/audio_test_long.wav"
#define LONG_FRAMES (RATE * 4)

// Until nothing has to be read or decoded anymore.
static b8 jobs_wait(YAUDIO_CONTEXT* audio) {
    for (u32 wait = 0; wait < 20000; ++wait) {
        yaudio_update(audio);
        b8 is_done = true;
        for (u32 i = 0; i < audio->max_clips; ++i) {
            if (audio->clips[i].is_used && atomic_load(&audio->clips[i].state) == YAUDIO_CLIP_LOADING) is_done = false;
        }
        for (u32 i = 0; i < audio->max_streams; ++i) {
            const YAUDIO_STREAM* stream = &audio->streams[i];
            if (stream->is_used && (stream->is_closing || atomic_load(&stream->is_queued) || yaudio_stream_needs_work(stream))) is_done = false;
        }
        if (is_done && !audio->voices_waiting) return true;
        ythread_sleep(0, 1);
    }
    return false;
}

// Like a device that is never too fast for the files.
static b8 render_waiting(YAUDIO_CONTEXT* audio, f32* out, u32 frame_count) {
    for (u32 done = 0; done < frame_count;) {
        const u32 count = frame_count - done < 1024 ? frame_count - done : 1024;
        if (!jobs_wait(audio) || !yaudio_render_frames(audio, out + (size_t)done * audio->channel_count, count)) return false;
        done += count;
    }
    return true;
}

static u32 crossings_count(const f32* stereo, u32 channel, u32 frame_count) {
    u32 count = 0;
    for (u32 i = 1; i < frame_count; ++i) count += stereo[(i - 1) * 2 + channel] < 0.0f && stereo[i * 2 + channel] >= 0.0f;
    return count;
}

// Each has half a second of 440 Hz left and 660 Hz right, at 44,100 Hz.
static u8 clip_formats(void) {
    const char* names[4] = {TONE_FOLDER "tone.wav", TONE_FOLDER "tone.flac", TONE_FOLDER "tone.mp3", TONE_FOLDER "tone.ogg"};
    for (u32 n = 0; n < 4; ++n) {
        for (u32 is_streamed = 0; is_streamed < 2; ++is_streamed) {
            f32* out = is_streamed ? other_samples : samples;
            YAUDIO_CONTEXT* audio = yaudio_create(0);
            YAUDIO_CLIP_HANDLE clip;
            YAUDIO_VOICE_HANDLE voice;
            // Played before it is loaded.
            expect_to_be_true(yaudio_clip_load(audio, names[n], is_streamed ? YAUDIO_CLIP_STREAM : YAUDIO_CLIP_MEMORY, &clip));
            const YAUDIO_VOICE_DESC desc = clip_desc(clip);
            expect_to_be_true(yaudio_voice_play(audio, &desc, &voice));
            expect_to_be_true(jobs_wait(audio));
            YAUDIO_CLIP_INFO info;
            expect_to_be_true(yaudio_clip_info(audio, clip, &info));
            expect_should_be(2, info.channel_count);
            expect_should_be(is_streamed, (u32)info.is_streamed);
            // MP3 has silence around it.
            expect_to_be_true(info.frame_count >= 23990 && info.frame_count <= (n == 2 ? 27000 : 24010));
            expect_to_be_true(is_streamed ? info.memory_bytes == 0 && info.memory_bytes_per_voice >= 262144 : info.memory_bytes == info.frame_count * 4);
            expect_to_be_true(render_waiting(audio, out, 30000));
            const u32 left = crossings_count(out + 4000, 0, 19200), right = crossings_count(out + 4000, 1, 19200);
            expect_to_be_true(left >= 175 && left <= 177 && right >= 263 && right <= 265);
            const f32 peak = loudest(out + 4000, 38400);
            // The MP3 encoder made it 5% quieter.
            expect_to_be_true(peak > 0.47f && peak < 0.53f);
            yaudio_update(audio);
            expect_to_be_false(yaudio_voice_is_active(audio, voice));
            yaudio_destroy(audio);
        }
        // Both ways, the same is heard.
        for (u32 i = 0; i < 60000; ++i) expect_to_be_true(fabsf(samples[i] - other_samples[i]) < 0.0001f);
    }
    expect_should_be(0ULL, ymemory_get_tag_usage(MEMORY_TAG_AUDIO));
    return true;
}

// Four seconds of 200 Hz in mono, whose loudness says where in the file it is.
static f32 long_file_sample(u64 frame) {
    return (0.2f + 0.6f * (f32)frame / LONG_FRAMES) * (f32)sin(2.0 * 3.14159265358979323846 * 200.0 * (f64)(frame % 240) / RATE);
}

static b8 long_file_write(void) {
    static struct {
        u8 header[44];
        i16 data[LONG_FRAMES];
    } wav;
    const u32 size = sizeof(wav.data);
    const u32 values[11] = {0x46464952, 36 + size, 0x45564157, 0x20746D66, 16, 0x00010001, RATE, RATE * 2, 0x00100002, 0x61746164, size};
    memcpy(wav.header, values, 44);
    for (u32 i = 0; i < LONG_FRAMES; ++i) wav.data[i] = (i16)(long_file_sample(i) * 32767.0f);
    return filesystem_write_file(LONG_FILE, &wav, sizeof(wav));
}

static u8 stream_seeks_and_loops(void) {
    expect_to_be_true(long_file_write());
    YAUDIO_CONTEXT* audio = mono_create(0, 0, 0);
    YAUDIO_CLIP_HANDLE clip;
    YAUDIO_VOICE_HANDLE voice;
    expect_to_be_true(yaudio_clip_load(audio, LONG_FILE, YAUDIO_CLIP_STREAM, &clip));
    YAUDIO_VOICE_DESC desc = clip_desc(clip);
    desc.is_looping = true;
    expect_to_be_true(yaudio_voice_play(audio, &desc, &voice));

    // Through the ring's end, exactly what is in the file.
    static f32 long_samples[LONG_FRAMES + RATE];
    expect_to_be_true(render_waiting(audio, long_samples, LONG_FRAMES + RATE));
    for (u32 i = 0; i < LONG_FRAMES + RATE; ++i) expect_to_be_true(fabsf(long_samples[i] - long_file_sample(i % LONG_FRAMES)) < 0.0002f);
    expect_should_be((u64)RATE, yaudio_voice_position(audio, voice));

    // To places far away, also twice in a row, and never with a click. Afterwards the place is right.
    const u64 places[4] = {150000, 1000, 191000, 60000};
    for (u32 i = 0; i < 4; ++i) {
        if (i == 2) yaudio_voice_seek(audio, voice, 5);
        expect_to_be_true(yaudio_voice_seek(audio, voice, places[i]));
        expect_to_be_true(render_waiting(audio, samples, 6000));
        expect_to_be_true(largest_step(samples, 6000) < 0.03f);
        const u64 end = yaudio_voice_position(audio, voice);
        for (u32 k = 0; k < 2000; ++k) {
            const u64 frame = (end + LONG_FRAMES - 2000 + k) % LONG_FRAMES;
            expect_to_be_true(fabsf(samples[4000 + k] - long_file_sample(frame)) < 0.0002f);
        }
    }

    // It ends if it doesn't go round anymore.
    expect_to_be_true(yaudio_voice_looping_set(audio, voice, false));
    expect_to_be_true(yaudio_voice_seek(audio, voice, LONG_FRAMES - 1000));
    expect_to_be_true(render_waiting(audio, samples, 4000));
    yaudio_update(audio);
    expect_to_be_false(yaudio_voice_is_active(audio, voice));

    // A file that is too slow: silence, fades around it, and nothing is left out.
    desc.is_looping = false;
    expect_to_be_true(yaudio_voice_play(audio, &desc, &voice));
    expect_to_be_true(jobs_wait(audio));
    expect_to_be_true(yaudio_render_frames(audio, long_samples, 70000));
    YAUDIO_STATS stats;
    yaudio_stats(audio, &stats);
    expect_should_be(1, stats.stream_gaps);
    expect_to_be_true(render_waiting(audio, long_samples + 70000, 20000));
    expect_to_be_true(largest_step(long_samples, 90000) < 0.03f);
    expect_to_be_true(loudest(long_samples + 66000, 3000) == 0.0f && loudest(long_samples + 80000, 1000) > 0.3f);

    // Mixing a stream doesn't allocate either.
    MEMORY_HEAP_STATS before, after;
    expect_to_be_true(jobs_wait(audio));
    ymemory_heap_stats(&before);
    memory_system_lock(true);
    yaudio_render_frames(audio, samples, 10000);
    memory_system_lock(false);
    ymemory_heap_stats(&after);
    expect_should_be(before.total_allocations, after.total_allocations);
    expect_should_be(before.failed_count, after.failed_count);
    yaudio_destroy(audio);  // while it plays
    filesystem_remove(LONG_FILE);
    expect_should_be(0ULL, ymemory_get_tag_usage(MEMORY_TAG_AUDIO));
    return true;
}

// Effects and music together, more than fit, thrown away in the middle of loading, and files that aren't there.
static u8 clips_in_a_hurry(void) {
    YAUDIO_CONTEXT* audio = yaudio_create(&(YAUDIO_CONFIG){.max_voices = 32, .max_clips = 8, .max_streams = 2});
    PRINT_DEBUG("The following errors about missing and wrong files are intentional.");
    for (u32 round = 0; round < 60; ++round) {
        YAUDIO_CLIP_HANDLE clips[5];
        const char* names[5] = {TONE_FOLDER "tone.ogg", TONE_FOLDER "tone.mp3", TONE_FOLDER "tone.flac", TONE_FOLDER "missing.wav", "test/audio/main.c"};
        for (u32 i = 0; i < 5; ++i) {
            if (i > 2 && round % 20) {
                clips[i] = YAUDIO_INVALID_CLIP;
                continue;
            }
            expect_to_be_true(yaudio_clip_load(audio, names[i], (round + i) % 2 ? YAUDIO_CLIP_STREAM : YAUDIO_CLIP_MEMORY, &clips[i]));
        }
        for (u32 v = 0; v < 12; ++v) {
            YAUDIO_VOICE_DESC desc = clip_desc(clips[v % 5]);
            desc.pitch = 0.5f + (f32)(v % 4);
            desc.is_looping = v % 2;
            YAUDIO_VOICE_HANDLE voice;
            if (yaudio_voice_play(audio, &desc, &voice) && v % 3 == 0) yaudio_voice_seek(audio, voice, v * 1000);
        }
        for (u32 i = 0; i < round % 7; ++i) {
            yaudio_update(audio);
            expect_to_be_true(yaudio_render_frames(audio, samples, 700));
        }
        for (u32 i = 0; i < 5; ++i) yaudio_clip_unload(audio, clips[i]);
        // Everything is given back, whatever it was doing.
        b8 is_empty = false;
        for (u32 wait = 0; wait < 20000 && !is_empty; ++wait) {
            yaudio_update(audio);
            yaudio_render_frames(audio, samples, 128);
            YAUDIO_STATS stats;
            yaudio_stats(audio, &stats);
            is_empty = !stats.voices_used;
            for (u32 i = 0; i < 8; ++i) is_empty = is_empty && !audio->clips[i].is_used;
            for (u32 i = 0; i < 2; ++i) is_empty = is_empty && !audio->streams[i].is_used;
            if (wait > 100) ythread_sleep(0, 1);
        }
        expect_to_be_true(is_empty);
    }
    yaudio_destroy(audio);
    expect_should_be(0ULL, ymemory_get_tag_usage(MEMORY_TAG_AUDIO));
    return true;
}

#endif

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

// Volume and pan at once, evenly in the time that was asked for, and a stereo clip as one sound.
static u8 voices_move_evenly(void) {
    YAUDIO_CONTEXT* audio = yaudio_create(0);
    i16 sides[2000][2];
    for (u32 i = 0; i < 2000; ++i) {
        sides[i][0] = 16384;
        sides[i][1] = 0;
    }
    YAUDIO_CLIP_HANDLE clip;
    YAUDIO_VOICE_HANDLE voice;
    expect_to_be_true(yaudio_clip_create(audio, sides[0], 2000, 2, RATE, &clip));
    expect_to_be_true(yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.source = YAUDIO_SOURCE_CLIP, .clip = clip, .gain = 1.0f, .pan = -1.0f, .is_mono = true, .is_looping = true}, &voice));
    expect_to_be_true(yaudio_render_frames(audio, samples, 1280));
    expect_to_be_true(fabsf(samples[2558] - 0.25f) < 0.0001f && fabsf(samples[2559]) < 0.0001f);
    expect_to_be_true(yaudio_voice_place_set(audio, voice, 0.5f, 1.0f, 0.1f));
    expect_to_be_true(yaudio_render_frames(audio, samples, 6000));
    for (u32 i = 0; i < 4800; ++i) {
        const f32 way = (f32)(i + 1) / 4800.0f;
        expect_to_be_true(fabsf(samples[i * 2] - 0.25f * (1.0f - way)) < 0.0005f && fabsf(samples[i * 2 + 1] - 0.125f * way) < 0.0005f);
    }
    expect_to_be_true(fabsf(samples[11998]) < 0.0001f && fabsf(samples[11999] - 0.125f) < 0.0001f);
    expect_to_be_false(yaudio_voice_place_set(audio, voice, NAN, 0.0f, 0.1f));
    expect_to_be_false(yaudio_voice_place_set(audio, voice, 1.0f, 2.0f, 0.1f));
    expect_to_be_false(yaudio_voice_place_set(audio, voice, 1.0f, 0.0f, NAN));
    YAUDIO_STATS stats;
    yaudio_stats(audio, &stats);
    expect_to_be_true(stats.voices_max == YAUDIO_DEFAULT_MAX_VOICES && stats.streams_max == YAUDIO_DEFAULT_MAX_STREAMS && !stats.streams_used);
    yaudio_destroy(audio);
    return true;
}

void yaudio_graph_register_tests(void);

void yaudio_register_tests(void) {
    test_manager_register_test(voices_move_evenly, "Audio: volume and pan move evenly, and a stereo clip moves as one.");
    test_manager_register_test(sine_is_exact_without_allocating, "Audio: a sine is exact, and mixing allocates nothing.");
    test_manager_register_test(result_does_not_depend_on_size_of_requests, "Audio: the result doesn't depend on how many frames are asked for.");
    test_manager_register_test(voices_end_and_their_handles_with_them, "Audio: voices end, and old handles don't reach new voices.");
    test_manager_register_test(changes_do_not_click, "Audio: starting, stopping and changing a voice doesn't click.");
    test_manager_register_test(pan_and_limits, "Audio: pan, too loud and wrong values.");
    test_manager_register_test(full_rings, "Audio: full rings lose nothing.");
    test_manager_register_test(two_threads, "Audio: voices are changed while another thread mixes.");
    test_manager_register_test(clip_from_samples, "Audio: a clip plays its samples exactly, once, in a loop and faster.");
    test_manager_register_test(clip_gets_new_samples, "Audio: a clip gets other samples while it plays.");
    test_manager_register_test(clip_pitch_and_rate, "Audio: pitch and sample rates.");
    test_manager_register_test(clip_jumps_do_not_click, "Audio: jumping in a clip and unloading it doesn't click.");
#ifdef YAUDIO_MINIAUDIO
    test_manager_register_test(clip_formats, "Audio: WAV, FLAC, MP3 and OGG, from memory and streamed.");
    test_manager_register_test(stream_seeks_and_loops, "Audio: streams go round, jump, and wait for a slow file.");
    test_manager_register_test(clips_in_a_hurry, "Audio: clips are loaded, played and thrown away in any order.");
#endif
    yaudio_graph_register_tests();
}
