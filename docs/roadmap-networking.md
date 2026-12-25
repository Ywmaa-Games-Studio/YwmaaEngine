# Networking Roadmap

How YwmaaEngine handles networking across games, apps, VR, browsers, and headless servers — from low-level sockets, HTTPS, WebSockets, and WebRTC up to **state replication**, **GGPO-style rollback**, **deterministic lockstep (RTS/sims)**, **P2P**, and **dedicated headless servers** over `YWORLD`.

**After each finished step:** update this file (remove the finished step, record results in `docs/networking-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

A 3-layer stack where higher layers never care whether bytes move over native UDP, browser WebRTC DataChannels, WebSockets, or an in-memory simulator:

```text
Layer 3 — Multiplayer Sync Modes (over YWORLD + YPROPERTY_DESC + INPUT_ACTION)
  ├── State Replication (FPS, action, co-op, VR, MMO)
  │     recipe spawning (ASSET_ID), YPROP_NETWORK delta bitstreams, interest management,
  │     RPCs, client-side prediction + reconciliation, interpolation, lag compensation
  ├── Rollback Netcode (GGPO-style: fighting / tight action, P2P or relayed)
  │     redundant INPUT_ACTION frames + fast YWORLD chunk snapshot/restore ring + desync hashes
  ├── Deterministic Lockstep (RTS & 10k–100k+ unit sims, P2P or server-relayed)
  │     turn-based player command sync + desync checksums + compressed late-join YWORLD snapshot
  └── Headless Dedicated Server (attach_gpu = false, -Dui=none, multi-world capable)
        ▼
Layer 2 — ynet Connection, Security & Channels (zero steady-state allocs)
  handshake + anti-spoof cookies · ChaCha20-Poly1305 AEAD + replay window
  channels: Unreliable · Unreliable-Sequenced · Reliable-Ordered · Reliable-Unordered
  MTU fragmentation · RTT/jitter estimation · congestion control · topology-agnostic
        ▼
Layer 1 — Abstract NET_TRANSPORT vtable & App Protocols
  ├── net_transport_udp     (native POSIX / Winsock, dual-stack IPv4/IPv6)
  ├── net_transport_webrtc  (browser DataChannels JS bridge; optional -Dwebrtc=true native plugin)
  ├── net_transport_ws      (WebSocket fallback for firewalls, lobbies, turn-based)
  ├── net_transport_sim     (deterministic in-memory NetSim: latency/jitter/loss/reorder/caps)
  └── App protocols: net_tls (proven crypto/TLS), async net_http (HTTPS/REST), net_ws
```

## Constraints

- **Lean custom C + proven crypto:** Our own small C reliable-UDP, bitstream, and `YWORLD` replication layers keep zero steady-state allocations and tight engine integration. **Never roll custom cryptography:** use proven libraries (`mbedTLS` / libsodium-style primitives or OS TLS) strictly for TLS, key exchange, and AEAD.
- **Zero steady-state per-tick allocations:** Packet pools, reassembly buffers, snapshot rings, and bitstreams come from `YHEAP`, `POOL_ALLOCATOR`, and `scratch_arena`.
- **Cross-play across platforms:** Desktop, Android, Quest, and Web clients connect to the same server or P2P session through `NET_TRANSPORT`.
- **Deterministic CI testing:** Every netcode feature is tested offline and deterministically through `net_transport_sim` inside `zig build test` (no real sockets or flaky sleeps).
- **Clean opt-out:** `-Dnet=false` (automatic on `YPLATFORM_NONE`) compiles networking out completely for offline/MCU builds.

## What's already in place

- **[input_action.h](../engine/src/input/input_action.h) & [input_record.h](../engine/src/input/input_record.h):** Plain-data per-tick action snapshots and tick-by-tick recording/replay — directly reusable for prediction, rollback, and lockstep inputs.
- **[render_scene.h](../engine/src/renderer/render_scene.h):** `render_scene_create(attach_gpu = false)` headless mode and opaque generational handles.
- **Planned [roadmap-scenes.md](roadmap-scenes.md):** Zero-global instantiable `YWORLD` (Archetype ECS whose contiguous chunks make rollback and late-join snapshots fast), `YPROPERTY_DESC` (`YPROP_NETWORK` flag), and `ASSET_ID` recipe references ([roadmap-assets.md](roadmap-assets.md)).
- **Memory layer ([roadmap-memory.md](roadmap-memory.md)):** `YHEAP`, `POOL_ALLOCATOR`, `LINEAR_ALLOCATOR`, `scratch_arena`, and `YMEMORY_DEBUG`.

## Core Design

### `NET_TRANSPORT` vtable & `net_transport_sim`

Every packet backend implements one small packet-oriented vtable (`poll`, `send`, `recv`, `peer_state`, `disconnect`, `shutdown`) with zero backend leaks into Layer 2 or Layer 3:

- **`net_transport_udp`:** non-blocking dual-stack IPv4/IPv6 sockets (POSIX + Winsock).
- **`net_transport_webrtc`:** unreliable/ordered DataChannels for browser UDP-like cross-play and P2P NAT traversal (JS bridge on Web; optional `-Dwebrtc=true` `libdatachannel` plugin on native/servers).
- **`net_transport_ws`:** WebSocket framing over TCP/TLS as a fallback for strict corporate/campus firewalls, lobbies, and turn-based games.
- **`net_transport_sim`:** in-memory deterministic simulator configuring per-link latency, jitter, packet loss, bursts, reordering, duplication, and bandwidth caps — runs thousands of simulated ticks in milliseconds inside unit tests.

### Bitstream & Quantization (`ybitstream.{h,c}`)

- Bit-level read/write with bounds checks and zero UB on unaligned data.
- Varints / zig-zag integers, bounded float quantization (`min`, `max`, `bits`), smallest-three quaternion packing (29–32 bits), unit-vector octahedral packing, and baseline-delta encoding (1-bit dirty mask per `YPROP_NETWORK` field).

### Sync Modes (choose per game — mix where needed)

| Mode | Best for | What crosses the wire | Requirements |
|---|---|---|---|
| **State Replication** | FPS, action, co-op, VR, MMO | `YPROP_NETWORK` delta snapshots + recipe spawns + RPCs | Server-authoritative; works with non-deterministic physics and large worlds |
| **Rollback (GGPO-style)** | Fighting games, 2–8p fast action (P2P or relayed) | Redundant recent `INPUT_ACTION` frames per tick | Deterministic `YWORLD` tick + fast chunk snapshot/restore ring |
| **Deterministic Lockstep** | RTS, tower defense, 10k–100k+ unit sims | Player commands per turn (constant bandwidth regardless of unit count) | Strict determinism (fixed step, seeded PRNG, iteration order, math rules) + desync hashes |

### Determinism Rules (for Rollback & Lockstep)

- Fixed-timestep simulation tick (`delta` never varies inside a sim tick).
- Explicit per-`YWORLD` seeded PRNG (no global `rand()`).
- Deterministic entity IDs and archetype/chunk iteration order.
- Strict floating-point flags / fixed-point math options for cross-CPU parity (x86_64 vs. ARM64 vs. WebAssembly).
- Periodic world-state checksums: on mismatch, automatically dump the first diverging tick, archetype, and component hash for rapid debugging.

### Topology & NAT Traversal

- **Dedicated Server:** headless `YWORLD` (`attach_gpu = false`, `-Dui=none`), multi-world capable (many match rooms per process).
- **Listen Server:** host runs server `YWORLD` + local client in one process.
- **P2P Mesh / Relay:** direct peer connections (WebRTC ICE/STUN + UDP hole-punching, TURN/relay fallback for symmetric NATs) with optional host migration.
- **Signaling:** lightweight JSON/text offer/answer exchange over `net_http` or `net_ws` (kept decoupled from any specific matchmaking vendor).

## Steps

Each step fits roughly one session.

### 1. Platform Sockets, `NET_TRANSPORT`, `net_transport_sim`, & `ybitstream`
- **Scope:** Add non-blocking dual-stack IPv4/IPv6 socket wrapper (`net_socket` on Linux/macOS/Android/Windows), the `NET_TRANSPORT` vtable, deterministic `net_transport_sim`, and `ybitstream.{h,c}` (bit read/write, varints, float/quat quantization). Add `-Dnet=false` / `YPLATFORM_NONE` stubbing.
- **Files:** `engine/src/net/{net_socket,net_transport,net_transport_sim,ybitstream}.{h,c}`, platform socket glue, tests in `test/src/net/`.
- **Watch out:** Keep `ybitstream` endian-safe (always wire little-endian) and overflow-safe on malformed packets (never trust packet lengths).
- **Done when:** Unit tests verify UDP loopback, quantized float/quat error bounds, malformed-packet rejection, and deterministic `net_transport_sim` loss/jitter/reorder/bandwidth profiles.

### 2. `ynet` Reliable-UDP Transport & AEAD Encryption
- **Scope:** Implement connection lifecycle (stateless cookie handshake to resist spoofing, connect/timeout/disconnect), ChaCha20-Poly1305 AEAD packet encryption + 64-bit replay window (using proven crypto library, not hand-rolled), 4 channel modes (Unreliable, Unreliable-Sequenced, Reliable-Ordered, Reliable-Unordered), MTU fragmentation/reassembly, RTT/jitter tracking, and simple congestion pacing. Pool-allocated with zero steady-state heap allocs.
- **Files:** `engine/src/net/{ynet,ynet_channels,ynet_crypto}.{h,c}`, tests in `test/src/net/`.
- **Watch out:** Encrypt after framing headers minimal enough for routing; bound reassembly memory per peer so malicious senders cannot OOM a server.
- **Done when:** Automated `net_transport_sim` tests pass at 15% packet loss, 80 ms jitter, and packet reordering for all 4 channel modes with zero leaks (`YMEMORY_DEBUG=1`), zero steady-state allocs, and tampered packets dropped cleanly.

### 3. App Protocols: TLS (`net_tls`), Async HTTP/HTTPS (`net_http`), & WebSocket (`net_ws`)
- **Scope:** Integrate proven TLS (e.g., `mbedTLS` or OS TLS behind `net_tls`), async non-blocking HTTP/1.1 + HTTPS client (`net_http`, running on `job_system` on native and `fetch` on Web), and WebSocket client/server framing (`net_ws`, native + browser `WebSocket` bridge on Web), plus `net_transport_ws` wrapping `net_ws` into `NET_TRANSPORT`.
- **Files:** `engine/src/net/{net_tls,net_http,net_ws,net_transport_ws}.{h,c}`, web JS bridge, tests in `test/src/net/`.
- **Watch out:** Never block the main/render thread on DNS, TLS handshakes, or HTTP bodies; verify certificates by default on HTTPS.
- **Done when:** Native and Web builds complete async HTTPS requests and WebSocket echo/framing tests cleanly, and `net_transport_ws` runs `ynet` tests over localhost WS.

### 4. WebRTC DataChannel Transport (`net_transport_webrtc`)
- **Scope:** Add browser `RTCPeerConnection` + DataChannel JS bridge for Web builds and an optional `-Dwebrtc=true` native plugin (`libdatachannel`) for desktop/Android/server cross-play and NAT traversal (ICE/STUN/TURN), plus a minimal signaling message helper over `net_ws`.
- **Files:** `engine/src/net/net_transport_webrtc.{h,c}`, `web/net_webrtc.js`, optional native plugin, `build.zig`.
- **Watch out:** Keep `libdatachannel` strictly behind `-Dwebrtc=true` so default native builds stay fast and dependency-light.
- **Done when:** A Web client and a native Linux host exchange unreliable and reliable `ynet` packets over WebRTC DataChannels.

### 5. Headless Dedicated Server & `YWORLD` State Replication
- **Scope:** Build a headless server sample/target (`attach_gpu = false`, `-Dui=none`) running `YWORLD`. Implement recipe-based entity spawning (`ASSET_ID` + initial `YPROP_NETWORK` state), delta bitstream snapshots against each client's last acked baseline, generational network entity IDs (`NET_ID`), and typed Reliable/Unreliable RPCs.
- **Files:** `engine/src/net/{net_replication,net_rpc}.{h,c}`, `test/src/net/`, headless server sample.
- **Watch out:** Reject stale RPCs/updates for destroyed `NET_ID`s; enforce server-side ownership and rate limits on client-to-server RPCs.
- **Done when:** Two clients connect to a headless server, spawn/despawn entities, replicate `YPROP_NETWORK` deltas over 10% simulated loss with bandwidth measured, and match world state identically after loss stops.

### 6. Interest Management, Prediction, Reconciliation, Interpolation & Lag Compensation
- **Scope:** Add spatial/relevance interest filtering (per-client dirty sets and update priorities/frequencies), client-side prediction using `INPUT_ACTION` history + server reconciliation (replay unacked inputs on correction), entity snapshot interpolation for remote actors, and optional server-side rewind buffers for hit-check lag compensation.
- **Files:** `engine/src/net/{net_interest,net_prediction,net_lag_comp}.{h,c}`, tests in `test/src/net/`.
- **Watch out:** Smooth small prediction corrections (exponential blend) so minor jitter never snaps the camera; keep rewind history ring-buffered in fixed memory.
- **Done when:** Under 120 ms RTT + 5% loss in `net_transport_sim`, a moving client stays responsive with zero jitter snaps, remote entities interpolate smoothly, and server reconciliation converges cleanly.

### 7. Deterministic Rollback Netcode (GGPO-Style)
- **Scope:** Add a rollback session runner built on `YWORLD`'s contiguous Archetype chunk snapshot/restore ring, redundant `INPUT_ACTION` frame packets (sending last N frames to hide single-packet loss), configurable input delay + max rollback frames, and periodic world-state desync checksums (pinpointing first diverging tick/component).
- **Files:** `engine/src/net/net_rollback.{h,c}`, rollback test harness in `test/src/net/`.
- **Watch out:** Separate simulation ticks (strictly deterministic, no audio/VFX side effects during resimulation) from presentation events emitted only on confirmed ticks.
- **Done when:** A 2-peer deterministic test game runs over 100 ms RTT + 5% loss in `net_transport_sim` with zero desyncs, measured snapshot/restore time well below a 1 ms frame budget, and forced desyncs caught with exact tick/component diagnostics.

### 8. Deterministic Lockstep (RTS / Sim), P2P Mesh & Late-Join Snapshots
- **Scope:** Add turn-based command lockstep (player command queues, adaptive turn rate, desync checksums), P2P full-mesh + relay routing wrapper (with optional host migration hook), and compressed chunked `YWORLD` snapshot transfer for late-join/reconnect. Benchmark bandwidth & CPU on a large-unit RTS simulation (e.g., 10k+ units).
- **Files:** `engine/src/net/{net_lockstep,net_p2p,net_snapshot_transfer}.{h,c}`, benchmark in `test/net/benchmark.c`.
- **Watch out:** Handle slow peers cleanly (bounded stall timeout + kick/pause callback) and split large late-join snapshots across reliable chunks without blowing per-tick budgets.
- **Done when:** 4 simulated peers run a 10k-unit RTS command stream over `net_transport_sim` with tiny constant bandwidth, identical end-of-match checksums, and a 5th peer late-joins mid-match cleanly.

## Later / Backlog

- **Voice chat:** Opus encoding/decoding feeding the future 3D spatial Audio system (important for VR and co-op).
- **Relay & matchmaking reference server:** minimal standalone service for NAT relay, room codes, and WebRTC signaling.
- **Security & anti-cheat hardening:** server-side movement/input validation, DDoS rate limiting, and signed builds/manifests.
- **Consumer-app networking:** HTTP/2, streaming downloads, encrypted local storage, and push notification hooks.
- **Server meshing / zone handoff:** seamless entity migration between server processes for very large persistent worlds.

## Decisions

- **Full 3-layer stack** (owner, 2026-12-25): platform sockets + HTTP/WebSocket/TLS + reliable-UDP/WebRTC transport (`ynet`) + `YWORLD` multiplayer sync modes & headless servers.
- **Own lean C transport + proven crypto** (owner, 2026-12-25): zero steady-state allocs and deterministic `net_transport_sim` testing; proven third-party/OS crypto (`mbedTLS` / ChaCha20-Poly1305) — never custom crypto.
- **Wide sync-mode coverage** (owner, 2026-12-25): server-authoritative state replication + prediction/reconciliation as primary model, **plus** GGPO-style rollback (fighting/action), deterministic lockstep (RTS/sims), P2P mesh/relay, and headless dedicated servers.
- **Cross-play `NET_TRANSPORT` vtable** (owner, 2026-12-25): native UDP, WebRTC DataChannels (browser JS bridge + optional `-Dwebrtc=true` native plugin), WebSocket fallback, and deterministic `net_transport_sim` behind one API.
