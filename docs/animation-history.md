# Animation History

Finished steps of the animation system. For what comes next, see [roadmap-animation.md](roadmap-animation.md). How characters get from glTF files to the screen is in [renderer-history.md](renderer-history.md#skeletal-animation-drawing).

## Parts of steps 1 and 3: animations in scenes (2026-12-27)

- **Component:** `Animator` (`clip`, `speed`, `is_looping`, `plays_at_start`), edited in the Inspector and saved in `.y_scene`. The clip is a name, so it stays right when the model gets more of them.
- **Playing ([scene_animation.h](../engine/src/scene/scene_animation.h)):** Beside a scene tree, as `scene_physics.h` and `scene_audio.h` are. `GAME.animation` gives it to scripts: play with a fade, stop, pause, jump in time, and ask what plays and whether it has ended. A looping clip that plays already goes on when it is played again, so a script can say in every frame what should play.
- **Fades:** The player knows two clips. When a third one begins during a fade, it fades from what is seen at that moment, so nothing jumps.
- **Events:** A time, a name, and a sound with a volume if wanted. They belong to the clip and are written in the model's `.import` file (`anim:Walk.events`), edited in the Inspector of the model, and cooked into the `.y_model`. Each is told once per round, however the time is divided, also backwards and in steps of several rounds. The sound is played where the entity is, with the settings of its AudioSource if it has one.
- **For own programs:** [animation_clip.h](../engine/src/systems/animation_clip.h) makes, copies and changes clips in code. `scene_animation_clips_set` plays them on an entity, `scene_animation_pose_callback_set` changes each pose before it is drawn, `scene_animation_joint_matrix_get` says where a joint is, and `render_scene_instance_pose_set` shows any pose without a scene.
- **Time without a renderer:** The Animators keep the time themselves and give the renderer finished matrices. So events and joints work on a server and in tests, and a hidden character goes on. Poses are made on all cores, and only for those that are drawn or asked for.
- **Editor:** The clip is chosen from those of the model. Below it, ▶ shows it in the Viewport, with a slider for the time. The scene isn't changed by that.
- **Testbed:** `--character-course` has a character from [KayKit](https://www.kaylousberg.com) (CC0) that stands, walks, runs, jumps and lands, with steps that are heard. The camera is behind it, and in VR still in its head. The rows of `--characters=<N>` use Animators too.

**Compared with Unity, Godot, Unreal and Bevy:**

| | Unity | Godot | Unreal | Bevy | Here |
|---|---|---|---|---|---|
| Playing one clip | An `Animator` with a graph; the older `Animation` component without | `AnimationPlayer` with a list of its own | `Play Animation` on the mesh, or a graph | `AnimationPlayer`, always with a graph | `Animator` with a clip of the model. A graph becomes a property of it |
| Fading | `CrossFade` | `play(name, blend)` | Montages, or in the graph | `AnimationTransitions` | `scene_animation_play(…, fade)` |
| Events | In the clip, call a function by its name | A track that calls a method | Notifies in the clip, one kind plays a sound | In the clip, sent to observers | In the clip, a list to read each frame, with a sound if wanted |
| Changing the pose in code | `LateUpdate` or animation jobs | `SkeletonModifier3D` | Nodes in the graph | Systems after the animation | A callback after the clips |

**Checked (2026-12-27):**

| What | Result |
|---|---|
| Unit tests of scenes with animations | 5 new ones: playing, fading and ending, events forwards, backwards and over several rounds, own clips and poses, many at once without allocations, and a scene file |
| `zig build test-animation`, ReleaseSafe and Debug, with and without threads | 6/6 each |
| Linux, `--character-course`, with screenshots and recorded from a silent output | The character stands, runs where it goes, jumps and lands. A step is heard every 0.36 s when running, as the events say |
| The editor by script, with screenshots | Choosing a clip, ▶, pause and the slider for the time. Adding an event to a model and importing it again |
| 100 and 1,000 characters on a PC, against the player of the renderer alone | No difference larger than between two runs of the same |
| 100 characters on a phone (Mali-G610), old and new in turns | 22.5 and 22.1 ms per frame before, 22.6 and 22.4 ms now |
| `--character-course` on the phone | The character stands on the course as on the PC, in a screenshot. Not moved, and not listened to |
| Pictures, and `--stress-swap=2` and `--stress-rebuild=2` with the course and with 100 characters | All the same in Release and Debug, no failures, nothing leaked |
| Windows, web and Quest | They build. Not tried yet |

**Known limits:** During a fade only the clip that comes in tells its events, and a clip without length tells none. If two clips turn a joint about half a turn away from each other, the shorter way can change during the fade, and the joint jumps; the front paws of the fox do so between Walk and Run. Parts of a model that hang on a joint without being skinned don't follow it yet. Characters far away are animated as often as near ones.

## Step 2: Compiled flat `ANIM_GRAPH` (2026-12-28)

- **Math & Blend Core ([yanim_blend.h](../engine/src/animation/yanim_blend.h)):** Feathered bone masks (`joint`, `weight`, `fade_depth`, `include_children`) compiled to active-joint bitsets + float weights that skip zero-weight joints completely; masked sampling and blending; local-space and mesh-space additive blending (Unreal-style Aim Offsets); 1D linear and 2D Gradient Band Interpolation (Freeform Cartesian & Directional, top-4 pruned, degenerate/collinear-safe); **Dead Blending / Inertialization** capture and apply; and event-marker phase sync reusing `ANIMATION_EVENT.name` (e.g., `"step"`) with automatic normalized-phase fallback.
- **Compiled Flat Pose DAG ([yanim_graph.h](../engine/src/animation/yanim_graph.h)):** Composable DAG of `Clip`, `Blend1D`, `Blend2D`, `StateMachine`, `Layered`, `Additive`, and `Slot` nodes compiled via Kahn topological sort (with cycle detection) into a flat post-order `eval_order[]` array with greedy pose-register reuse — zero recursion, zero pointer chasing, zero per-frame heap allocations, and top-down `needed_mask` skipping of inactive branches. Includes canonical `ytext` `.y_anim_graph` parsing/loading/writing, skeleton binding (`YANIM_BINDING`), dynamic clip overrides, flat zero-pointer relocatable `YANIM_INSTANCE` (`memcpy` snapshots & FNV-1a hash), and parallel `yanim_graph_batch_evaluate` on `job_system` v2.
- **Asset System & Hot-Reload ([yanim_graph_system.h](../engine/src/animation/yanim_graph_system.h)):** Registered `ASSET_TYPE_ANIM_GRAPH` (`.y_anim_graph`, folder `"animations"`, `uses_gpu = false`) with background loading and file-watch hot-reload preserving parameter values via `param_cache` on `ANIMATED`.
- **Scene Integration ([scene_animation.h](../engine/src/scene/scene_animation.h), `Animator`):** Added reflected `graph` (`ASSET_TYPE_ANIM_GRAPH`) and `clip_overrides` (`YLIST`, up to 16) on `ANIMATOR_COMP`; single-clip `Animator` scenes remain completely unchanged. Added typed parameter setters/getters (`float`/`bool`/`int`/`trigger` by name and cached ID), named one-shot/montage slots (`scene_animation_slot_play`/`_stop`/`_is_playing`), runtime clip overrides (`scene_animation_clip_override_set`/`_clear`), and active state queries (`scene_animation_graph_state_get`). Fixed two bugs caught by tests: `.y_anim_graph` now loads concurrently with the model on frame 0, and active graph entities advance state machines, slots, and events even when headless or hidden.
- **Editor Live Preview (`editor_lib/src/editor_animation.{h,c}`):** Pressing ▶ on an `Animator` with a `graph` shows live active state labels, parameter sliders/checkboxes/number inputs/trigger buttons, and per-slot clip dropdown + Play controls in the Viewport (keeping single-clip Animator UI unchanged). Also updated Asset Browser filter (`"Anim Graphs"`), icon, and help text.
- **Demos & Benchmark:** Added [`character_locomotion.y_anim_graph`](../assets/animations/character_locomotion.y_anim_graph), [`animation_graph.y_scene`](../assets/scenes/examples/animation_graph.y_scene), fair stand & sign in [`fair.y_scene`](../assets/scenes/fair.y_scene), upgraded `--character-course` + `testbed_lib/src/player.c` (driving `speed`, `in_air`, `jump`, and `KEY_G` `"Cheer"` slot with single-clip fallback), and [`test/animation/benchmark.c`](../test/animation/benchmark.c).

**Compared with Unreal, Unity, and Godot:**

| | Unreal | Unity | Godot | Here |
|---|---|---|---|---|
| Graph runtime | Pointer-heavy AnimNode graph | Mecanim state machine + layers | AnimationTree node graph | Flat post-order DAG (`eval_order[]`), greedy pose-register reuse, zero recursion |
| Transitions | Inertialization (opt-in) / crossfade | Crossfade | Crossfade | **Dead Blending / Inertialization** by default + per-transition crossfade |
| 2D blend & sync | Blend Space + Sync Markers | Freeform Cartesian/Directional | BlendSpace2D | Top-4 pruned Gradient Band + event-marker sync (`ANIMATION_EVENT.name`) |
| Overrides & slots | Anim Montages + Child Blueprints | AnimatorOverrideController | OneShot + manual tree swaps | Named `Slot` nodes + `clip_overrides` (scene/Inspector & runtime API) |
| Snapshots / rollback | Custom serialization | Not built-in | Not built-in | Flat zero-pointer relocatable `YANIM_INSTANCE` (`memcpy`) |
| Steady-state allocs | Minimal / cached | Minimal | Node-tree overhead | **0** (verified under `memory_system_lock(true)`) |

**Benchmark (`zig build animation-benchmark`):**

- Workload: **1,000 characters × 40 joints × 120 frames** (StateMachine + 2D Directional Blend Tree + Feathered Bone Mask + Mesh-Space Additive + Dead Blending).
- Instance size: **6,416 B/char** (**6.12 MiB total**).
- 1-thread: **13.296 ms/frame** (13.30 µs/char).
- Parallel: **1.567 ms/frame** (1.57 µs/char) — **8.48× speedup** (9.68× on initial run).
- Steady-state allocations: **0** (`memory_system_lock(true)`).
- Determinism: **EXACT** `1T == NT` checksum (`0x1e0de7944d6ca057`).

**Checked (2026-12-28):**

| What | Result |
|---|---|
| `zig build test-animation` (ReleaseSafe & Debug, threaded & `-DYMEMORY_NO_THREADS`) | **12/12** on all 4 variants, 0 leaks in animation code |
| `zig build animation-benchmark` | 1,000 chars × 40 joints in 1.57 ms/frame (8.48× speedup), 0 allocs, bit-exact `1T == NT` |
| `zig build test-tsan` (all 8 multithreaded suites incl. `animation_test_tsan` & `scene_test_tsan`) | Passed, 0 warnings, 0 data races |
| `zig build test-determinism` (64-bit, Debug, no-threads, Debug no-threads) | **3/3** on all 4 variants |
| `zig build docs` & `zig build assets` | 42 pages (3 changed); 247 assets / 473 parts cooked, 0 failed |
| `zig build test` (`test-docs`, `test-games`, `test-scene`, `test-animation`, `editor-pictures`, `asset_check`, `project_scenes_tests`) + `zig build test-unit` | Passed (**728 passed, 0 failed, 1 skipped** across all 4 unit parts, incl. `graph_component_and_reload` hot-reload/slot/events/`.y_scene` round-trip and `graph_preview_in_editor`) |
| `zig build pictures -Doptimize=ReleaseFast` (`vulkan`, `vulkan-legacy`, `vulkan-no-mdi`, `webgpu`, `vr`) | **`PICTURES: all the same`** |
| Cross-platform builds (`x86_64-windows`, `aarch64-linux-android`, `aarch64-linux-android -Dopenxr=true`, `-Dui=none`, `wasm32-emscripten -Doptimize=ReleaseSmall`) | All 5 built cleanly |
| Runtime smoke test (Linux Wayland + Vulkan, RTX 3070 Laptop GPU, Debug) | `--example=animation_graph` (170.9 FPS) and `--character-course` (140.1 FPS): 0 validation errors, 0 leaks, clean shutdown |

## Steps 1 & 3: Unified Curves, `.y_anim` Timelines, Root Motion, Distance Matching, Joint Attachments & LOD Throttling (2026-12-28)

- **Unified Curve Core & `.y_anim` Timelines (Step 1):**
  - [yanim_curve.h](../engine/src/animation/yanim_curve.h): shared evaluator for `STEP`, `LINEAR`, `HERMITE`, 2D `CUBIC_BEZIER` (bounded Newton-Raphson + bisection), 18 easing curves, hint-accelerated segment lookup, float & shortest-hemisphere quaternion eval; `animation_system.c`'s `channel_sample()` now delegates directly to it.
  - [yanim_clip.h](../engine/src/animation/yanim_clip.h) & [yanim_clip_system.h](../engine/src/animation/yanim_clip_system.h): canonical `ytext` `.y_anim` clip asset (`ASSET_TYPE_ANIM_CLIP`, folder `"animations"`, `uses_gpu = false`) carrying skeletal, morph, and reflected `YPROPERTY_DESC` property tracks plus events, with background loading and hot-reload. Added [`demo_timeline.y_anim`](../assets/animations/demo_timeline.y_anim), Asset Browser icon/filter (`"Anim Clips"`), and `Animator.extra_clips` so external `.y_anim` skeletal clips can play beside a model's own clips.
  - [yanim_timeline.h](../engine/src/animation/yanim_timeline.h) & `TimelinePlayer`: binds reflected `YPROPERTY_DESC` tracks to self or a named descendant with zero-allocation advance and deterministic event dispatch across forward, reverse, and multi-loop wraps.
- **Root Motion, Trajectory Table & Distance Matching (Step 3):**
  - [yanim_root_motion.h](../engine/src/animation/yanim_root_motion.h): twist-swing yaw decomposition, `OFF` / `XZ_YAW` (keeps Y hip bob & pitch/roll in pose) / `FULL_3D` modes, named or auto-detected root joint, continuous forward/reverse/multi-loop wrap deltas, flat 30 Hz `YANIM_ROOT_TRAJECTORY`, O(log N) distance/height matching (`ADVANCE`, `FROM_START`, `TO_END`, `HEIGHT`), and `yanim_root_trajectory_sample_relative()` ready for future Motion Matching.
  - Integrated into [yanim_graph.h](../engine/src/animation/yanim_graph.h) via graph-level `root_motion_mode`/`root_joint`, node/state `distance_mode`/`distance_param`/`min_rate`/`max_rate`, dead-blend root velocity fields, parallel `root_regs[]` blended across the entire pose DAG, `yanim_graph_advance_no_pose`, and per-item `dt`/`use_item_dt`/`skip_pose`/`out_root_delta` on `YANIM_GRAPH_BATCH_ITEM`.
  - Exposed on `Animator` (`root_motion`, `root_joint`, `root_motion_apply`, `root_motion_target`) with pull API (`scene_animation_root_motion_get`) and optional auto-apply to `TRANSFORM`, `CHARACTER`, or `RIGID_BODY` (preserving gravity/jump Y in `XZ_YAW`).
- **Rigid Parts, Named Sockets & `JointAttachment` (Step 3):**
  - Model-internal rigid parts hanging on a joint (`attached_joint_plus1` / `attached_joint`, backwards-compatible without a cooked version bump) update directly from `joint_matrices` in `render_scene_instance_pose_matrices_set` with zero GPU skinning cost.
  - Authored named sockets in `.import` (`skel:<name>.sockets`) cook into bytes `[4..12]` of `COOKED_CHUNK_SKELETON` (backwards-compatible) as `SKELETON_SOCKET` entries on `SKELETON`, queried via `scene_animation_socket_matrix_get` (and preferred fallback in `scene_animation_joint_matrix_get`).
  - Added reflected `JointAttachment` ECS component (`target`, `joint`, `inherit_rotation`, `inherit_scale`) evaluated in depth-sorted order with immediate subtree `WorldTransform` propagation via `scene_tree_entity_world_override`.
- **Distance / Frustum LOD Throttling / URO (Step 3):**
  - Screen-size/distance update tiers (1/2/4/8 frames) + Gribb-Hartmann frustum culling + deterministic stagger `((frame_index + entity.index) % interval) == 0` + off-screen `CullPose` (default for `AUTO`: advance SM/slots/events/root-motion with zero bone sampling/upload) or `CullCompletely` + optional parallel skipped-frame pose interpolation batch.
  - Automatically disabled (full-rate) when headless with no camera or manual `scene_animation_lod_view_set`.
  - Added `ANIMATOR_COMP.lod_mode` (`AUTO`, `ALWAYS_FULL`, `CULL_POSE`, `CULL_COMPLETELY`), LOD config/view/stats API, and `game_run.c` camera wiring.

**Compared with Unreal, Unity, and Godot:**

| | Unreal | Unity | Godot | Here |
|---|---|---|---|---|
| Curves & timelines | Curve assets + Sequencer | AnimationCurve + Timeline | Animation tracks / Bezier | One `yanim_curve` core powering skeletal clips, `.y_anim`, and `TimelinePlayer` (`YPROPERTY_DESC`) |
| Root motion | Per-anim root extraction into CharacterMovement | Humanoid/generic delta + `OnAnimatorMove` | `RootMotionView` manual pull | Parallel `root_regs[]` across the whole DAG, continuous loop-wrap deltas, pull **and** auto-apply (`TRANSFORM`/`CHARACTER`/`RIGID_BODY`) |
| Distance matching | Pose/Distance Matching plugin nodes | Custom / third-party | Custom | Built-in O(log N) `ADVANCE`/`FROM_START`/`TO_END`/`HEIGHT` on 30 Hz `YANIM_ROOT_TRAJECTORY` (Motion Matching-ready) |
| Joint attachments | Skeletal Mesh Sockets + AttachToComponent | Transform parent to bone | `BoneAttachment3D` | Rigid model parts (zero skinning) + `.import` named sockets + `JointAttachment` with immediate subtree propagation |
| Update-rate LOD (URO) | `AnimUpdateRateOptimizations` + `VisibilityBasedAnimTickOption` | `AnimatorCullingMode` + manual rate | Manual throttle | Screen-size tiers (1/2/4/8) + frustum culling + deterministic stagger + `CullPose`/`CullCompletely` + parallel pose interp |

**Benchmark (`zig build animation-benchmark`):**

- **Full-rate:** 1,000 chars × 40 joints × 120 frames (instance = 6,480 B, 6.18 MiB total)
  - 1-thread: **13.383 ms/frame** (13.38 µs/char)
  - Parallel: **1.372 ms/frame** (1.37 µs/char) — **9.75× speedup**
  - Steady-state allocs: **0**, `1T == NT` checksum: **EXACT** (`0x1e0de7944d6ca057`)
- **Root Motion + Mixed LOD Crowd:** 1,000 chars (25% full, 25% 1/2×, 25% 1/4×, 25% `CullPose`)
  - 1-thread: **7.043 ms/frame** (7.04 µs/char)
  - Parallel: **0.745 ms/frame** (0.74 µs/char) — **9.46× speedup** (**1.84×** vs. full-rate NT)
  - Steady-state allocs: **0**, `1T == NT` checksum: **EXACT** (`0xed089e590323ba28`)

**Checked (2026-12-28):**

| What | Result |
|---|---|
| `zig build test-animation` (ReleaseSafe & Debug, threaded & `-DYMEMORY_NO_THREADS`) | **20/20** on all 4 variants, 0 warnings, 0 leaks in animation code |
| `zig build animation-benchmark` | Full-rate 1.372 ms/frame (9.75×); RM + LOD crowd 0.745 ms/frame (9.46× / 1.84× vs full-rate NT); 0 allocs; exact `1T == NT` |
| `zig build test-tsan` | **173/173** steps passed, 0 warnings, 0 data races (incl. `animation_test_tsan` & `scene_test_tsan` 96/96) |
| `zig build test-determinism` (64-bit, Debug, no-threads, Debug no-threads) | **3/3** on all 4 variants |
| `zig build assets` | 248 files / 473 parts, 0 cooked, 124 unchanged, 0 failed |
| `zig build docs` & `zig build test-docs` | 44 pages (8 changed); all scripting examples & reference checks passed |
| `zig build test-unit` (4 parts: 151/0/0, 150/0/1, 208/0/0, 220/0/0) | **729 passed, 0 failed, 1 skipped** (incl. `timeline_and_attachments_and_lod` & updated `property_tests.c`) |
| `editor-pictures`, `ui-pictures` (60 screens), `test-games`, `test-scene`, `test-physics`, `test-schedule`, `test-render-extract`, `test-audio`, `test-memory` | Passed |
| Cross-platform & flag builds (`-Dphysics=none`, `-Dui=none`, `x86_64-windows`, `aarch64-linux-android`, `wasm32-emscripten -Doptimize=ReleaseSmall`) | All 5 passed (Emscripten `emcc` link verified with `EMSDK_PYTHON`) |

## Step 7 (part 1): Editor Animation Graph Panel (2026-12-30)

- **`ui_graph.c` Touch & Arrow Support ([ui_graph.h](../ywmaa_ui/src/ui/ui_graph.h)):** Added `ui_graph_socket_anchor_y` and `ui_graph_arrow` (curved bidirectional transition arrows with tangent arrowheads), plus Touch-density sizing (`theme->control_height >= 44.0f`) on node headers, collapse buttons, and socket rows while keeping Compact mode pixel-identical (60/60 `ui-pictures` unchanged).
- **Document Model & Canonical Codec ([anim_graph_doc.h](../editor_lib/src/anim_graph_doc.h)):** Heap-allocated editable document covering all `.y_anim_graph` constructs (root motion, params, bone masks, all 7 node types, state machines, transitions, conditions), canonical `ytext` parse/write (with optional `editor_pos`/`output_pos` layout hints ignored by the runtime parser), deterministic Pose DAG & State Machine auto-layout, cycle/compile validation via `yanim_graph_parse`, and reference-safe add/duplicate/rename/delete/wire mutations.
- **Animation Graph Panel ([panel_anim_graph.h](../editor_lib/src/panel_anim_graph.h)):** Dockable `EDITOR_PANE_ANIM_GRAPH` built on `ui_graph.c` with Pose DAG and State Machine views, left sidebar (`Params` / `Masks` / `Graph` with live preview parameter controls), right context inspector (including `Blend 1D`/`Blend 2D` `UI_PAINT_LIST` visualizers with live marker/crosshair), active-state emerald highlighting, per-panel `yundo` undo/redo, canonical save + `asset_system_reload`, `Ctrl+S`/`Ctrl+Z`/`Ctrl+Shift+Z`/`Ctrl+Y` routing, Compact & Touch layouts, and `#ifdef YUI_YWMAA` no-op stubs.
- **Editor Integration:** Added `EDITOR_PANE_ANIM_GRAPH` to `editor_internal.h` / `editor.c` (`View → Animation Graph`), `"New Animation Graph"` / double-click / context menu in `panel_asset_browser.{h,c}`, `"Edit in Animation Graph"` in `panel_asset_inspector.c`, and an edit-graph button on the `Animator` preview toolbar in `editor_animation.c`.
- **Tests:** Added `anim_graph_doc_roundtrip_and_mutations` and `anim_graph_panel_edit_undo_save_reload` in `test/src/editor/editor_asset_tests.c`, plus `anim-graph-compact` and `anim-graph-touch` in `test/editor_pictures/screens.c` (with temporary asset isolation so unrelated screenshots stay identical).

**Checked (2026-12-30, branch `anim-graph-panel`):**

| What | Result |
|---|---|
| `zig build test-unit` (4 parts: 242/0/0, 221/0/0, 176/0/0, 208/0/1) | **847 passed, 0 failed, 1 skipped** (incl. both new Animation Graph tests) |
| `zig build test-animation` (threaded & `-DYMEMORY_NO_THREADS`) | **20/20** on both variants |
| `zig build ui-pictures` | **60/60** screens look as saved (100% unchanged) |
| `zig build editor-pictures` | **85/85** screens look as saved (only `menu-theme-compact`, `menu-density-touch`, and new `anim-graph-{compact,touch}` updated; 0 touch-size violations) |
| `zig build test -Dui=ywmaa,imgui`, `zig build editor`, `zig build -Dui=none` | All exited 0 cleanly |
| `zig build pictures -Doptimize=ReleaseFast` (`vulkan`, `vulkan-legacy`, `vulkan-no-mdi`, `webgpu`, `vr`) | **`PICTURES: all the same`** |
| Cross-platform builds (`x86_64-windows`, `aarch64-linux-android`, `aarch64-linux-android -Dopenxr=true`) | All 3 succeeded (`wasm32-emscripten` skipped: `deps/emsdk` submodule empty inside worktree) |
