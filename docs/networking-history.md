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
