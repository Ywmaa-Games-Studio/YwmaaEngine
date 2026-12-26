# Audio History

Finished steps of the audio engine. For what comes next, see [roadmap-audio.md](roadmap-audio.md).

## Step 1: core, offline mixing, devices, `-Daudio=none` (2026-12-26)

- **Core ([yaudio.h](../engine/src/audio/yaudio.h)):** One context, made by one allocation, with every voice in it from the start. The thread that owns it sends commands through a ring without locks, and gets the end of voices back through a second one ([yaudio_ring.h](../engine/src/audio/yaudio_ring.h)). If a ring is full, nothing is lost: a command returns false, and the end of a voice is told later.
- **Mixer:** Blocks of 128 frames, commands take effect at the beginning of one. Every change of volume is spread over 256 frames, so nothing clicks. Samples stay between -1 and 1, and NaN is refused before it reaches the audio thread. The only source is a sine.
- **Devices ([audio_backend.h](../engine/src/audio/audio_backend.h)):** [miniaudio](https://github.com/mackron/miniaudio) 0.11.26, unchanged, in `engine/src/audio/vendor`. Only its devices are built. Its memory comes from the engine's heap as `MEMORY_TAG_AUDIO`.
- **Engine:** [audio_system.h](../engine/src/audio/audio_system.h) keeps the program's context. The output is opened by the first one who plays something, so a silent program doesn't hold the device. Console: `audio_tone <Hz> <seconds>`.
- **`-Daudio=none`:** Without miniaudio. Mixing into memory still works, and `yaudio_device_start` returns false. Programs without an operating system never have miniaudio, because the engine isn't built for them.
- **NixOS:** `shell.nix` has libpulseaudio and alsa-lib now, which miniaudio opens while running.

**Checked (2026-12-26):**

| What | Result |
|---|---|
| `zig build test-audio`, ReleaseSafe and Debug | 7/7 each. A sine is within 0.0001 of the formula, the heap is locked while mixing, and the result is the same for any size of request |
| ThreadSanitizer | 7/7, no data races. One test changes voices 200,000 times while another thread mixes |
| Linux, `zig build audio-tone`, recorded from a silent PulseAudio output | 220, 440 and 880 Hz, left, middle and right, nothing leaked. ALSA was opened, too |
| Web, tone from the console command in headless Brave | 439.5 Hz measured for 440 Hz |
| Windows, Android | They build. Not listened to yet |
| `-Daudio=none` | All tests pass, and the engine has no `ma_` symbol (part of `zig build test` with this option) |

**Known limits:** On the web, sound is mixed on the main thread (ScriptProcessorNode, 2048 frames), so a slow frame can interrupt it. AudioWorklet would need other linker options. Browsers start sound only after a click or touch, which miniaudio waits for by itself; the check above skipped that with a browser flag. macOS wasn't built.
