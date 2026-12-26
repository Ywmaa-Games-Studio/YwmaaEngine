// Plays a tone through the default output, without a window: `zig build audio-tone`.

#include <audio/yaudio.h>
#include <core/logger.h>
#include <core/ymemory.h>
#include <platform/platform.h>

#include <stdio.h>

int main(void) {
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0})) return 1;
    YAUDIO_CONTEXT* audio = yaudio_create(0);
    if (!yaudio_device_start(audio)) {
        printf("There is no audio output.\n");
        yaudio_destroy(audio);
        return 1;
    }
    // From left to right, an octave apart.
    const f32 pans[3] = {-1.0f, 0.0f, 1.0f};
    for (u32 i = 0; i < 3; ++i) {
        printf("%s\n", i == 0 ? "left" : i == 1 ? "middle" : "right");
        fflush(stdout);
        YAUDIO_VOICE_HANDLE voice;
        yaudio_voice_play(audio, &(YAUDIO_VOICE_DESC){.frequency = 220.0f * (f32)(1U << i), .gain = 0.25f, .pan = pans[i], .duration_frames = 36000}, &voice);
        for (u32 wait = 0; wait < 300 && yaudio_voice_is_active(audio, voice); ++wait) {
            platform_sleep(10);
            yaudio_update(audio);
        }
    }
    YAUDIO_STATS stats;
    yaudio_stats(audio, &stats);
    printf("%s, %llu frames, %u voices left\n", yaudio_device_backend_name(audio), stats.frames_rendered, stats.voices_used);
    const b8 worked = stats.frames_rendered >= 3 * 36000 && !stats.voices_used;
    yaudio_destroy(audio);
    const u64 left = ymemory_get_tag_usage(MEMORY_TAG_AUDIO);
    if (left) printf("%llu bytes leaked\n", left);
    memory_system_shutdown(0);
    return worked && !left ? 0 : 1;
}
