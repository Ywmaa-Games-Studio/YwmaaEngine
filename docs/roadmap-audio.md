# Audio Roadmap

How YwmaaEngine handles real-time audio across games, apps, VR, and web — combining vendored **`miniaudio`** (single C header, MIT/Unlicense) for cross-platform device I/O & decoding with YwmaaEngine's own pure-C, lock-free, zero-allocation **`YAUDIO` node-graph mixer, synthesizer, and effects engine**.

**After each finished step:** update this file (remove the finished step, record results in `docs/audio-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
Authoring / Main / Game / Editor Thread
  ├── YWORLD reflected components (AudioListener, AudioSource; planned: AudioReverbZone)
  ├── Assets: decoded clips, streaming files (.wav/.ogg/.flac/.mp3), .y_audio_graph (ytext)
  ├── Editor Audio Patch Editor (existing ui_graph.c + live auditioning + peak/RMS meters)
  └── Lock-free SPSC command ring (yaudio_cmd_push — zero mutexes)
        ▼
Real-Time Audio Thread (zero allocs · zero locks · zero disk I/O · zero logging)
  └── Immutable Compiled YAUDIO_GRAPH (Kahn topological sort, fixed 64/128-frame blocks,
      atomic pointer swap for zero-click hot-editing)
        ├── Sources: Sample Player · Stream Reader · Oscillators · Noise · ADSR · Mic In · Custom DSP
        ├── Modulation/Math: Gain · Mix · Pan · LFO · Smooth · Multiply/Add · Sample & Hold
        ├── Filters & FX: Biquad (LP/HP/BP/Notch) · SVF · Delay · FDN Reverb · Compressor/Limiter
        │                 Sidechain Ducking · Distortion/Bitcrush · Chorus/Flanger
        ├── Spatializers: 3D Core (attenuation, pan, cones, Doppler) + optional VR HRTF plugin
        └── Named Buses: Master · Music · SFX · Voice · UI (telemetry via SPSC event ring)
        ▼
Device I/O & Decoding (miniaudio behind C seam / -Daudio=none stub)
  Linux (PipeWire/Pulse/ALSA) · Windows (WASAPI) · macOS (CoreAudio)
  Android/Quest (AAudio/OpenSL ES) · Web (Web Audio API / AudioWorklet)
  Background streaming decode runs on job_system → lock-free PCM ring buffers
```

## Constraints

- **Hard real-time audio thread:** Zero `yallocate`/`yfree`, zero mutexes/locks, zero disk I/O, zero logging/printing, and zero unbounded loops inside the audio callback. All voices, nodes, delay lines, and scratch blocks are pre-allocated from a dedicated `YHEAP` / `POOL_ALLOCATOR` / fixed arena at init or off-thread graph compile.
- **Zero-click hot-swap:** Editing a node graph compiles a new immutable `YAUDIO_GRAPH` off-thread, swaps it atomically at a block boundary (with optional short crossfade), and retires the old graph back to the main thread for freeing.
- **Cross-platform parity:** The same `YAUDIO` graph executes identically on Linux, Windows, macOS, Android, Quest, and Web.
- **Deterministic headless testing:** Offline pull mode (`yaudio_render_frames(ctx, out_pcm, frame_count)`) tests every DSP node, graph cycle check, envelope, spatializer, and zero-alloc rule inside `zig build test` without audio hardware.
- **Clean opt-out:** `-Daudio=none` (automatic on `YPLATFORM_NONE` and headless servers) compiles audio out with zero `miniaudio` symbols.

## Core Design

### Generational Handles & Lock-Free Rings

All audio resources use opaque generational handles (`{ u32 index; u32 generation; }`): `YAUDIO_CLIP_HANDLE`, `YAUDIO_VOICE_HANDLE`, `YAUDIO_BUS_HANDLE`, and `YAUDIO_GRAPH_HANDLE`. The main thread sends commands through a bounded SPSC ring; the audio thread sends completion events, voice states, and per-bus peak/RMS meters back through a separate SPSC ring.

### Immutable Compiled `YAUDIO_GRAPH` & `.y_audio_graph`

- **Same pattern as `render_graph.c`:** Patch graphs compile off-thread via Kahn topological sort with cycle detection into a flat, cache-friendly array of DSP nodes running in fixed audio blocks (64 or 128 frames for low latency and sample-accurate modulation).
- **Procedural synth & FX in v1:** Voices can run either simple sample playback or an instantiated patch graph (oscillators, envelopes, filters, modulation, reverb, delay) driven by runtime parameters (`yaudio_param_set`).
- **Source-control-friendly authoring:** Saved in unified canonical `ytext` (`.y_audio_graph`, sorted keys, omitted defaults, UTF-8/LF) and edited visually inside the Editor using existing `ui_graph.c` ([roadmap-editor.md](roadmap-editor.md)).

### Named Mixer Buses & Sidechain Ducking

Named buses (`Master`, `Music`, `SFX`, `Voice`, `UI`) are designated sub-mix nodes inside the graph — supporting per-bus gain, mute/solo, send/return effect chains, sidechain ducking (e.g., duck `Music` automatically when `Voice` is active), and live peak/RMS telemetry.

### 3D Spatialization + Optional VR HRTF

- **Core v1 spatializer:** Inverse/linear/exponential distance attenuation, stereo panning, directional cones, Doppler shift, and listener velocity.
- **Optional HRTF plugin (`YAUDIO_HRTF_PLUGIN`):** Binaural HRTF node (e.g., Steam Audio / SOFA / compact KEMAR table) dropped straight into the graph for Quest 3S and desktop headphones without bloating core builds.

### Streaming & Memory Footprints

- Short SFX decode fully into RAM.
- Long music/ambience streams from `vfs` on `job_system` workers feeding lock-free PCM ring buffers (never reading disk on the audio thread). OGG files stay in memory in their compressed form, because their decoder can only seek there.
- `yaudio_clip_info` gives the exact bytes of a loaded clip. Once assets are cooked, they feed into `ASSET_MEMORY_FOOTPRINT` / `LEVEL_MEMORY_MANIFEST` ([roadmap-assets.md](roadmap-assets.md)).

### Microphone Capture & Voice-Chat Hook

- A separate lock-free capture ring buffer fed by `miniaudio`'s capture device, with device selection, gain, mute, simple VAD energy threshold, and runtime permission hooks (Android, Quest, Web).
- Exposes raw PCM frames cleanly for future Opus voice chat over [roadmap-networking.md](roadmap-networking.md).

## Steps

Each step fits roughly one session. Steps 1 (the core, offline mixing, devices through `miniaudio`, and `-Daudio=none`), 2 (clips from files, in memory and streamed), and 3 (lock-free `YAUDIO_GRAPH` DSP node graph engine & named mixer buses) are done, and so is the part of step 6 that games need first: `AudioSource` and `AudioListener` in scenes. See [audio-history.md](audio-history.md).

**Where things are, for whoever does step 4** (2026-12-29):

- `engine/src/audio/yaudio_graph.{h,c}` has the fixed-block DSP graph runtime: `yaudio_graph_node_type_register`, `yaudio_graph_builder_*`, Kahn topological compiler with cycle diagnostics (`YAUDIO_GRAPH_DIAG`), greedy 64-byte-aligned buffer-pool reuse, fan-in summing, built-ins `"bus"`, `"gain"`, `"mix"`, `"custom"`, and atomic 128-frame crossfade hot-swap (`yaudio_graph_swap`) with deferred owner-thread retirement (`retired_graphs` SPSC ring + overflow list). Step 4 registers its new generators/math/FX node types directly through `yaudio_graph_node_type_register` (from `yaudio_graph_init_builtins` or a new init helper called in `yaudio_create`).
- `engine/src/audio/yaudio_bus.{h,c}` manages named buses (`Master`, `Music`, `SFX`, `Voice`, `UI` plus user-created nested buses up to `YAUDIO_MAX_BUSES`), click-free gain/mute/solo hierarchy ramps, and lock-free atomic peak/RMS/clip telemetry (`yaudio_bus_meter`).
- `AudioSource.bus` (`yname`, default empty = `Master`) routes scene voices to named buses and updates live via `yaudio_voice_bus_set`.
- Tests: `test/src/audio/yaudio_tests.c` and `test/src/audio/yaudio_graph_tests.c`, run by `zig build test-audio` (ReleaseSafe + Debug, single- and multi-threaded) and `audio_test_tsan` inside `zig build test-tsan`. New source files go into both `addAudioProgram` and `audio_tsan_srcs` in `build.zig`.
- To check a device without making noise, play into a PulseAudio server of your own with a null sink and record its monitor. Blocking PulseAudio isn't enough: miniaudio goes on to ALSA, which is heard.
- Not tried yet: listening on Windows, Android and Quest (`--character-course` has sounds on moving platforms, and shows whether turning the head is heard), the click that browsers want before the first sound, and the output closing in the background on Android.

### 4. Built-In Synthesis & Effect Nodes (Procedural Synths + FX)
- **Scope:** Implement core modular synthesis and effect nodes:
  - *Generators:* Oscillators (`sin`, `saw`, `square`, `triangle` with phase/anti-aliasing option), Noise (`white`, `pink`, `brown`), `ADSR` Envelope.
  - *Control/Math:* `LFO`, Gain, Mix, Pan, Smooth/Glide, Multiply/Add, Sample-and-Hold.
  - *Filters & FX:* Biquad (`LP`/`HP`/`BP`/`Notch`), State-Variable Filter, Delay/Echo, FDN/Schroeder Reverb, Compressor/Limiter, Sidechain Ducking, Distortion/Bitcrush, Chorus/Flanger.
- **Files:** `engine/src/audio/nodes/yaudio_nodes_{gen,math,fx}.{h,c}`, tests in `test/src/audio/`.
- **Watch out:** Guard all filters/delays against NaN/Inf/denormals (flush-to-zero) and unstable feedback gains so user-patched graphs cannot blow up speakers or stall CPUs.
- **Done when:** Every node has deterministic offline unit tests (frequency/amplitude/envelope/filter response, NaN immunity, denormal safety, CPU cost benchmark per 1,000 blocks).

### 5. `.y_audio_graph` Serialization & Modular Audio Patch Editor (`ui_graph.c`)
- **Scope:** Serialize/deserialize `YAUDIO_GRAPH` patches and synth presets in canonical `ytext` (`.y_audio_graph`), build an Editor Audio Patch panel on existing `ui_graph.c` with typed audio/control sockets, parameter drag inputs, live oscilloscope & peak/RMS meters, real-time hot-swap auditioning, and `yundo` support.
- **Files:** `engine/src/audio/yaudio_serialize.{h,c}`, `editor_lib/src/panel_audio_graph.{h,c}`, tests in `test/src/audio/`.
- **Watch out:** Keep color-coded sockets clear (audio stream vs. control rate vs. trigger/gate) and prevent editing from allocating on the audio thread.
- **Done when:** Users can wire an oscillator → ADSR → filter → reverb → `Master` graph visually, hear it live while tweaking knobs, undo/redo edits, and save/reload byte-identical `.y_audio_graph` files.

### 6. More for Sounds in Scenes
- **Done:** `AudioSource` and `AudioListener`, distance, sides, and the editor's lines for both distances ([audio-history.md](audio-history.md)).
- **Scope:** Directional cones, Doppler shift with the speed of source and listener, and an `AudioReverbZone` component, which needs the effects of step 4. Editor lines for cones and zones. Playing a sound in the editor without starting the game.
- **Files:** `engine/src/scene/scene_audio.{h,c}`, `builtin_components.{h,c}`, tests in `test/src/scene/scene_audio_tests.c`.
- **Watch out:** Something that is placed anew (a teleport) isn't fast, and must not be heard as Doppler.
- **Done when:** A passing source changes its pitch smoothly, walking into a zone brings its reverb in without a click, both are saved in `.y_scene`, and a frame allocates nothing.

### 7. Optional VR HRTF Binaural Spatializer Plugin
- **Scope:** Add an optional `YAUDIO_HRTF_PLUGIN` interface and binaural HRTF node (e.g., compact KEMAR/SOFA table or optional Steam Audio backend) that drops straight into `YAUDIO_GRAPH`, with an A/B toggle against the stereo panner and Quest 3S CPU profiling.
- **Files:** `engine/src/audio/yaudio_hrtf.{h,c}`, optional HRTF plugin, Quest verification.
- **Watch out:** Keep large HRTF datasets optional so default Web/MCU builds stay lean.
- **Done when:** Head-tracked Quest 3S audio gives accurate front/back/elevation cues well within the audio frame budget.

### 8. Microphone Capture Ring Buffer & Voice-Chat Hook
- **Scope:** Add lock-free mic capture ring buffer via `miniaudio` capture device with device selection, gain, mute, VAD energy threshold, level meter, and Android/Quest/Web runtime permission plumbing. Expose a clean PCM pull API for future Opus voice chat in [roadmap-networking.md](roadmap-networking.md).
- **Files:** `engine/src/audio/yaudio_capture.{h,c}`, platform permission hooks, tests in `test/src/audio/`.
- **Watch out:** Handle device hot-unplug and sample-rate mismatch cleanly without stalling or crashing the capture ring.
- **Done when:** Testbed records/monitors mic input with live level meter and VAD indicator on desktop (and builds cleanly on Android/Quest/Web).

## Later / Backlog (Post-v1)

- **Text-to-Speech (TTS) & speech synthesis** platform hook (OS native APIs on desktop, mobile, and web).
- **Acoustic occlusion & raycast reverb:** use `YPHYSICS_WORLD` raycasts ([roadmap-physics.md](roadmap-physics.md)) for wall low-pass muffling and dynamic room-size reverb estimation.
- **Voice chat codec (Opus):** wire `yaudio_capture` + [roadmap-networking.md](roadmap-networking.md) into 3D `AudioSource` playback.
- **Cook-time audio transcoding:** Ogg Vorbis / Opus re-encoding per target in `zig build assets`.

## Decisions

- **Vendored `miniaudio` I/O + custom lock-free `YAUDIO` graph** (owner, 2026-12-25): `miniaudio` handles PipeWire/ALSA/WASAPI/CoreAudio/AAudio/Web Audio and decoding; YwmaaEngine owns the lock-free zero-alloc DSP graph, spatializer, and `.y_audio_graph` format, with `-Daudio=none` opt-out.
- **Full node-graph synthesis & FX in v1** (owner, 2026-12-25): procedural oscillators/noise/ADSR/LFO, filters/delay/FDN reverb/compressor/ducking/distortion/chorus, named mixer buses, and a live modular patch editor built on `ui_graph.c`.
- **Core 3D spatial in v1 → optional VR HRTF next** (owner, 2026-12-25): attenuation/pan/cones/Doppler first, then an optional binaural HRTF plugin node for Quest VR.
- **Mic capture ring in v1, TTS post-v1** (owner, 2026-12-25): lock-free mic capture ready for future Opus voice chat; TTS deferred to a post-v1 platform hook.
