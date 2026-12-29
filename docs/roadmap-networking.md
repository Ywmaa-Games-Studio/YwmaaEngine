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
  ├── Relay Clock (deterministic games online: a relay closes the ticks, no player is the host)
  │     prediction + rollback against closed ticks, late input is left out, nobody waits
  ├── Host Migration (where a player is the host) · Check Results by Replay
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
- **[roadmap-scenes.md](roadmap-scenes.md) (done, [scenes-history.md](scenes-history.md)) & [roadmap-assets.md](roadmap-assets.md) (Steps 1–5 done, [assets-history.md](assets-history.md)):** Zero-global instantiable `YWORLD` (Archetype ECS whose contiguous chunks make rollback and late-join snapshots fast), `YPROPERTY_DESC` (`YPROP_NETWORK` flag), and `ASSET_ID` recipe references.
- **Memory layer ([roadmap-memory.md](roadmap-memory.md)):** `YHEAP`, `POOL_ALLOCATOR`, `LINEAR_ALLOCATOR`, `scratch_arena`, and `YMEMORY_DEBUG`.
- **Layer 1 foundation (Step 1, [networking-history.md](networking-history.md)):** `-Dnet=true|false` opt-out (`YNET_DISABLED`, automatic on `YPLATFORM_NONE`), `MEMORY_TAG_NET`, Android `INTERNET` permissions, non-blocking dual-stack IPv4/IPv6 UDP sockets + pure-C `NET_ADDRESS` (`engine/src/net/net_socket.{h,c}`), `NET_TRANSPORT` vtable (`net_transport.{h,c}`), zero-alloc `net_transport_udp.{h,c}`, deterministic `SplitMix64` `net_transport_sim.{h,c}`, and endian-safe/overflow-safe `ybitstream.{h,c}` (varints, zig-zag, float/vec3 quantization, smallest-three quaternion, octahedral unit vec3). Verified via `zig build test-net` (5 variants + ELF symbol check), `test-tsan`, `test`, and Windows/Android/Quest/Web builds.
- **Layer 2 `ynet` transport & AEAD crypto (Step 2, [networking-history.md](networking-history.md)):** Vendored audited C99 **Monocypher 4.0.2** (`engine/src/net/vendor/monocypher.{h,c}`, `-fvisibility=hidden`, excluded under `-Dnet=false` / `YPLATFORM_NONE`); `ynet_crypto.{h,c}` (X25519 key exchange rejecting low-order points, directional BLAKE2b KDF with optional PSK, IETF RFC 8439 ChaCha20-Poly1305 AEAD, 64-bit sliding anti-replay window, rotating stateless BLAKE2b cookies, per-platform CSPRNG + injectable test entropy hook); `ynet_channels.{h,c}` (4 channel modes, MTU fragmentation/reassembly with strict per-peer byte/slot caps & timeouts, RFC 6298 EWMA SRTT/RTTVAR/RTO, deficit token-bucket AIMD congestion pacing, zero steady-state allocations via pre-warmed `POOL_ALLOCATOR`); and `ynet.{h,c}` (topology-agnostic over `NET_TRANSPORT`, stateless anti-spoof cookie handshake, `DISCONNECTED`/`CONNECTING`/`CONNECTED`/`DISCONNECTING` lifecycle, keepalives, timeouts, graceful disconnect, reconnect, generational `YNET_PEER_HANDLE`, contiguous wrap-around `rx_ring`). Verified via `zig build test-net` (5 variants + extended ELF symbol check), `test-tsan`, `test` (**769 passed**), and Windows/Android/Quest/Web/memory-library builds.
- **App protocols: `net_tls`, async `net_http`, `net_ws`, & `net_transport_ws` (Step 3, [networking-history.md](networking-history.md)):** Vendored minimal **mbedTLS 3.6.8 LTS** (`engine/thirdparty/mbedtls/`, `-fvisibility=hidden`, excluded under `-Dnet=false` / `YPLATFORM_NONE` and Web); non-blocking TCP sockets + `net_resolve_host` (`engine/src/net/net_socket.{h,c}`); pure-C `net_tls.{h,c}` (allocations via `MEMORY_TAG_NET`, `YMUTEX` threading alt, `ynet_crypto_random_bytes` entropy hook, strict CA + SNI verification on by default, OS system roots, custom CA PEM/file, SHA-256 leaf pin, SHA-1/SHA-256/Base64 helpers); async `net_http.{h,c}` + `web/net_http.js` (URL parser, serializer with CRLF rejection, incremental `Content-Length`/chunked parser with size caps, `job_system` Background/I/O pool with cooperative non-blocking fallback under `-DYMEMORY_NO_THREADS`, Fetch API bridge with `AbortController`/streaming cap); RFC 6455 `net_ws.{h,c}` + `web/net_ws.js` (framing, masking, accept key, fragmentation, ping/pong, close, native `ws://` & `wss://` client/server); and `net_transport_ws.{h,c}` (`NET_TRANSPORT` vtable running `ynet` unmodified over WebSockets). Verified via `zig build test-net` (5 variants + extended ELF symbol check), `test-tsan`, `test` (**778 passed**), and Windows/Android/Quest/Web (`+ -Dnet=false`)/memory-library builds.
- **WebRTC DataChannel transport, browser JS bridge, optional `-Dwebrtc=true` plugin & signaling helper (Step 4, [networking-history.md](networking-history.md)):** Pure-C `NET_WEBRTC_PLUGIN` boundary (`engine/src/net/net_webrtc_plugin.h`); `net_transport_webrtc.{h,c}` implementing `NET_TRANSPORT` with generational `NET_PEER_ID` handles, pre-allocated RX ring, bounded signaling event queue, thread-safe mutex + deadlock-free teardown, unreliable/unordered (UDP-like) & reliable channel configs, strict pure-C ICE/STUN/TURN validation, and zero backend leaks (`ynet` runs unmodified on top of it); browser `RTCPeerConnection` + `RTCDataChannel` bridge (`web/net_webrtc.js`, `SharedArrayBuffer`-safe `HEAPU8.slice()`, wired via `--pre-js` only when `-Dnet=true`); optional `-Dwebrtc=true` (default `false`) native plugin (`net_webrtc/`, vendored minimal `libdatachannel v0.25.0` + `libjuice` + `usrsctp` + `plog`, reusing `engine/thirdparty/mbedtls/library/*.c` with a DTLS config overlay, `-fvisibility=hidden` exporting only `net_webrtc_create`); and vendor-agnostic JSON signaling helper + `net_ws` client + in-process localhost relay (`engine/src/net/net_webrtc_signal.{h,c}`). Verified via `zig build test-net` (5 variants + ELF symbol checks for `-Dnet=false` and `-Dwebrtc=false`), `test-net -Dwebrtc=true` (real localhost `libdatachannel` + relay + `ynet`), `test-unit -Dwebrtc=true`, `test-tsan`, Windows (`+ -Dui=none`, `+ -Dwebrtc=true`), Android/Quest, Web (`+ -Dnet=false`), and `memory-library`.
- **Headless Dedicated Server & `YWORLD` State Replication (Step 5, [networking-history.md](networking-history.md)):** Zero-global `net_replication.{h,c}` with generational `NET_ID` (`index` + `generation`) ↔ `ENTITY_HANDLE` mapping per `YWORLD`, `ASSET_ID` recipe spawning/despawning over reliable channels, `yreflect` ↔ `ybitstream` codec filtering by `YPROP_NETWORK` (including `ENTITY_HANDLE` ↔ `NET_ID` translation and schema name-hash mapping across differing registration orders), baseline-delta snapshots with 1-bit dirty masks, canonicalized quantization round-tripping (bounded float/vec3, smallest-three quaternion, octahedral unit vec3), idle-entity dirty-tick tracking (0 bytes/tick when idle), MTU-budgeted round-robin deferral, and self-healing unacked probes. Zero-global `net_rpc.{h,c}` for typed (`YSTRUCT_DESC`) and raw S2C/C2S RPCs across `RELIABLE_ORDERED`, `RELIABLE_UNORDERED`, and `UNRELIABLE` channels with stale `NET_ID` rejection, fail-closed server-side ownership enforcement (`NET_RPC_AUTH_OWNER_ONLY` default), global + per-RPC token-bucket client rate limiting with automatic peer-slot reuse reset, and strict wire validation. Portable headless dedicated server sample (`samples/headless_server/main.c`, `zig build headless-server -Dui=none`, `attach_gpu = false`, multi-world rooms, UDP loopback `--self-test`). Clean `YNET_DISABLED` stubs and extended ELF symbol checks (`+net_repl_is_available`, `+net_rpc_is_available`).
- **Interest Management, Prediction, Reconciliation, Interpolation & Lag Compensation (Step 6, [networking-history.md](networking-history.md)):** Zero-global per-world spatial/relevance interest management (`engine/src/net/net_interest.{h,c}`) integrated backward-compatibly with `net_replication` (spatial hash grid, hysteresis enter/exit radii, `ALWAYS`/`OWNER_ONLY`/`NEVER`/custom relevance overrides, per-client `SPAWN`/`DESPAWN`/clean re-entry baseline reset, priority + update-frequency accumulator sorting under MTU budgets); client-side prediction & reconciliation (`engine/src/net/net_prediction.{h,c}`, wire tags `0x30`/`0x31`) with redundant compact `INPUT_ACTION_SNAPSHOT` bundles, server token-bucket/bounds/tick-window validation, deterministic replay of unacked inputs, exponential visual error smoothing with teleport hard-snap threshold, and fixed-capacity remote entity snapshot interpolation (`NET_INTERP_CONTEXT`, `slerp`, adaptive jitter delay, bounded extrapolation clamping); server-side lag compensation (`engine/src/net/net_lag_comp.{h,c}`) with fixed-memory rewind ring buffer (clamped to `[0, 0.500 s]` anti-cheat cap), `ynet` SRTT + client interpolation delay rewind helper, raycast & sphere/capsule/AABB overlaps against Sphere/AABB/rotated-Capsule bounds, stale/destroyed `NET_ID` exclusion, and zero-alloc scoped `YWORLD` rewind/restore. Clean `YNET_DISABLED` stubs and extended ELF symbol checks (`+net_interest_is_available`, `+net_pred_is_available`, `+net_lag_comp_is_available`).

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
- **Relay Clock:** the default for deterministic games online. A small relay without game code decides which inputs belong to which tick. No player is the host, so no host migration is needed (step 10).
- **P2P Mesh / Relay:** direct peer connections (WebRTC ICE/STUN + UDP hole-punching, TURN/relay fallback for symmetric NATs).
- **Host migration:** for listen servers and P2P, where the relay clock doesn't fit (step 11).
- **Signaling:** lightweight JSON/text offer/answer exchange over `net_http` or `net_ws` (kept decoupled from any specific matchmaking vendor).

## Steps

Each step fits roughly one session. Steps 1–6 are complete (see [networking-history.md](networking-history.md)).

### 7. Repeatable Worlds: Snapshots, the Same Result Everywhere, & a Check That Finds Mistakes
Steps 8 to 12 need it, but it needs none of the steps before it, so it can come first. [Time travel in the editor](roadmap-editor.md#18-time-travel-and-recordings) uses it without any network.
- **Now:** `YWORLD` has no snapshots and doesn't know which chunks were written. `ysin`, `ycos` and others call the system's math library, which may give other bits on other platforms. `yrandom` is one global `rand()`, seeded from the clock.
- **Scope:**
  - **Snapshots of a `YWORLD`** in a ring of fixed size, with copy-on-write: chunks that nothing wrote to are shared between ticks, and only changed ones are copied. State outside the chunks joins through save and restore functions: physics ([physics step 7](physics-history.md) is **done**: `-Dphysics-deterministic=true`, binary snapshot/restore/hash, `YPHYS_SNAPSHOT_RING`), animation, navigation and scripts.
  - **A hash of the world** for each tick, by component, so that a difference can be narrowed down.
  - **Math and random numbers for simulations:** functions with the same bits on x86_64, ARM64 and WebAssembly, a random generator in each `YWORLD` that is part of its snapshot, and fixed rules for joining a multiplication and an addition (`-ffp-contract`).
  - **Run each tick twice:** a switch for one PC, without a network. It goes back after each tick, runs it again and names the tick, entity, component and property that came out differently. Also with another number of threads.
  - **Forbidden calls:** in Debug, asking the clock or `yrandom` during a simulation tick is an error that says what to use instead.
- **Files:** `engine/src/scene/yworld_snapshot.{h,c}`, `yecs.{h,c}`, `engine/src/math/ysim_math.{h,c}`, `build.zig`, tests in `test/src/scene/` and `zig build test-determinism`.
- **Watch out:** every way to write a component has to mark its chunk, also raw pointers from queries, or old snapshots change silently: check this in Debug with the hashes. Pointers and GPU handles in components can't be restored as bytes. The forbidden calls only cover the engine's functions; C code can still call the system directly, while WASM and YScript can be kept from it completely.
- **Done when:** a scene with physics is restored and run again with the same bits, the same input gives the same hashes on x86_64, ARM64 and WebAssembly, a mistake made on purpose is reported with its property, and time and memory of a snapshot are measured for 10k entities where 1%, 10% and 100% change.

### 8. Deterministic Rollback Netcode (GGPO-Style)
- **Scope:** Add a rollback session runner built on the snapshot ring of step 7, redundant `INPUT_ACTION` frame packets (sending last N frames to hide single-packet loss), configurable input delay + max rollback frames, and periodic world-state desync checksums (pinpointing first diverging tick/component).
- **Files:** `engine/src/net/net_rollback.{h,c}`, rollback test harness in `test/src/net/`.
- **Watch out:** Keep simulation ticks (strictly deterministic) apart from sounds and effects. Each effect chooses when it shows: **predicted**, at once and only once however often the tick runs again (a gunshot), or **confirmed**, when nothing can undo it ("You win"). A predicted effect whose tick is undone can be stopped or faded.
- **Done when:** A 2-peer deterministic test game runs over 100 ms RTT + 5% loss in `net_transport_sim` with zero desyncs, measured snapshot/restore time well below a 1 ms frame budget, and forced desyncs caught with exact tick/component diagnostics. A predicted sound plays at once and once, a confirmed one never plays for something that is undone.

### 9. Deterministic Lockstep (RTS / Sim), P2P Mesh & Late-Join Snapshots
- **Scope:** Add turn-based command lockstep (player command queues, adaptive turn rate, desync checksums), P2P full-mesh + relay routing wrapper (host migration is step 11), and compressed chunked `YWORLD` snapshot transfer for late-join/reconnect. Benchmark bandwidth & CPU on a large-unit RTS simulation (e.g., 10k+ units).
- **Files:** `engine/src/net/{net_lockstep,net_p2p,net_snapshot_transfer}.{h,c}`, benchmark in `test/net/benchmark.c`.
- **Watch out:** Handle slow peers cleanly (bounded stall timeout + kick/pause callback) and split large late-join snapshots across reliable chunks without blowing per-tick budgets.
- **Done when:** 4 simulated peers run a 10k-unit RTS command stream over `net_transport_sim` with tiny constant bandwidth, identical end-of-match checksums, and a 5th peer late-joins mid-match cleanly.

### 10. Relay as the Clock: Matches Without a Host
The default for deterministic games online. No player is the host, so anyone can leave and nothing has to be migrated.
- **Scope:**
  - **A small relay program** that anyone can run themselves. It has no game code: it collects the inputs, closes each tick on time with one set for everybody, and sends it out. A closed tick never changes. An input that comes too late is left out, so a slow player corrects only their own screen and holds up nobody.
  - **Clients** predict and roll back as in step 8, against the relay's ticks. A setting shows only closed ticks instead, with more delay but without guesses.
  - **Commands** for what isn't held input, such as buying in a menu, are put into a tick by the relay too.
  - **Joining late and coming back:** a player's snapshot (step 9) that matches the hash of the others, then the closed ticks since. A seat is kept for a while after a lost connection.
  - **Hashes** of the clients are compared by the relay. Who differs gets the world of the others again.
  - Rooms with codes, and limits for players, ticks per second and input size.
- **Files:** `engine/src/net/net_relay_clock.{h,c}`, a relay program, tests in `test/src/net/`.
- **Watch out:** every player has the whole match in memory, so nothing can be hidden from a changed game. With two players a difference in hashes doesn't say who is wrong. Everyone needs the same build: compare it when joining. Delay depends on the distance to the relay.
- **Done when:** in `net_transport_sim`, 8 players with one bad connection play on without waiting, the one who opened the room leaves, another joins late, and all hashes agree at the end. The relay's bandwidth and CPU per room are measured.

### 11. Host Migration: When a Player Is the Host
For all that step 10 can't do: state replication, games that aren't deterministic, and play on a local network without a relay.

| Session | When the host leaves |
|---|---|
| Relay clock (step 10) | There is no host, nothing happens |
| Deterministic, one player keeps the clock or P2P | Another player takes over the clock. All have the world already |
| State replication, a player is the host | The standby takes over from its copy of the world |
| Hidden information or very large worlds | Use a dedicated server. Migration is off, unless the game allows the standby to know everything |

- **Scope:**
  - **A standby**, chosen in advance by connection and speed. For state replication it also gets what clients normally don't have: fields without `YPROP_NETWORK`, objects outside its area, timers, random state and the next `NET_ID`. First a full snapshot, then changes a few times per second, with a limit for bandwidth.
  - **Handing over:** at once if the host leaves on purpose or its app is paused (a phone call, a headset taken off), and after a silence that can be set if it is lost. All continue from the last state that the standby has, keep their player numbers and objects, and get an event to show a message.
  - **The old host** can come back as a normal player.
  - **If the relay of step 10 is lost** and players can reach each other, one of them takes over the clock in the same way.
- **Files:** `engine/src/net/net_migration.{h,c}`, tests in `test/src/net/`.
- **Watch out:** never two hosts: each handover has a number, and messages with an older one are refused. If the connection splits the players, the larger group goes on; with two players the relay or signaling server decides, and without one, the game's setting. Clients need the addresses and keys of the others before the host is gone. Calls sent to the old host may be lost or arrive twice, so they carry numbers. A new host is a player's machine and can cheat like any host.
- **Done when:** in `net_transport_sim`, for deterministic and replicated games, the host leaves on purpose, disappears, disappears during a handover, and comes back. The match goes on each time with one host and the same players. The pause, the lost time and the standby's bandwidth are measured.

### 12. Check Results by Replay
- **Scope:** the relay or the server saves the start, the closed inputs and the build of a match. A program without a window plays them again as fast as it can and gives the real result, for ranks, rewards and record times. The same file opens in the editor's [time travel](roadmap-editor.md#18-time-travel-and-recordings).
- **Files:** `engine/src/net/net_match_record.{h,c}`, a checking program, tests in `test/src/net/`.
- **Watch out:** only for deterministic games, and only with exactly the same build, so old builds are kept as long as their matches matter. Recordings come from outside: limit time and memory, and never trust sizes in them. It finds faked results, but no bots and nobody who sees hidden things.
- **Done when:** a match over the relay is checked with the same result, a faked result, a changed input and another build are refused, and the speed is measured in matches per minute.

## Later / Backlog

- **Voice chat:** Opus encoding/decoding feeding the 3D spatial Audio system ([audio-history.md](audio-history.md)); awaits mic capture ([Audio Step 8](roadmap-audio.md)).
- **Matchmaking reference server:** a minimal service for finding players, next to the relay and room codes of step 10.
- **Hide parts of an object:** single components only for chosen players, such as the cards in a hand. Needs a server; state replication only.
- **Predict only what is near or one's own**, and show everything else from closed ticks, so that rollback costs less in large worlds.
- **Change code during a shared match:** for testing with a team, only after each one agrees.
- **Security & anti-cheat hardening:** server-side movement/input validation, DDoS rate limiting, and signed builds/manifests.
- **Consumer-app networking:** HTTP/2, streaming downloads, encrypted local storage, and push notification hooks.
- **Server meshing / zone handoff:** seamless entity migration between server processes for very large persistent worlds.

## Decisions

- **Full 3-layer stack** (owner, 2026-12-25): platform sockets + HTTP/WebSocket/TLS + reliable-UDP/WebRTC transport (`ynet`) + `YWORLD` multiplayer sync modes & headless servers.
- **Own lean C transport + proven crypto** (owner, 2026-12-25): zero steady-state allocs and deterministic `net_transport_sim` testing; proven third-party/OS crypto (`mbedTLS` / ChaCha20-Poly1305) — never custom crypto.
- **Wide sync-mode coverage** (owner, 2026-12-25): server-authoritative state replication + prediction/reconciliation as primary model, **plus** GGPO-style rollback (fighting/action), deterministic lockstep (RTS/sims), P2P mesh/relay, and headless dedicated servers.
- **Cross-play `NET_TRANSPORT` vtable** (owner, 2026-12-25): native UDP, WebRTC DataChannels (browser JS bridge + optional `-Dwebrtc=true` native plugin), WebSocket fallback, and deterministic `net_transport_sim` behind one API.
- **No host where possible, host migration elsewhere** (owner, 2026-12-28): deterministic games online use a relay as the clock, as in [PurrNet Cheetah](https://purrnet.dev/docs/cheetah). Host migration covers sessions where a player is the host. State replication stays the main model, because it can hide information and doesn't need determinism.
