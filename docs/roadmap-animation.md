# Animation Roadmap

How YwmaaEngine drives **everything that moves over time** — skeletal characters, morph targets (blend shapes), procedural IK (feet, hands, VR avatars), root motion, animation events, and arbitrary reflected **`YPROPERTY_DESC`** properties (UI, cameras, lights, audio parameters, shaders) — from one unified, zero-allocation animation core.

**After each finished step:** update this file (remove the finished step, record results in `docs/animation-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
Authoring & Assets (canonical ytext + ui_graph.c + curve editor)
  ├── .y_anim      (unified curve/keyframe clips: skeletal channels, morph weights, YPROPERTY_DESC tracks, events)
  ├── .y_anim_graph (state machines, 1D/2D blend trees, bone masks, additive layers, parameters)
  └── glTF / USD / .blend importers (ASSET_DOC → clips, skins, morph targets, joints)
        ▼
Unified Animation Core (zero per-frame heap allocs, caller-owned poses & scratch_arena)
  ├── Curve & Timeline Evaluator (step / linear / cubic Bezier / Hermite, easing, property tracks)
  ├── Compiled Flat ANIM_GRAPH (state machine + 1D/2D blend trees + layered masks + additive blends)
  ├── Procedural Pose Stack (Two-Bone analytical IK · FABRIK · Look-At · VR head/hand · foot grounding)
  ├── Root Motion Extraction (delta TRS → CharacterController / RigidBody)
  └── Event / Notify Dispatch (deterministic frame-crossing queue → audio footsteps, VFX, callbacks)
        ▼
Outputs
  ├── GPU Skinning Compute Pass (existing skinning.c + builtin.skinning.compute.wgsl) + Morph Targets
  ├── YWORLD reflected properties (Transform, Light, Camera, AudioSource, Material, UI widgets)
  └── Editor Panels (Animation Graph on ui_graph.c · Timeline/Curve Editor on existing curve canvas)
```

Finished: the `Animator` component, events in clips, poses and clips for own programs, **Step 2 — Compiled Flat `ANIM_GRAPH`**, **Step 1 — Unified Curve Core & Property Timelines**, and **Step 3 — Root Motion, Distance Matching, Joint Attachments & LOD Throttling** ([animation-history.md](animation-history.md)).

## Constraints

- **Caller-owned, zero steady-state allocations:** Extends the existing [animation_system.h](../engine/src/systems/animation_system.h) design — poses, parameters, and state live in caller-owned arrays or `YWORLD` archetype chunks, using `scratch_arena` for temporary blend buffers.
- **Parallel & RTS-friendly:** Pose evaluation is pure functions over pose buffers, making it trivial to run hundreds/thousands of characters in parallel on `job_system` with frustum/distance LOD throttling.
- **Deterministic & rollback-safe:** Explicit player time/state structs (no hidden globals) so animation graphs and timelines serialize cleanly for GGPO rollback and `yundo`.
- **Single-source authoring:** `.y_anim` and `.y_anim_graph` use canonical `ytext` (sorted keys, omitted defaults, UTF-8/LF) for clean Git diffs.

## How it works now

| Part | What it does |
|---|---|
| [animation_system.h](../engine/src/systems/animation_system.h) | Caller-owned `JOINT_POSE`, `ANIMATION_LAYER`, and `ANIMATION_PLAYER` (2-clip crossfade, rest pose, clip sampling, pose blending, joint/skin matrix output) with zero per-frame allocations |
| [animation_clip.h](../engine/src/systems/animation_clip.h) | Makes clips in code, copies them, and changes their keys and events |
| [yanim_curve.h](../engine/src/animation/yanim_curve.h) | Shared curve/keyframe evaluator (`STEP`, `LINEAR`, `HERMITE`, 2D `CUBIC_BEZIER` with bounded Newton-Raphson + bisection, 18 easings, hint-accelerated segment lookup, shortest-hemisphere quaternion eval) powering both skeletal clips and property timelines |
| [yanim_clip.h](../engine/src/animation/yanim_clip.h) / [yanim_clip_system.h](../engine/src/animation/yanim_clip_system.h) | Unified `.y_anim` canonical `ytext` clip asset (`ASSET_TYPE_ANIM_CLIP`) supporting skeletal, morph, and reflected `YPROPERTY_DESC` tracks plus events, with background loading & hot-reload |
| [yanim_timeline.h](../engine/src/animation/yanim_timeline.h) | Binds reflected `YPROPERTY_DESC` tracks to an entity or named descendant with zero-alloc advance and deterministic event dispatch across forward, reverse, and multi-loop wraps |
| [yanim_root_motion.h](../engine/src/animation/yanim_root_motion.h) | Twist-swing yaw root motion extraction (`OFF`, `XZ_YAW`, `FULL_3D`), loop-wrap/reverse/multi-loop delta continuity, flat 30 Hz `YANIM_ROOT_TRAJECTORY`, O(log N) distance/height matching, and future-horizon `yanim_root_trajectory_sample_relative()` ready for Motion Matching |
| [yanim_blend.h](../engine/src/animation/yanim_blend.h) | Feathered bone masks with active-joint bitsets, masked sampling/blending, local & mesh-space additive, 1D/2D Cartesian & Directional gradient band weights, dead blending (inertialization), and event-marker phase sync |
| [yanim_graph.h](../engine/src/animation/yanim_graph.h) | Compiled flat post-order pose DAG (`Clip`, `Blend1D`, `Blend2D`, `StateMachine`, `Layered`, `Additive`, `Slot`), greedy pose-register allocation, parallel `root_regs[]` root-motion blending, distance-matching node/state sync, `.y_anim_graph` canonical `ytext` codec, dynamic clip overrides, zero-pointer relocatable `YANIM_INSTANCE` snapshots, lazy inactive-branch skipping, and parallel `yanim_graph_batch_evaluate` with per-item LOD `dt`/`skip_pose` |
| [yanim_graph_system.h](../engine/src/animation/yanim_graph_system.h) | `ASSET_TYPE_ANIM_GRAPH` (`.y_anim_graph`) background loading & hot-reload through `asset_system` |
| [scene_animation.h](../engine/src/scene/scene_animation.h) | Runs `Animator` (single-clip, `extra_clips`, `graph`, `clip_overrides`, root motion pull & auto-apply to `Transform`/`CharacterController`/`RigidBody`, distance/frustum URO LOD throttling with `CullPose`/`CullCompletely` & skipped-frame pose interpolation), `JointAttachment` (named sockets with joint fallback & immediate `WorldTransform` propagation), and `TimelinePlayer` components beside a scene tree |
| Model sockets & rigid parts | Authored named sockets in `.import` (`skel:<name>.sockets`) cooked backwards-compatibly into `SKELETON_SOCKET`, plus model-internal rigid parts following their attached joint with zero GPU skinning cost (`render_scene_instance_pose_matrices_set`) |
| `.import` files of models | The events of each clip (`anim:Walk.events`) and named sockets (`skel:<name>.sockets`), edited in the Inspector of the model and cooked into its `.y_model` |
| `editor_lib/src/editor_animation.{h,c}` | Previews an Animator (single-clip scrubber or live graph parameters, active states, and one-shot slot controls) in the Viewport, with a button to open the graph in the Animation Graph Panel |
| `editor_lib/src/anim_graph_doc.{h,c}` + `panel_anim_graph.{h,c}` | Visual `.y_anim_graph` Editor panel built on `ui_graph.c` (Pose DAG + State Machine views, Parameters/Masks/Graph sidebar, Context Inspector with 1D/2D blend visualizers, live active-state highlighting & preview controls, `yundo` undo/redo, canonical `ytext` save + hot-reload, Compact & Touch) |
| `engine/src/renderer/skinning.{h,c}` + `builtin.skinning.compute.wgsl` | GPU compute skinning (up to 4 joints per vertex) once per frame, working across Vulkan, WebGPU, Web, shadows, picking, MDI, and VR (100 animated foxes at ~45 FPS on Mali-G610) |
| `mesh_loader.c` | Loads skeletons and animation clips of glTF files, cooked into `.y_model` files ([assets](roadmap-assets.md)) |
| `testbed_lib/src/game_editor_mockup.c` | Existing curve editor and `ui_graph.c` node-graph UI building blocks |

**Missing today:** procedural IK, morph targets (blend shapes), animation compression & retargeting, motion matching pose-database search, and the Editor Timeline/Curve Editor panel.

## Core Design

### Unified Curve & Property Timeline Core

One curve evaluator (`STEP`, `LINEAR`, `CUBIC_BEZIER`, `HERMITE`, plus common tween easings) powers **both**:
- **Skeletal & morph channels** (`JOINT_POSE` TRS + scalar blend-shape weights).
- **Generic `YPROPERTY_DESC` tracks** ([roadmap-scenes.md](roadmap-scenes.md)): animate *any* reflected field on an entity (`Transform`, `Light.color`, `Camera.fov`, `AudioSource.volume`, shader params, UI opacity/layout) from the exact same `.y_anim` clip.
- **Event / notify tracks:** timed markers firing deterministically when playback crosses `t` (footstep sounds, hitboxes, particle spawns, function/event callbacks) — respecting reverse playback and loop wraps.

### Compiled Flat `ANIM_GRAPH` (State Machines & Blend Trees)

- Compiles off-thread from `.y_anim_graph` into a flat, cache-friendly array of nodes and parameters (`FLOAT`, `BOOL`, `INT`, `TRIGGER`):
  - **State machines:** states, conditional transitions, crossfade curves, exit time, interruption rules.
  - **1D & 2D blend trees:** linear 1D (idle → walk → run) and Delaunay/freeform-directional 2D (strafe/locomotion).
  - **Layered bone masks & additive blending:** upper-body aim/reload over lower-body locomotion, plus additive breathing/recoil/hit-react overlays.
- **Zero per-frame allocations** at runtime, executed cleanly across `job_system` workers.

### Procedural IK & VR Avatars

Runs as composable post-blend passes directly on `JOINT_POSE` arrays (so IK works seamlessly with GPU skinning):
- **Two-Bone Analytical IK:** fast elbows/knees with pole vectors and soft-extension damping.
- **FABRIK:** arbitrary-length chains (tails, tentacles, robotic arms, spines).
- **Look-At / Aim Constraint:** clamped head/eye/turret tracking with smooth damping.
- **Foot Grounding:** integrates `YPHYSICS_WORLD` raycasts ([roadmap-physics.md](roadmap-physics.md)) to plant feet on stairs/slopes with pelvis offset.
- **VR Upper-Body / Hand Rigging:** maps OpenXR HMD + controller/26-joint hand poses straight onto avatar IK targets.

### Root Motion & Morph Targets (Blend Shapes)

- **Root motion:** optional extraction of root-bone delta `(Δpos, Δrot)` per tick, stripping it from the rendered root pose and forwarding it cleanly into `CharacterController` / `RigidBody` movement ([roadmap-physics.md](roadmap-physics.md)).
- **Morph targets:** sparse delta vertex buffers (position/normal/tangent deltas) evaluated inside `builtin.skinning.compute.wgsl` right before joint skinning — keeping shadows, picking, MDI, and VR in sync with facial expressions and shape keys.

### Animation Compression & Memory Footprints

- Cook-time keyframe reduction (tolerance-based curve decimation + smallest-three quaternion quantization, constant-track elimination) inside `zig build assets` ([roadmap-assets.md](roadmap-assets.md)), reporting exact bytes in `ASSET_MEMORY_FOOTPRINT` / `LEVEL_MEMORY_MANIFEST`.

## Steps

Each step fits roughly one session.

### 4. Procedural IK Suite (Two-Bone, FABRIK, Look-At, Foot Grounding, VR Rig)
- **Scope:** Add composable post-blend IK solvers operating on `JOINT_POSE`: Two-Bone analytical (with pole vector & soft limit), FABRIK chains, clamped Look-At/Aim, physics-raycast foot grounding with pelvis adjustment, and an OpenXR HMD/controller/hand target helper for VR avatars.
- **Files:** `engine/src/animation/yanim_ik.{h,c}`, tests in `test/src/animation/`.
- **Watch out:** Handle unreachable targets gracefully (never produce NaN quaternions or sudden knee pops) and expose IK debug bones/targets via Renderer debug lines.
- **Done when:** Testbed character plants feet accurately on stairs/slopes, tracks targets with head/eyes, drives an arm via FABRIK, and maps XR controller targets onto hands.

### 5. Morph Targets (Blend Shapes) in `ASSET_DOC` & GPU Skinning Compute Pass
- **Scope:** Import glTF/USD morph targets into sparse delta buffers via `ASSET_DOC` (reporting bytes in `ASSET_MEMORY_FOOTPRINT`), upload to GPU storage buffers, and evaluate weighted deltas inside `builtin.skinning.compute.wgsl` before joint skinning (plus CPU fallback for headless/picking if needed).
- **Files:** `engine/src/renderer/skinning.{h,c}`, `assets/shaders/builtin.skinning.compute.wgsl`, `engine/src/assets/`, tests.
- **Watch out:** Zero extra cost for meshes without morph targets; keep WebGPU 128 MiB storage buffer limits in mind.
- **Done when:** A glTF facial/morph-target sample animates smoothly on Vulkan, WebGPU, Web, shadows, and VR with animated weights driven from `.y_anim` or `ANIM_GRAPH`.

### 6. Animation Compression & Retargeting Foundation
- **Scope:** Add cook-time curve decimation + smallest-three quaternion packing + constant-track stripping in `zig build assets`, plus humanoid/bone-mapping retargeting helpers so one clip library can drive rigs with different proportions.
- **Files:** `tools/asset_cooker/anim_cook.c`, `engine/src/animation/yanim_retarget.{h,c}`, tests in `test/src/animation/`.
- **Watch out:** Measure max positional/angular error before and after compression so feet never slide noticeably.
- **Done when:** Cooked clips shrink substantially (reported in `ASSET_MEMORY_FOOTPRINT`) with visually identical playback, and one clip retargets cleanly onto a differently proportioned skeleton.

### 7. Editor Timeline / Curve Editor Panel (Animation Graph Panel done)
- **Done:** **Animation Graph Panel (`editor_lib/src/panel_anim_graph.{h,c}`, `anim_graph_doc.{h,c}`)** built on `ui_graph.c` ([animation-history.md](animation-history.md)) — Pose DAG & State Machine views, Parameters/Masks/Graph sidebar, Context Inspector with 1D/2D blend visualizers, live preview controls & active-state highlighting, `yundo` undo/redo, canonical `.y_anim_graph` saving + hot-reload, and Compact/Touch layouts.
- **Remaining:** **Timeline & Curve Editor Panel (`editor_lib/src/panel_timeline.{h,c}`)** on the mockup curve canvas — keyframe dopesheet, Bezier tangent handles, property tracks (`YPROPERTY_DESC`), event markers, scrubbing, live viewport preview, and `yundo` integration (best built after Step 5 Morph Targets).
- **Done when:** Users can visually author a camera/light/character timeline live with undo/redo and canonical `.y_anim` saving.

## Later / Backlog (Post-v1)

- **Active ragdolls & physics blending:** blend animated poses smoothly into/out of Jolt ragdolls ([roadmap-physics.md](roadmap-physics.md)).
- **Motion matching:** pose-database search for ultra-responsive character locomotion.
- **GPU-side pose evaluation:** evaluate simple clips/blend trees in compute shaders for huge RTS crowds.
- **Spring / secondary motion bones:** lightweight Verlet/spring solver for hair, capes, ears, and straps.

## Decisions

- **Steps 1 & 3 design** (owner, 2026-12-28):
  - **Root motion & trajectory foundation:** unified `yanim_root_motion.{h,c}` with precomputed 30 Hz `YANIM_ROOT_TRAJECTORY`, parallel `root_regs[]` blended across the entire `ANIM_GRAPH` DAG, modes `OFF` / `XZ_YAW` (keeps Y hip bob & pitch/roll in pose) / `FULL_3D`, named or auto-detected root joint, continuous forward/reverse/multi-loop wrap deltas, and both pull API (`scene_animation_root_motion_get`) and optional auto-apply (`MANUAL` / `TRANSFORM` / `CHARACTER` / `RIGID_BODY`, optional `root_motion_target`, preserving gravity/jump Y in `XZ_YAW`).
  - **Distance matching (+ Motion Matching readiness):** full distance matching (`ADVANCE`, `FROM_START`, `TO_END`, `HEIGHT`) via O(log N) binary search over `YANIM_ROOT_TRAJECTORY` with optional `distance_mode`/`distance_param`/`min_rate`/`max_rate` on clip nodes and states; Motion Matching database itself stays deferred, sharing `yanim_root_trajectory_sample_relative()`.
  - **Joint attachments:** all three paths — model-internal rigid parts hanging on a joint (no cooked version bump, zero GPU skinning cost), authored named sockets in `.import` (`skel:<name>.sockets`) + `SKELETON_SOCKET` on `SKELETON`, and reflected `JointAttachment` ECS component (`target`, `joint` with socket preferred/joint fallback, `inherit_rotation`, `inherit_scale`, immediate subtree `WorldTransform` propagation).
  - **Distance / frustum LOD throttling (URO):** screen-size/distance tiers (1/2/4/8 frames) + Gribb-Hartmann frustum culling + deterministic stagger `((frame_index + entity.index) % interval) == 0` + off-screen `CullPose` (default for `AUTO`: advance state/slots/events/root-motion with zero bone work) or `CullCompletely` + optional skipped-frame pose interpolation batch. Disabled (full-rate) when headless with no camera or manual `lod_view`.
  - **Unified curve core & `TimelinePlayer`:** Step 1 bundled with Step 3 (`yanim_curve`, canonical `ytext` `.y_anim` codec & `ASSET_TYPE_ANIM_CLIP`, `yanim_timeline` reflected `YPROPERTY_DESC` tracks, `TimelinePlayer` component, and `Animator.extra_clips`).
- **Compiled flat `ANIM_GRAPH` design** (owner, 2026-12-28): composable pose DAG compiled via Kahn topological sort into flat `eval_order[]` with greedy pose-register reuse (zero recursion, zero per-frame allocs); default **Dead Blending / Inertialization** + optional per-transition crossfade; **Gradient Band** 2D blend trees (Cartesian & Directional, top-4 pruned) with existing `ANIMATION_EVENT.name` sync markers; feathered bone masks compiled to active-joint bitsets; named one-shot/montage **Slots**; local-space & mesh-space **Additive**; dynamic **Clip Overrides** (`Animator.clip_overrides` + runtime API); flat zero-pointer relocatable `YANIM_INSTANCE`; and live parameter/slot preview in the Editor Inspector.
- **Events belong to the clip** (owner, 2026-12-27): in the model's `.import`, so that all scenes have the same ones and none has to say anything. Not in the Animator.
- **Own programs get poses and clips in code** (owner, 2026-12-27): files for them come with `.y_anim` in step 1.
- **An Animator names its clip by text** (2026-12-27), so it survives another version of the model, and later things are new properties beside it.
- **Unified animation core** (owner, 2026-12-25): one curve/keyframe timeline system powering skeletal characters, morph targets, and arbitrary reflected `YPROPERTY_DESC` properties (UI, cameras, lights, audio, shaders).
- **Compiled flat `ANIM_GRAPH` + `ui_graph.c` editor** (owner, 2026-12-25): state machines, 1D/2D blend trees, bone masks, and additive layers compiled flat with zero per-frame allocs.
- **Full v1 character suite** (owner, 2026-12-25): procedural IK (Two-Bone, FABRIK, Look-At, foot grounding, VR hand/head), root motion, animation events/notifies, and GPU morph targets all included in v1.
