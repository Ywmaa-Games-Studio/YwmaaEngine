# Networking History

Finished steps, their design notes, invariants, and verification results for YwmaaEngine's networking stack. For the architecture, constraints, and remaining roadmap steps, see [roadmap-networking.md](roadmap-networking.md).

---

## Completed Steps

### Step 1 — Platform Sockets, `NET_TRANSPORT`, `net_transport_sim`, & `ybitstream`

Added the Layer 1 networking foundation across desktop, Android, Quest, Web, and freestanding opt-out builds, with zero steady-state allocations, deterministic offline simulation, and overflow-safe wire serialization.

- **Build opt-out & platform glue:**
  - Added `-Dnet=true|false` in [build.zig](../build.zig) (defaults to `true`, automatically `false` on freestanding targets; defines `-DYNET_DISABLED` when disabled).
  - Auto-defines `YNET_DISABLED` on `YPLATFORM_NONE` inside public headers so offline/MCU builds compile networking out completely with clean no-op/error stubs and zero OS socket references (verified via ELF symbol check on `libengine` and `net_test_disabled`).
  - Added `MEMORY_TAG_NET` (`MEMORY_TAG_MAX_TAGS = 32 == SMALL_MAX_TAGS`) to [ymemory.h](../engine/src/core/ymemory.h) and [ymemory.c](../engine/src/core/ymemory.c).
  - Added `android.permission.INTERNET` to all four Android manifests (`AndroidManifest.xml`, `AndroidManifest.openxr.xml`, `AndroidManifest.template.xml`, `AndroidManifest.template.openxr.xml`).
  - Linked `ws2_32` on Windows when `net_enabled` is true (independent of AccessKit / `-Dui=none`).
- **Platform non-blocking sockets ([net_socket.h](../engine/src/net/net_socket.h), [net_socket.c](../engine/src/net/net_socket.c)):**
  - Pure-C `NET_ADDRESS` (IPv4/IPv6 + host-order port, zeroed trailing bytes) with constructors, `net_address_is_ipv4_mapped_v6`, `net_address_normalize`, `net_address_equals`, FNV-1a 64-bit `net_address_hash`, strict `net_address_parse` (IPv4[:port], IPv6, `[IPv6]:port`, `::`, embedded IPv4, rejects leading zeroes / out-of-range ports / multiple `::` / trailing garbage), and canonical RFC 5952 `net_address_format`.
  - No OS socket headers leaked into public headers.
  - Non-blocking dual-stack IPv4/IPv6 UDP sockets on Linux, macOS, Android, Unix (POSIX `O_NONBLOCK` + `FD_CLOEXEC` + `poll`), and Windows (Winsock2 `WSAStartup`/`WSACleanup`, `FIONBIO`, `SIO_UDP_CONNRESET` disabled, `WSAPoll`), with clean `NET_SOCKET_ERR_UNSUPPORTED` stubs on Web and `YNET_DISABLED`.
  - Automatic IPv6 dual-stack (`IPV6_V6ONLY = 0`) with IPv4 fallback when `bind_address.family == NET_ADDR_NONE`, and automatic IPv4-mapped IPv6 normalization on receive.
- **`NET_TRANSPORT` vtable & UDP backend ([net_transport.h](../engine/src/net/net_transport.h), [net_transport.c](../engine/src/net/net_transport.c), [net_transport_udp.h](../engine/src/net/net_transport_udp.h), [net_transport_udp.c](../engine/src/net/net_transport_udp.c)):**
  - Packet-oriented vtable (`poll`, `send`, `recv`, `peer_state`, `disconnect`, `shutdown`, `stats`, `max_packet_size`) with generational `NET_PEER_ID` handles and zero backend leaks into upper layers.
  - `net_transport_udp` pre-allocates peer table, open-addressing hash map (backward-shift deletion, zero tombstones/rehashing), and contiguous RX ring buffer once at creation via caller-provided `ALLOCATOR` (defaulting to engine heap with `MEMORY_TAG_NET`), using a file-static vtable for Windows DLL cleanliness and zero steady-state allocations.
- **Deterministic in-memory simulator ([net_transport_sim.h](../engine/src/net/net_transport_sim.h), [net_transport_sim.c](../engine/src/net/net_transport_sim.c)):**
  - Implements `NET_TRANSPORT` for offline CI testing across multi-peer topologies with zero sleeps, zero global `rand()`, and zero steady-state allocations.
  - Uses a self-contained `SplitMix64` PRNG, caller-advanced simulation clock, pre-allocated in-flight packet pool + binary min-heap ordered by `(deliver_time_s, seq_id)`.
  - Configurable directional or symmetric link profiles: latency, jitter (clamped to preserve order when `reorder_chance <= 0`), independent packet loss, Gilbert-Elliott burst loss, packet reordering, duplication, disconnected blackhole, and bandwidth caps with tail-drop `max_queue_bytes` (with `+ 1e-6` byte tolerance to prevent IEEE 754 rounding from spuriously dropping exact queue fills).
- **Endian-safe, overflow-safe bitstream & quantization ([ybitstream.h](../engine/src/net/ybitstream.h), [ybitstream.c](../engine/src/net/ybitstream.c)):**
  - LSB-first, always wire little-endian, zero unaligned UB (`memcpy` for float/double), deterministic zeroing of fresh bytes on write, and sticky error flag on malformed/truncated/overflowing input.
  - Bit-level read/write (`1..64` bits without shift UB), typed primitives, aligned fast-path byte arrays, dirty masks (`1..64` bits), length-prefixed strings (strict bounds checks + guaranteed NUL-termination), LEB128 varints (`varuint32`/`varuint64` rejecting overlong/overflowing encodings) and unsigned zig-zag signed varints (`varint32`/`varint64`).
  - Bounded float/vec3 quantization (`f64` math, NaN/Inf clamping), smallest-three quaternion packing (`7..16` bits/component; `9` → 29 bits, `10` → 32 bits; canonical positive largest component, re-normalized decode), and octahedral unit-vector packing (`4..16` bits/axis; lower-hemisphere fold, re-normalized decode).
- **Bugs caught & fixed during Step 1 verification:**
  - Floating-point rounding in `net_transport_sim` bandwidth tail-drop queue check (`3 * 0.05 * 10000.0 = 1500.0000000000002`, which spuriously dropped a 4th 500 B packet on a 2000 B queue); fixed with `+ 1e-6` tolerance.
  - Aligned smallest-three quaternion test bound in [ybitstream_tests.c](../test/src/net/ybitstream_tests.c) to the exact theoretical worst case on the unit 3-sphere (`0.56°` for 9-bit / `0.28°` for 10-bit).
  - Note: adding `MEMORY_TAG_NET` grew `MEMORY_TAG_MAX_TAGS` from `31` to `32`, resizing `YMEMORY_SNAPSHOT` inside `struct EDITOR`; a stale Zig 0.17 incremental cache for `libeditor_lib.a` caused editor test offsets to mismatch until `.zig-cache` was cleared, after which all tests passed.

**Verified (2026-12-29):**

| Suite / Build | Result |
|---|---|
| `zig build test-net` (ReleaseSafe, Debug `YMEMORY_DEBUG=1`, `-DYMEMORY_NO_THREADS` ReleaseSafe & Debug, `-DYNET_DISABLED` + ELF symbol check) | **18/18, 18/18, 17/17, 17/17, 1/1** (0 `NET` leaks, 0 steady-state allocs under `memory_system_lock`, no `sendto`/`recvfrom`/`getsockname`/`setsockopt` when disabled) |
| `zig build test-memory` (Release & Debug × 64-bit, `-Dmalloc`, `-DYMEMORY_NO_THREADS`, 32-bit musl) | **25/25, 22/22, 23/23, 25/25** (all 8 variants passed) |
| `zig build test-tsan` (including `net_test_tsan`) | Passed (exit 0, 0 warnings, 0 data races) |
| `zig build test-unit` (4 parts, incl. `test/src/net/*`) | **758 passed, 0 failed, 1 skipped** (`243 + 194 + 151 + 170`) |
| `zig build test` (full suite: unit, docs, games, UI/editor pictures, memory, jobs, animation, schedule, render-extract, audio, scene, physics, determinism, net) | Passed (exit 0, all 247 steps) |
| `zig build -Dnet=false` + `YTEST_ONLY='Net:' zig build test-unit -Dnet=false` | Passed (exit 0) |
| `zig build -Dtarget=x86_64-windows` & `-Dui=none` | Passed (exit 0) |
| `zig build -Dtarget=aarch64-linux-android` & `-Dopenxr=true` | Passed (exit 0) |
| `zig build -Dtarget=wasm32-emscripten` (full `emcc` link) | Passed (exit 0) |
| `zig build memory-library` | Passed (exit 0) |

---

### Step 2 — `ynet` Reliable-UDP Transport & AEAD Encryption

Added the Layer 2 secure, reliable, channel-multiplexed transport strictly on top of `NET_TRANSPORT`, backed by vendored audited C99 **Monocypher 4.0.2** (`-fvisibility=hidden`, completely excluded under `-Dnet=false` / `YPLATFORM_NONE`), with zero steady-state heap allocations and strict per-peer reassembly memory caps.

- **Vendored cryptography ([monocypher.h](../engine/src/net/vendor/monocypher.h), [monocypher.c](../engine/src/net/vendor/monocypher.c)):**
  - Monocypher 4.0.2 (BSD-2-Clause OR CC0-1.0) compiled with `-w -fvisibility=hidden -fno-sanitize=undefined` via `addMonocypher()` in [build.zig](../build.zig), skipped by the main `engine/src` walker and excluded when `-Dnet=false`.
  - SHA-256 checksums: `monocypher.h` = `fcaf6ed771358bb4f40fba016f6518ae86ec02b1b877d2cc35ad92d3a26fd7b3`, `monocypher.c` = `02174117935699d418443c75a558a287deb06ef8cf7c1adced61d9047d2f323d`.
  - Linked `bcrypt` alongside `ws2_32` on Windows when `net_enabled` is true (independent of `-Dui=none`).
  - Extended ELF symbol checks on both `libengine` (`-Dnet=false`) and `net_test_disabled` to assert `-crypto_aead_`, `-crypto_x25519`, `-crypto_blake2b`, `-crypto_chacha20`, `-crypto_poly1305` are completely stripped.
- **AEAD crypto, replay protection & cookies ([ynet_crypto.h](../engine/src/net/ynet_crypto.h), [ynet_crypto.c](../engine/src/net/ynet_crypto.c)):**
  - Zero vendor or OS headers leaked into `ynet_crypto.h`; clean stubs under `YNET_DISABLED` / `YPLATFORM_NONE`.
  - X25519 ephemeral keypairs & shared secret (constant-time all-zero low-order point rejection), directional BLAKE2b KDF (`ynet-v1-kdf` / `ynet-v1-c2s` / `ynet-v1-s2c`, optional PSK), IETF RFC 8439 ChaCha20-Poly1305 AEAD (`crypto_aead_init_ietf` / `write` / `read`, zeroes output plaintext on auth failure, supports in-place and 0-byte payloads).
  - Non-mutating `ynet_replay_window_check` + `ynet_replay_window_accept` 64-bit sliding anti-replay window (called strictly after AEAD verification succeeds).
  - Rotating server cookie secrets (`current_secret` + `previous_secret` grace window) with keyed BLAKE2b stateless anti-spoof cookies bound to `(transport_peer_tag, client_salt, server_salt, client_pub, timestamp_bucket)`.
  - Per-platform CSPRNG (`BCryptGenRandom` on Windows, `arc4random_buf` on Apple/Android, `getentropy` on Web/Emscripten, `getrandom` with `/dev/urandom` fallback on Linux/POSIX) plus injectable deterministic entropy hook strictly for unit tests.
- **Channels, fragmentation, RTT & congestion pacing ([ynet_channels.h](../engine/src/net/ynet_channels.h), [ynet_channels.c](../engine/src/net/ynet_channels.c)):**
  - Four channel modes per peer: **Unreliable**, **Unreliable-Sequenced** (drops stale out-of-order messages), **Reliable-Ordered** (in-order delivery with selective ACK bitmask + retransmission), and **Reliable-Unordered** (reliable delivery with 256-bit dedup bitset and zero head-of-line blocking).
  - MTU-aware fragmentation and reassembly (scatter-gather delivery straight from pre-warmed `POOL_ALLOCATOR` blocks) with strict per-peer `max_reassembly_bytes_per_peer` and `max_reassembly_slots_per_peer` caps enforced across all channels *before* allocating pool blocks, plus unreliable fragment timeout expiry.
  - Packet-level ACK header (`pkt_seq`, `ack`, 64-bit `ack_bits`) with fresh `pkt_seq` per transmission (avoiding Karn's ambiguity), RFC 6298 EWMA `SRTT`/`RTTVAR`/`RTO` estimation, loss detection (timeout + out-of-order gap), and deficit token-bucket AIMD congestion pacing (standalone ACKs and keepalives bypass the bucket so ACKs never starve).
  - Pre-allocated per-peer windows, reassembly tables, and unreliable TX rings created once at endpoint initialization (`MEMORY_TAG_NET`); zero steady-state allocations.
- **Connection lifecycle & stateless handshake ([ynet.h](../engine/src/net/ynet.h), [ynet.c](../engine/src/net/ynet.c)):**
  - Purely layered over `NET_TRANSPORT` with zero `net_socket` / UDP leaks.
  - Anti-amplification stateless cookie handshake: `ClientHello` (128 B padded) → `ServerCookie` (74 B, `< 128 B`) → `ClientAuth` (106 B = 74 B AAD + 16 B ciphertext + 16 B tag) → `ServerAccept` (36 B = 16 B AAD + 4 B ciphertext + 16 B tag). Server verifies cookie + X25519 + AEAD *before* allocating or mutating any peer table slot.
  - Protected packets (`ServerAccept`, `Data`, `Disconnect`) use a 16-byte unencrypted routing/AAD header (`version`, `type`, `flags`, `reserved`, `connection_id`, `packet_nonce`) + 16-byte Poly1305 tag (`32 B` total outer overhead).
  - State machine (`DISCONNECTED`, `CONNECTING`, `CONNECTED`, `DISCONNECTING`), keepalives, connect/idle timeouts, graceful disconnect with linger, clean reconnect, bounded max-peer table with generational `YNET_PEER_HANDLE`, contiguous wrap-around `rx_ring`, and zero steady-state heap allocations.
- **Bugs caught & fixed during Step 2:**
  - Tracked `reliable_ref_count` separately from `frame_count` in `ynet_channels_build_packet` so unreliable frames packed alongside reliable frames cannot leave uninitialized entries in `sent_pkts[].frames[]`.
  - Removed unused `ynet_le16_read` helper in `ynet.c` flagged by `-Wall -Wpedantic -Werror`.
- **Tests added ([net_tests.c](../test/src/net/net_tests.c), [ynet_crypto_tests.c](../test/src/net/ynet_crypto_tests.c), [ynet_tests.c](../test/src/net/ynet_tests.c)):**
  - Crypto round-trips, X25519 + low-order rejection, PSK mismatch, AEAD tampering (AAD/ciphertext/tag/nonce/key + zero-on-fail), 64-bit replay window boundaries, cookie tamper/expiry/rotation, CSPRNG & test entropy hook.
  - Handshake lifecycle (happy path, forged cookie, wrong PSK, unauthenticated `DATA` drop, tampered AAD/ciphertext/tag & replay drop against a live session, connect timeout, idle timeout, graceful disconnect, reconnect with bumped generation).
  - All 4 channel modes + 3.5 KB & 10 KB fragmented messages over `net_transport_sim` under **15% packet loss, 80 ms peak-to-peak jitter, burst loss, duplication, and reordering** with exact byte-for-byte payload verification and locked heap (`memory_system_lock(true)`).
  - Head-of-line blocking avoidance test on `RELIABLE_UNORDERED`, malicious incomplete fragment flood bounded by per-peer cap (`memory_system_lock(true)` + timeout expiry to 0 bytes), RTT/jitter tracking + AIMD rate reduction & recovery under bandwidth-capped `net_transport_sim`, full zero-alloc lifecycle, real `net_transport_udp` loopback, and extended `YNET_DISABLED` stubs.

**Verified (2026-12-29):**

| Suite / Build | Result |
|---|---|
| `zig build test-net` (ReleaseSafe, Debug `YMEMORY_DEBUG=1`, `-DYMEMORY_NO_THREADS` ReleaseSafe & Debug, `-DYNET_DISABLED` + extended ELF symbol check) | **29/29, 29/29, 28/28, 28/28, 1/1** (0 `NET` leaks, 0 steady-state allocs under `memory_system_lock`, no OS socket or crypto symbols when disabled) |
| `zig build test-tsan` (including `net_test_tsan` + TSan-instrumented Monocypher) | Passed (exit 0, 0 warnings, 0 data races) |
| `zig build test-unit` (4 parts, incl. `test/src/net/*`) | **769 passed, 0 failed, 1 skipped** (`254 + 194 + 151 + 170`) |
| `zig build test` (full suite) | Passed (exit 0) |
| `zig build -Dnet=false` + `YTEST_ONLY='Net:' zig build test-unit -Dnet=false` | Passed (exit 0; 1 passed, 0 failed) |
| `zig build -Dtarget=x86_64-windows` & `-Dui=none` | Passed (exit 0) |
| `zig build -Dtarget=aarch64-linux-android` & `-Dopenxr=true` | Passed (exit 0) |
| `zig build -Dtarget=wasm32-emscripten` (`libengine.a` + full `emcc` 5.0.0 link via nix `python3`) | Passed (exit 0; `app.js` 554 KB, `app.wasm` 35 MB) |
| `zig build memory-library` | Passed (exit 0) |
