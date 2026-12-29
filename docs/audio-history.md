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

## Part of step 6: sounds in scenes (2026-12-27)

- **Components:** `AudioSource` (`sound`, `volume`, `pitch`, `is_looping`, `plays_at_start`, `is_3d`, `falloff`, `min_distance`, `max_distance`, `max_voices`) and `AudioListener` (`is_active`), edited in the Inspector and saved in `.y_scene`.
- **Playing ([scene_audio.h](../engine/src/scene/scene_audio.h)):** Beside a scene tree, as `scene_physics.h` is. `GAME.audio` gives it to scripts: play, stop, pause, and `scene_audio_play_once` for a sound without an entity, such as an explosion. The output is opened when something is heard for the first time.
- **More sources than voices:** Each source keeps its own time, and only those that can be heard have a voice of the mixer. If there are too many, the loudest go first, and those that aren't 3D before all others. One that has a voice keeps it until another is 25% louder, so two of the same loudness don't take turns.
- **Volume and side:** Full volume up to `min_distance`, then half as loud at twice the distance, to nothing at `max_distance` (or evenly, with `linear`). One ear always hears at least a little. The mixer moves both evenly over the length of the frame (`yaudio_voice_place_set`), and mixes stereo files to one channel for 3D.
- **VR:** The head listens, placed as the eyes are.
- **Editor:** "Sound" in the menu for new entities, a speaker in the Scene Tree and the Viewport, and both distances as lines around what is selected.

**Compared with Unity and Godot:**

| | Unity | Godot | Here |
|---|---|---|---|
| Who listens | An `AudioListener`, which has to be there | The camera, unless there is an `AudioListener3D` | As Godot |
| 3D or not | One component with a `spatialBlend` | Three nodes: plain, 2D and 3D | One component with `is_3d` |
| Overlapping itself | `PlayOneShot`, without a limit | `max_polyphony` | `max_voices`, as Godot |
| A sound without an entity | `PlayClipAtPoint` makes an object | Needs a node | `scene_audio_play_once` makes nothing |

**Checked (2026-12-27):**

| What | Result |
|---|---|
| Unit tests of scenes with sound, mixed into memory | 6 new ones: distance and sides, starting and stopping, overlapping, more sources than voices, the listener, and a scene file |
| The mixer | One new test: volume and side move without steps |
| Linux, `--character-course`, recorded from a silent output | The hum gets louder on the way to the platforms, from about 60 to 750, and changes sides as they move. Each jump is heard |
| `ywmaa --run` of a project with a sound 2 m to the right | 13 times as loud on the right |
| `scene_audio_update` on a PC, all in range | 0.01 ms per frame with 100 sources, 0.09 ms with 1,000, 1.1 ms with 10,000. Mixing 64 voices takes 0.4 ms per frame, on the audio thread |
| Windows, web, Android and Quest | They build. Not listened to yet |

**Known limits:** No cones, Doppler, reverb zones or buses yet ([roadmap-audio.md](roadmap-audio.md)). Only left and right can be told apart, not above, below or behind. Every source is updated on the main thread, so 10,000 would be worth spreading out. A sound stays loaded until its scene tree ends. The editor doesn't play sounds itself, only the started game does.

## Step 3: Lock-Free DSP Node Graph Engine (`YAUDIO_GRAPH`) & Named Mixer Buses (2026-12-29)

- **Named mixer buses ([yaudio_bus.h](../engine/src/audio/yaudio_bus.h), [yaudio_bus.c](../engine/src/audio/yaudio_bus.c)):** Five built-in buses (`Master`, `Music`, `SFX`, `Voice`, `UI`) created at `yaudio_create` plus user-created nested buses up to `YAUDIO_MAX_BUSES` (32) with generational `YAUDIO_BUS_HANDLE`s. Click-free `gain`, `mute`, and `solo` hierarchy ramps (mute overrides solo on the same bus; soloing a parent keeps descendants audible through `Master`; rapid graph swaps avoid stretching active ramps). Destroying a user bus reparents children and safely routes playing voices back to `Master`. Lock-free atomic peak/RMS/clip meters (`yaudio_bus_meter`) accumulate across 128-frame windows with partial-window flush so odd chunk sizes never clobber readings. `yaudio_master_gain_set` delegates to the `Master` bus.
- **DSP node graph runtime ([yaudio_graph.h](../engine/src/audio/yaudio_graph.h), [yaudio_graph.c](../engine/src/audio/yaudio_graph.c)):** Reusable node-type registry (`yaudio_graph_node_type_register`) with built-ins `"bus"`, `"gain"`, `"mix"`, and `"custom"` (ad-hoc callback node with optional `init`/`reset`/`destroy` hooks). Graph builder (`yaudio_graph_builder_*`) and deterministic Kahn topological compiler (`yaudio_graph_compile`) rejecting self-loops, multi-node cycles, missing outputs, bad edges/ports, duplicate buses, and unknown types via `YAUDIO_GRAPH_DIAG`. Greedy liveness-based buffer-pool allocation packs the entire compiled graph, node states (>= 16-byte aligned), and audio buffers (64-byte aligned) into one allocation with fan-in multi-edge summing and bus-parent inference through intermediate FX nodes.
- **Real-time integration & hot-swap ([yaudio.c](../engine/src/audio/yaudio.c), [yaudio_internal.h](../engine/src/audio/yaudio_internal.h)):** Dedicated `retired_graphs` SPSC ring (64 slots, separate from `events` so small `event_capacity` rings never interfere) plus an audio-thread overflow list (`retire_next`). Voices mix into per-bus buffers routed by `YAUDIO_VOICE_DESC.{bus,bus_name}` or live `yaudio_voice_bus_set`. `yaudio_graph_swap` performs an atomic 128-frame linear crossfade without double-stepping bus ramps or meters, handles rapid back-to-back swaps cleanly, sanitizes non-finite DSP output to `0.0f`, and drains pending unrendered swaps in `yaudio_destroy`. Zero allocations, locks, logging, or disk I/O on the audio thread.
- **Scene integration:** Added `yname bus` (default empty = `Master`) to `AUDIO_SOURCE_COMP` ([builtin_components.h](../engine/src/scene/builtin_components.h), [scene_audio.c](../engine/src/scene/scene_audio.c)) with live bus switching while playing; regenerated scripting reference docs (`zig build docs`).

**Checked (2026-12-29, rebased on `main` @ `206f8b6b`):**

| What | Result |
|---|---|
| `zig build test-audio` (ReleaseSafe + Debug, single- & multi-threaded) | **23/23 passed** × 4 (15 existing + 8 new graph/bus tests incl. 1,000-block live hot-swap, 16-byte alignment, NaN immunity, cycle diagnostics, zero clicks/allocs/leaks) |
| `zig build test -Dui=ywmaa,imgui` | Passed (exit 0; **818 passed, 0 failed, 1 skipped** unit tests incl. 7/7 `Sounds in scenes:` and updated `property_tests.c`; all 83/83 `editor-pictures` screens look as saved) |
| `zig build test-audio -Daudio=none` & `zig build test -Daudio=none` | Passed (exit 0, incl. ELF symbol check stripping `ma_` / `stb_vorbis_`) |
| `zig build test-tsan` | Passed (exit 0, 0 data races across all suites incl. `audio_test_tsan` and `scene_test_tsan`) |
| `zig build pictures` (`ReleaseFast` and `Debug`) | Passed (`vulkan`, `vulkan-legacy`, `vulkan-no-mdi`, `webgpu`, `vr`: `PICTURES: all the same`) |
| `--stress-swap=2` & `--stress-rebuild=2` (Debug) | `failures=0 max_leaked=0` for both |
| Cross-builds: Windows, Web (`emcc`), Android, Quest (`-Dopenxr=true`) | All 4 passed (exit 0) |
| `zig build docs` | Passed (44 pages, `AudioSource.md` & `components-in-code.md` updated) |
