# Audio Roadmap

How YwmaaEngine handles real-time audio across games, apps, VR, and web — combining vendored **`miniaudio`** (single C header, MIT/Unlicense) for cross-platform device I/O & decoding with YwmaaEngine's own pure-C, lock-free, zero-allocation **`YAUDIO` node-graph mixer, synthesizer, and effects engine**.

**After each finished step:** update this file (remove the finished step, record results in `docs/audio-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
Authoring / Main / Game / Editor Thread
  ├── YWORLD reflected components (AudioListener, AudioSource, AudioReverbZone via YPROPERTY_DESC)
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
- Long music/ambience streams from `vfs` on `job_system` workers feeding lock-free PCM ring buffers (never reading disk on the audio thread).
- Cooked audio byte counts feed directly into `ASSET_MEMORY_FOOTPRINT` / `LEVEL_MEMORY_MANIFEST` ([roadmap-assets.md](roadmap-assets.md)).

### Microphone Capture & Voice-Chat Hook

- A separate lock-free capture ring buffer fed by `miniaudio`'s capture device, with device selection, gain, mute, simple VAD energy threshold, and runtime permission hooks (Android, Quest, Web).
- Exposes raw PCM frames cleanly for future Opus voice chat over [roadmap-networking.md](roadmap-networking.md).

## Steps

Each step fits roughly one session.

### 1. `YAUDIO` Core, Offline Render Mode, `miniaudio` Backend & `-Daudio=none`
- **Scope:** Define the pure-C `YAUDIO` API, vendor `miniaudio.h` (MIT/Unlicense) behind `audio_backend_miniaudio.c`, add `-Daudio=miniaudio|none` (auto-`none` on `YPLATFORM_NONE`), implement bounded SPSC command/event rings, pre-allocated voice pool, and offline `yaudio_render_frames()` mode for hardware-free unit tests.
- **Files:** `engine/src/audio/{yaudio,yaudio_types,yaudio_ring}.{h,c}`, `engine/src/audio/vendor/miniaudio.h`, `build.zig`, tests in `test/src/audio/`.
- **Watch out:** Configure `miniaudio` to compile out unused backends/encoders and route its allocations through `ymemory` (`MEMORY_TAG_AUDIO`) at init only; verify zero allocations inside the audio callback using `memory_system_lock` / counter checks.
- **Done when:** A sine-wave offline render test passes in `zig build test` with zero callback allocations, `-Daudio=none` links with zero `miniaudio` symbols, and Linux/Windows/Android/Web compile cleanly (playing a test tone on desktop).

### 2. Clip Loading, Decoding, Streaming Ring Buffers & `ASSET_DOC` Integration
- **Scope:** Decode WAV/FLAC/OGG/MP3 off-thread (`job_system`), distinguish RAM-resident SFX clips from streaming music/ambience via lock-free PCM ring buffers reading through `vfs`, support looping/pitch/seek/sample-rate conversion, and report exact RAM sizes to `ASSET_MEMORY_FOOTPRINT`.
- **Files:** `engine/src/audio/{yaudio_clip,yaudio_stream}.{h,c}`, `engine/src/assets/`, tests in `test/src/audio/`.
- **Watch out:** Handle EOF, loop wrap-around, and seek flushes cleanly across the producer (`job_system`) and consumer (audio thread) without clicking or locking.
- **Done when:** Multiple SFX play simultaneously alongside a looping streamed music track with zero audio-thread allocations, smooth seeking, and zero leaks under `YMEMORY_DEBUG=1`.

### 3. Lock-Free DSP Node Graph Engine (`YAUDIO_GRAPH`) & Named Mixer Buses
- **Scope:** Implement the fixed-block (64/128-frame) DSP graph runtime: node registration/vtable, Kahn topological compiler with cycle detection, flat execution buffer pool, atomic zero-click graph swap with deferred main-thread retirement, named buses (`Master`, `Music`, `SFX`, `Voice`, `UI`) with mute/solo/gain, live peak/RMS meters, and a custom DSP callback node.
- **Files:** `engine/src/audio/{yaudio_graph,yaudio_bus}.{h,c}`, tests in `test/src/audio/`.
- **Watch out:** Never leave dangling node state when hot-swapping graphs; reject cyclic patches with clear diagnostics before swapping; keep buffers 16-byte aligned for SIMD-friendly loops.
- **Done when:** Offline graph tests verify multi-bus summing, cycle rejection, mute/solo, meter telemetry, and live hot-swap across 1,000 blocks with zero clicks, locks, or leaks.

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

### 6. 3D Spatial Audio & `YWORLD` ECS Components
- **Scope:** Add the core 3D spatializer node (inverse/linear/exponential attenuation, stereo pan, directional cones, Doppler shift, listener velocity) and reflected `AudioListener`, `AudioSource`, and `AudioReverbZone` components (`YPROPERTY_DESC`) synced cleanly from `YWORLD`. Add Editor debug-line gizmos for attenuation radii and cones.
- **Files:** `engine/src/audio/{yaudio_spatial,audio_components}.{h,c}`, tests in `test/src/audio/`.
- **Watch out:** Smooth listener/source position deltas per block to avoid zipper noise during fast camera moves or VR head rotation.
- **Done when:** Moving sources around a listener pans/attenuates smoothly with Doppler and zone reverb transitions, saves/loads in `.y_scene`, and runs with zero per-frame allocations.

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
