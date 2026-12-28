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

Finished: the `Animator` component, events in clips, poses and clips for own programs, and **Step 2 — Compiled Flat `ANIM_GRAPH`** ([animation-history.md](animation-history.md)).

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
| [yanim_blend.h](../engine/src/animation/yanim_blend.h) | Feathered bone masks with active-joint bitsets, masked sampling/blending, local & mesh-space additive, 1D/2D Cartesian & Directional gradient band weights, dead blending (inertialization), and event-marker phase sync |
| [yanim_graph.h](../engine/src/animation/yanim_graph.h) | Compiled flat post-order pose DAG (`Clip`, `Blend1D`, `Blend2D`, `StateMachine`, `Layered`, `Additive`, `Slot`), greedy pose-register allocation, `.y_anim_graph` canonical `ytext` codec, dynamic clip overrides, zero-pointer relocatable `YANIM_INSTANCE` snapshots, lazy inactive-branch skipping, and parallel `yanim_graph_batch_evaluate` |
| [yanim_graph_system.h](../engine/src/animation/yanim_graph_system.h) | `ASSET_TYPE_ANIM_GRAPH` (`.y_anim_graph`) background loading & hot-reload through `asset_system` |
| [scene_animation.h](../engine/src/scene/scene_animation.h) | Runs `Animator` components (single-clip or `graph` with `clip_overrides`) beside a scene tree: parameters, slots, overrides, events with sounds, poses that code changes, and joint world transforms |
| `.import` files of models | The events of each clip (`anim:Walk.events`), edited in the Inspector of the model and cooked into its `.y_model` |
| `editor_lib/src/editor_animation.{h,c}` | Previews an Animator (single-clip scrubber or live graph parameters, active states, and one-shot slot controls) in the Viewport |
| `engine/src/renderer/skinning.{h,c}` + `builtin.skinning.compute.wgsl` | GPU compute skinning (up to 4 joints per vertex) once per frame, working across Vulkan, WebGPU, Web, shadows, picking, MDI, and VR (100 animated foxes at ~45 FPS on Mali-G610) |
| `mesh_loader.c` | Loads skeletons and animation clips of glTF files, cooked into `.y_model` files ([assets](roadmap-assets.md)) |
| `testbed_lib/src/game_editor_mockup.c` | Existing curve editor and `ui_graph.c` node-graph UI building blocks |

**Missing today:** unified `.y_anim` curve/property timelines, procedural IK, root motion, morph targets (blend shapes), animation compression, and Editor node-graph/timeline authoring panels.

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

### 1. Unified Curve Core & Property Timelines
- **Is there already:** events in clips, told once in both directions and across loops (`animation_layer_advance`), and clips made in code.
- **Scope:** Build the shared curve/keyframe evaluator (`STEP`/`LINEAR`/`CUBIC_BEZIER`/`HERMITE` + tween easings), `.y_anim` canonical `ytext` clip format, generic `YPROPERTY_DESC` property-track binding (for lights, cameras, transforms, audio, UI), with events as they are now. Clips made in code can be saved as `.y_anim`, and an entity's Animator can name such files besides its model's own clips, as a new property.
- **Files:** `engine/src/animation/{yanim_curve,yanim_clip,yanim_timeline}.{h,c}`, tests in `test/src/animation/`.
- **Watch out:** Keep `animation_system.h` backwards compatible while refactoring skeletal sampling onto the shared curve core; ensure zero per-frame allocations.
- **Done when:** Unit tests verify curve accuracy, tweening reflected `YWORLD` properties, and zero allocations during playback.

### 3. Root Motion Extraction & `YWORLD` ECS Integration
- **Is there already:** the `Animator` component, poses on all cores, and skipping those of hidden entities (`mesh_instance.is_hidden`).
- **Scope:** Add a `TimelinePlayer` component, fewer updates for characters that are far away or outside of the view, rigid parts that hang on a joint (now they stay where they are), and optional root-motion delta extraction forwarding to `CharacterController` / `RigidBody`.
- **Files:** `engine/src/scene/scene_animation.{h,c}`, `engine/src/animation/`, tests in `test/src/animation/`.
- **Watch out:** Keep loop-wrap root motion deltas continuous (never teleport backward when a walk cycle loops).
- **Done when:** Root-motion locomotion drives a testbed character cleanly across loops and state transitions, and 100+ animated characters update in parallel across `job_system`.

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

### 7. Editor Animation Graph & Timeline / Curve Editor Panels
- **Scope:** Build two Editor panels ([roadmap-editor.md](roadmap-editor.md)) on existing `ywmaa_ui` widgets:
  - **Animation Graph Panel (`ui_graph.c`):** edit states, transitions, blend trees, masks, and live parameters with active-state highlighting.
  - **Timeline & Curve Editor Panel (mockup curve canvas):** keyframe dopesheet, Bezier tangent handles, property tracks (`YPROPERTY_DESC`), event markers, scrubbing, live viewport preview, and `yundo` integration.
- **Files:** `editor_lib/src/{panel_anim_graph,panel_timeline}.{h,c}`.
- **Done when:** Users can visually author a camera/light/character timeline and edit a character state machine live with undo/redo and canonical `.y_anim` / `.y_anim_graph` saving.

## Later / Backlog (Post-v1)

- **Active ragdolls & physics blending:** blend animated poses smoothly into/out of Jolt ragdolls ([roadmap-physics.md](roadmap-physics.md)).
- **Motion matching:** pose-database search for ultra-responsive character locomotion.
- **GPU-side pose evaluation:** evaluate simple clips/blend trees in compute shaders for huge RTS crowds.
- **Spring / secondary motion bones:** lightweight Verlet/spring solver for hair, capes, ears, and straps.

## Decisions

- **Compiled flat `ANIM_GRAPH` design** (owner, 2026-12-28): composable pose DAG compiled via Kahn topological sort into flat `eval_order[]` with greedy pose-register reuse (zero recursion, zero per-frame allocs); default **Dead Blending / Inertialization** + optional per-transition crossfade; **Gradient Band** 2D blend trees (Cartesian & Directional, top-4 pruned) with existing `ANIMATION_EVENT.name` sync markers; feathered bone masks compiled to active-joint bitsets; named one-shot/montage **Slots**; local-space & mesh-space **Additive**; dynamic **Clip Overrides** (`Animator.clip_overrides` + runtime API); flat zero-pointer relocatable `YANIM_INSTANCE`; and live parameter/slot preview in the Editor Inspector.
- **Events belong to the clip** (owner, 2026-12-27): in the model's `.import`, so that all scenes have the same ones and none has to say anything. Not in the Animator.
- **Own programs get poses and clips in code** (owner, 2026-12-27): files for them come with `.y_anim` in step 1.
- **An Animator names its clip by text** (2026-12-27), so it survives another version of the model, and later things are new properties beside it.
- **Unified animation core** (owner, 2026-12-25): one curve/keyframe timeline system powering skeletal characters, morph targets, and arbitrary reflected `YPROPERTY_DESC` properties (UI, cameras, lights, audio, shaders).
- **Compiled flat `ANIM_GRAPH` + `ui_graph.c` editor** (owner, 2026-12-25): state machines, 1D/2D blend trees, bone masks, and additive layers compiled flat with zero per-frame allocs.
- **Full v1 character suite** (owner, 2026-12-25): procedural IK (Two-Bone, FABRIK, Look-At, foot grounding, VR hand/head), root motion, animation events/notifies, and GPU morph targets all included in v1.
