# Navigation & Game AI Roadmap

How YwmaaEngine handles **pathfinding, navmeshes, massive RTS flow fields, crowd avoidance, and Game AI decision making** — combining vendored **Recast/Detour** (3D navmesh, zlib license) behind a pure-C seam with YwmaaEngine's own pure-C **Grid A\***, **Flow Fields**, **ORCA/RVO crowd avoidance**, and individually opt-outable **Behavior Trees, FSMs, Utility AI, and Blackboards** authored on `ui_graph.c`.

**After each finished step:** update this file (remove the finished step, record results in `docs/navigation-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
Authoring & Cook Pipeline (zig build assets + Editor ui_graph.c)
  ├── Static / tiled navmeshes cooked offline by Recast → .ywmaa/cache/ + ASSET_MEMORY_FOOTPRINT
  ├── .y_bt / .y_fsm / .y_utility (canonical ytext, editable on ui_graph.c with live debug highlight)
  └── Renderer Debug Lines (navmesh polygons, portals, paths, flow arrows, RVO cones, perception radii)
        ▼
Pure C Frontend (zero-global instantiable YNAV_WORLD over YWORLD + ALLOCATOR/YHEAP)
  ├── Navigation Layer (modular build flags: -Dnav=recast|grid|none, -Dnav-flow=true|false, -Dnav-crowd=true|false)
  │     ├── 3D Navmesh (Recast/Detour isolated behind extern "C"): tiled bake, A* + funnel, off-mesh links, dynamic obstacles
  │     ├── 2D/RTS Grid & Flow Fields (pure C): weighted grid/quadtree A*, shared Dijkstra/BFS flow fields (10k+ units)
  │     └── Crowd / Local Avoidance (pure C): RVO / ORCA velocity obstacles, separation, formations, deterministic sort
  └── Game AI Layer (each feature individually opt-outable!)
        ├── Blackboard        (-Dai-blackboard=true|false)  typed key/value store (reflected via YPROPERTY_DESC)
        ├── Behavior Trees    (-Dai-bt=true|false)          compiled flat array, decorators, parallel, reactive aborts
        ├── Finite State Mach (-Dai-fsm=true|false)         compiled flat states, transitions, enter/tick/exit hooks
        └── Utility AI        (-Dai-utility=true|false)     response curves (linear/quad/exp/logistic), weighted scorers
```

## Constraints

- **Modular per-feature opt-out:** Every navigation and AI module compiles out cleanly via independent build flags (`-Dnav=none|grid|recast`, `-Dnav-flow`, `-Dnav-crowd`, `-Dai-blackboard`, `-Dai-bt`, `-Dai-fsm`, `-Dai-utility`) — games pay only for what they use, and `YPLATFORM_NONE` builds zero AI/nav code by default.
- **Pure C boundary:** Zero C++ headers or types leak outside `nav_recast/`.
- **Zero-global, deterministic & lockstep-safe:** Multiple `YNAV_WORLD` instances coexist (headless servers, RL/AI batch sims, multi-room games). Fixed-tick updates, deterministic entity/neighbor iteration order, seeded tie-breaking, and binary snapshot/restore support keep RTS lockstep and GGPO rollback bit-exact.
- **Zero steady-state per-frame heap allocations:** All open lists, corridor buffers, flow grids, ORCA scratch planes, and BT/FSM/Utility runtime states live in `YHEAP`, `POOL_ALLOCATOR`, and `scratch_arena`.
- **Parallel RTS scaling:** Flow field generation, RVO/ORCA steps, and batched BT/FSM/Utility ticks run across `job_system` over `YWORLD` Archetype ECS chunks.

## Core Design

### Dual Navigation: Recast/Detour (3D) + Pure-C Grid/Flow Fields (RTS)

| System | Best for | Key properties |
|---|---|---|
| **Recast / Detour (3D)** | FPS, RPG, action, VR, multi-floor interiors | Offline tiled baking (per-agent radius/height/slope), off-mesh links (jumps/ladders/doors), DetourTileCache dynamic obstacles, area costs |
| **Pure-C Grid A\* / JPS** | 2D games, roguelikes, tilemaps, simple RTS | Zero C++ deps, fast bitmask walkability, terrain weights, dynamic blocked tiles |
| **Pure-C Flow Fields** | 1,000–50,000+ RTS units moving to one goal | One integration + vector field per shared goal (O(grid cells), not O(units)) — LRU-cached in fixed memory |

### Deterministic Crowd & Local Avoidance (`RVO` / `ORCA`)

- Pure-C spatial hash grid (fixed cell arrays, zero per-frame allocs) + **ORCA** half-plane velocity solver.
- **Strict determinism:** neighbor lists sorted by canonical `ENTITY_HANDLE` / persistent ID before solving so x86_64/ARM64/WebAssembly match under RTS lockstep.
- Supports **group formations** (grid, wedge, line, ring slots) and separation forces alongside target velocities.

### Individually Opt-Outable Game AI Stack

Each module works standalone or combined, compiles flat from canonical `ytext` into cache-friendly arrays, and keeps mutable state in per-entity `YWORLD` components (so rollback/savegames serialize state trivially):

- **Blackboard (`-Dai-blackboard`):** Fixed-layout typed slots (`BOOL`/`I32`/`F32`/`VEC3`/`ENTITY_HANDLE`/`YNAME`) shared across BT, FSM, Utility, and C/Zig `game_lib`.
- **Behavior Trees (`-Dai-bt`):** Flat array (pre-order traversal, zero pointer chasing) with `Sequence`, `Selector`, `Parallel`, decorators (`Inverter`, `Cooldown`, `Repeat`, `Guard`), and reactive priority aborts.
- **Finite State Machine (`-Dai-fsm`):** Flat states + conditional transitions + `on_enter`/`on_tick`/`on_exit` hooks (can also be embedded as a leaf inside a BT or Utility action).
- **Utility AI (`-Dai-utility`):** Considerations mapped through response curves (linear, quadratic, sigmoid/logistic, inverse, step), multiplied/averaged with momentum hysteresis to prevent target/action flicker.

### Cook-Time Navmesh Baking & Memory Footprints

- `.import` / `.y_scene` navigation settings define agent profiles (`humanoid`, `large`, `crawler`) and walkable/obstacle layers.
- `zig build assets` ([roadmap-assets.md](roadmap-assets.md)) bakes tiled Recast/Detour navmeshes into `.ywmaa/cache/` and records exact bytes inside `ASSET_MEMORY_FOOTPRINT` / `LEVEL_MEMORY_MANIFEST` — zero slow navmesh baking at runtime on phones/Quest.

## Steps

Each step fits roughly one session.

### 1. `YNAV_WORLD` Seam, Pure-C Grid A\* & Build Flags
- **Scope:** Define the pure-C `YNAV_WORLD` API and independent build flags (`-Dnav=recast|grid|none`, `-Dnav-flow`, `-Dnav-crowd`, `-Dai-*`). Implement deterministic pure-C 2D weighted Grid A\* (binary heap from `ALLOCATOR`/`YHEAP`, canonical tie-breaking, corner-cutting control, dynamic cost updates) + debug-line path rendering.
- **Files:** `engine/src/nav/{ynav,ynav_grid}.{h,c}`, `build.zig`, tests in `test/src/nav/`.
- **Watch out:** Keep open/closed scratch buffers pre-allocated (generation-stamped closed array so resetting between queries is O(1), not `memset` of the whole grid).
- **Done when:** Grid A\* tests pass deterministically with zero allocations, dynamic obstacle changes re-route cleanly, and `-Dnav=none` links zero nav symbols.

### 2. Pure-C RTS Flow Fields (10k+ Unit Pathfinding)
- **Scope:** Add shared goal-based Dijkstra/BFS integration + vector flow fields over the navigation grid (LRU cache in fixed memory, portal/chunked hierarchical option for huge maps, `job_system` async generation, and smooth bilinear direction sampling).
- **Files:** `engine/src/nav/ynav_flow.{h,c}`, `test/nav/benchmark.c`.
- **Watch out:** Handle unreachable islands cleanly and keep tie-breaking deterministic across worker threads.
- **Done when:** Benchmark routes 10,000+ moving units toward shared goals well within frame budget with zero per-frame heap allocations and identical checksums across runs.

### 3. Recast / Detour 3D Navmesh Backend & Cook-Time Baking
- **Scope:** Vendor Recast/Detour (zlib) behind `extern "C"` inside `nav_recast/`, route allocations through `ymemory`/`YHEAP` (`MEMORY_TAG_AI`), expose tiled navmesh load/query (`nearest_point`, `find_path` + funnel straightening, `raycast`, off-mesh links, area costs, `DetourTileCache` dynamic obstacles), and add offline baking to `zig build assets` tracking bytes in `ASSET_MEMORY_FOOTPRINT`.
- **Files:** `nav_recast/`, `tools/asset_cooker/nav_cook.cpp`, `engine/src/nav/ynav_mesh.{h,c}`, tests.
- **Watch out:** Ensure `Y-up` meters convention matches `ASSET_DOC` and handle multi-agent radii cleanly.
- **Done when:** Sponza bakes into a tiled navmesh offline, agents path cleanly across rooms/stairs/links, dynamic obstacles carve tiles live, and `-Dnav=grid` compiles with zero Recast/Detour symbols.

### 4. Deterministic RVO / ORCA Crowd Avoidance & Formations
- **Scope:** Implement pure-C spatial hash + ORCA local velocity-obstacle avoidance, separation weights, arrival damping, formation slot generators (grid/wedge/line/ring), and `YWORLD` `NavAgent` / `NavObstacle` reflected components (`YPROPERTY_DESC`) integrating with `CharacterController` or direct movement.
- **Files:** `engine/src/nav/{ynav_crowd,nav_components}.{h,c}`, tests + crowd benchmark.
- **Watch out:** Sort neighbor candidates canonically by persistent ID before solving for lockstep determinism; prevent oscillation in tight doorways/corridors.
- **Done when:** 2,000+ agents cross paths in head-on and doorway tests smoothly with zero deadlocks, zero allocations, and bit-exact determinism.

### 5. Blackboard & Behavior Trees (`-Dai-blackboard`, `-Dai-bt`)
- **Scope:** Implement typed fixed-layout `YAI_BLACKBOARD` (reflected via `YPROPERTY_DESC`), compiled flat `YAI_BT` runtime (`Sequence`, `Selector`, `Parallel`, decorators, reactive aborts, C/Zig leaf action registry), canonical `ytext` `.y_bt` serialization, and snapshot/restore compatibility for rollback/savegames.
- **Files:** `engine/src/ai/{yai_blackboard,yai_bt}.{h,c}`, tests in `test/src/ai/`.
- **Watch out:** Enforce per-tick max node visit guard to catch misauthored infinite loops safely; ensure `-Dai-bt=false` removes BT cleanly while leaving Blackboard usable.
- **Done when:** Multi-branch reactive BT tests pass with zero allocations, clean save/restore mid-action, and exact `.y_bt` round-trip.

### 6. Finite State Machine & Utility AI (`-Dai-fsm`, `-Dai-utility`)
- **Scope:** Implement compiled flat `YAI_FSM` (states, priority transitions, enter/tick/exit hooks, `.y_fsm` `ytext`) and `YAI_UTILITY` (response curves, considerations, weighted scoring, inertia/hysteresis bonus, `.y_utility` `ytext`) — both independently opt-outable and able to read/write `YAI_BLACKBOARD` or plug into `YWORLD`.
- **Files:** `engine/src/ai/{yai_fsm,yai_utility}.{h,c}`, tests in `test/src/ai/`.
- **Watch out:** Guard Utility curve math against division-by-zero and NaN/Inf; keep both modules completely independent so games can enable any subset.
- **Done when:** Unit tests verify FSM transitions/hooks, Utility curve scoring/hysteresis, and matrix builds covering opt-out flag combinations (`-Dai-bt=false`, `-Dai-fsm=false`, `-Dai-utility=false`, all off).

### 7. Perception Basics & Editor AI Graph Panels (`ui_graph.c`)
- **Scope:** Add lightweight sight/hearing/proximity perception helpers (reusing `YPHYSICS_WORLD` raycasts and spatial hash) plus Editor panels on existing `ui_graph.c` for authoring `.y_bt`, `.y_fsm`, and `.y_utility` graphs with live active-node highlighting, Blackboard inspection, and `yundo` support. Add navmesh bake settings + overlay toggle to the Viewport.
- **Files:** `engine/src/ai/yai_perception.{h,c}`, `editor_lib/src/{panel_ai_graph,panel_nav}.{h,c}`.
- **Done when:** Users can bake/visualize a navmesh, drop agents onto it, author a BT/FSM/Utility graph visually, watch active nodes light up live, and save clean canonical `ytext` files.

## Later / Backlog (Post-v1)

- **Multi-level / dynamic streaming navmesh tiles:** seamlessly load/unload navmesh tiles alongside streamed level zones ([roadmap-assets.md](roadmap-assets.md)).
- **Hierarchical HPA\* / sector flow fields:** ultra-large RTS/open-world maps (4096×4096+ cells).
- **Neural / RL policy controller slot:** plug trained policies (from future AI Training & Inference subsystem) into the same `NavAgent` / action interface as BT/FSM/Utility.
- **Smart objects & cover systems:** tagged interaction/cover points baked beside navmeshes.

## Decisions

- **Recast/Detour (3D) + custom pure-C Grid/Flow/ORCA (RTS)** (owner, 2026-12-25): pure-C `YNAV_WORLD` seam with `-Dnav=recast|grid|none` plus independent `-Dnav-flow` and `-Dnav-crowd` flags.
- **Full Game AI suite with per-feature opt-out** (owner, 2026-12-25): Blackboard, Behavior Trees, FSM, and Utility AI all in v1, each independently disabled via `-Dai-*=false`.
- **Deterministic lockstep & cook-time baking in v1** (owner, 2026-12-25): fixed-tick canonical sorting, snapshot/restore support, and offline Recast baking into `.ywmaa/cache/` tracked in `ASSET_MEMORY_FOOTPRINT`.
