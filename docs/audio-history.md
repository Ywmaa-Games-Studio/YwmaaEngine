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

## Step 2: clips from files, in memory and streamed (2026-12-26)

- **Clips ([yaudio_clip.h](../engine/src/audio/yaudio_clip.h)):** `yaudio_clip_load` returns at once, and a background job decodes the file to 16-bit samples at the mixer's rate. What would take more than 1 MiB is streamed, unless the program says otherwise. `yaudio_clip_create` takes samples made in code. Unloading fades out the voices that still play the clip, and frees it when they have ended.
- **Decoding ([yaudio_decoder.h](../engine/src/audio/yaudio_decoder.h)):** miniaudio's own for WAV, FLAC and MP3, stb_vorbis 1.25 for OGG, both reading through the engine's file functions and mounts.
- **Streams ([yaudio_stream.h](../engine/src/audio/yaudio_stream.h)):** Each has a ring of 65,536 frames (1.4 s, 256 KiB). Jumps are numbered: the job notes where in the ring the new place begins, and the audio thread fades out, skips to there and fades in, without anyone waiting. If the file is late, the voice fades out, waits, and goes on where it was. If other jobs keep the workers busy, the main thread decodes a little itself.
- **Pitch:** A curve through four samples (Catmull-Rom), from 1/16 to 8 times. At normal speed, every sample is exactly the one of the file.
- **Main loop:** Audio is updated each time it comes round, not only when a frame is due, so music goes on in a minimized or idle program. On Android, the output is closed while the program is in the background.
- **Assets:** `.wav`, `.flac`, `.mp3` and `.ogg` are assets of the type `audio` and get an ID.
- **Memory:** A context with nothing loaded takes about 73 KiB. Commands are small because how a voice begins is kept beside the ring.

**Checked (2026-12-26):**

| What | Result |
|---|---|
| `zig build test-audio`, ReleaseSafe and Debug, without and with worker threads | 13/13 each |
| ThreadSanitizer, without and with worker threads | 13/13, no data races |
| The four formats, from memory and streamed | The same samples both ways, 440 Hz left and 660 Hz right. The MP3 is as loud as ffmpeg decodes it |
| A 5 second stream across its loop, and jumps | Within 0.0002 of the file everywhere, no step larger than the sine's own |
| Mixing clips and streams | No allocations, with the heap locked |
| Web, a looping OGG in headless Brave | 439.5 Hz measured for 440 Hz, loudness 0.48 of 0.5 |
| Windows, Android | They build. Not listened to yet |

**Known limits:** OGG files stay in memory, compressed, while they play, once per voice. Jumping far into a long MP3 decodes everything before it, on the worker. A streamed voice that is told to stop looping in its last second may go round once more. Closing the output in the background on Android isn't tried yet, because the program still ends there when it loses its window. `ASSET_MEMORY_FOOTPRINT` doesn't exist yet, so the sizes are only in `yaudio_clip_info`.
