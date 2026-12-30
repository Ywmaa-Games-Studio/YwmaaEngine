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

---

### Step 3 — App Protocols: `net_tls`, Async `net_http`, `net_ws`, & `net_transport_ws`

Added non-blocking TCP sockets, DNS resolution, proven TLS 1.2/1.3 via **mbedTLS 3.6.8 LTS**, an async non-blocking HTTP/1.1 & HTTPS client (native `job_system` Background/I/O pool + Web `fetch()` bridge), full RFC 6455 WebSocket client/server framing (native + Web `WebSocket` bridge), and the `net_transport_ws` adapter running `ynet` unmodified over `ws://` and `wss://`.

- **Vendored TLS ([engine/thirdparty/mbedtls/](../engine/thirdparty/mbedtls/README.md)):**
  - Official **mbedTLS 3.6.8 LTS** release tarball (`mbedtls-3.6.8.tar.bz2`, SHA-256 `bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b`, Apache-2.0 OR GPL-2.0-or-later) trimmed to `include/mbedtls/`, `include/psa/`, `library/*.{c,h}`, and `LICENSE` (7.9 MB; tests, programs, docs, scripts, framework, `everest`, and `p256-m` excluded).
  - Configured via [ywmaa_mbedtls_config.h](../engine/thirdparty/mbedtls/ywmaa_mbedtls_config.h) (`-DMBEDTLS_USER_CONFIG_FILE="ywmaa_mbedtls_config.h"`) and [threading_alt.h](../engine/thirdparty/mbedtls/threading_alt.h): `MBEDTLS_PLATFORM_MEMORY` (routed to `MEMORY_TAG_NET`), `MBEDTLS_ENTROPY_HARDWARE_ALT` (`ynet_crypto_random_bytes`), `MBEDTLS_THREADING_ALT` (`YMUTEX`, disabled under `-DYMEMORY_NO_THREADS`), TLS 1.2 + TLS 1.3 with SNI/ALPN and date checking; disabled `NET_C`, `FS_IO`, `PSA_CRYPTO_STORAGE_C`, `PSA_ITS_FILE_C`, DTLS, legacy ciphers, and self-tests.
  - Built via `addMbedTls()` in [build.zig](../build.zig) as a hidden-visibility static PIC library (`-w -fvisibility=hidden -fno-sanitize=undefined`), completely excluded under `-Dnet=false`, `YPLATFORM_NONE`, and Web (`wasm32-emscripten`). Linked Windows `crypt32` alongside `ws2_32` and `bcrypt`.
  - Note: on default `-Dnet=false` Linux builds, prebuilt Rust `accesskit.o` pulls `getsockname`/`getaddrinfo` from libstd; `build.zig` now checks `-getsockname -getaddrinfo` on `libengine` when `accesskit_file == null` (and always on `net_test_disabled`), while always checking `-sendto -recvfrom -crypto_aead_ -crypto_x25519 -crypto_blake2b -crypto_chacha20 -crypto_poly1305 -mbedtls_ -psa_`.
- **Non-blocking TCP sockets & DNS ([net_socket.h](../engine/src/net/net_socket.h), [net_socket.c](../engine/src/net/net_socket.c)):**
  - Extended `NET_SOCKET_RESULT` (`IN_PROGRESS`, `CLOSED`, `ERR_CONN_REFUSED`, `ERR_TIMEOUT`, `ERR_RESOLVE`), added `NET_WAIT_*` masks, `NET_TCP_SOCKET`, `net_resolve_host` (pure-C literal IP fast path + `getaddrinfo`), and non-blocking `net_tcp_{connect_begin,connect_poll,listen,accept,send,recv,close,is_open,local_address,remote_address,wait}` with `TCP_NODELAY`, `MSG_NOSIGNAL` (Linux/Android/Unix) / `SO_NOSIGPIPE` (Apple), and clean stubs on Web and `YNET_DISABLED`.
- **Pure-C TLS wrapper ([net_tls.h](../engine/src/net/net_tls.h), [net_tls.c](../engine/src/net/net_tls.c)):**
  - Zero mbedTLS or OS TLS headers leaked into public headers; thread-safe refcounted `net_tls_system_init` / `net_tls_system_shutdown` calling `mbedtls_psa_crypto_free()` at zero so Debug leak checkpoints stay clean.
  - Custom non-blocking BIO callbacks over `NET_TCP_SOCKET`, strict certificate + SNI hostname verification enabled by default (`NET_TLS_VERIFY_DEFAULT` / `NET_TLS_VERIFY_REQUIRED`), custom `ca_pem`/`ca_file_path`, automatic OS root CA loading (Windows `CertOpenSystemStoreA("ROOT")`, Linux/macOS `SSL_CERT_FILE` + standard bundles, Android `/system/etc/security/cacerts/`), optional constant-time SHA-256 leaf cert pinning (`pinned_cert_sha256`), and mbedTLS-backed `net_tls_sha1`, `net_tls_sha256`, and `net_tls_base64_encode` helpers.
- **Async HTTP/1.1 & HTTPS client ([net_http.h](../engine/src/net/net_http.h), [net_http.c](../engine/src/net/net_http.c), [web/net_http.js](../web/net_http.js)):**
  - Pure-C `net_http_parse_url` (`http`/`https`/`ws`/`wss`, IPv6, fragment stripping, CR/LF rejection), `net_http_serialize_request` (methods, custom headers, body, CR/LF header-injection rejection), and incremental `NET_HTTP_PARSER` (`Content-Length`, `Transfer-Encoding: chunked` with extensions & trailers, conflicting-header rejection, strict header/body caps enforced before allocating).
  - Native async execution on `job_system`'s Background/I/O pool (`job_dispatch_io` with 15 ms `net_tcp_wait` slices, cooperative cancellation, and deadlines) with automatic non-blocking poll-driven fallback when `io_worker_count == 0` (e.g. `-DYMEMORY_NO_THREADS`).
  - Web bridge `web/net_http.js` (`fetch()` + `AbortController` + streaming `response.body.getReader()` enforcing `maxResponseBytes`, `HEAPU8.slice()` safe for `SharedArrayBuffer`, JSON-escaped headers), wired via `--pre-js` in `build.zig` only when `net_enabled`.
- **RFC 6455 WebSocket & `NET_TRANSPORT` adapter ([net_ws.h](../engine/src/net/net_ws.h), [net_ws.c](../engine/src/net/net_ws.c), [web/net_ws.js](../web/net_ws.js), [net_transport_ws.h](../engine/src/net/net_transport_ws.h), [net_transport_ws.c](../engine/src/net/net_transport_ws.c)):**
  - Pure-C `net_ws_compute_accept_key` (mbedTLS SHA-1 + Base64), `net_ws_apply_mask`, `net_ws_encode_frame`, and strict `net_ws_decode_frame_header` (rejects RSV!=0, unknown opcodes, fragmented or `>125 B` control frames, MSB-set 64-bit lengths, and oversized payloads).
  - Non-blocking native `ws://` & `wss://` client (fast-path IP literals, async DNS on `job_system` I/O pool for hostnames) and server listener, enforcing RFC 6455 masking direction, fragmented message reassembly with interleaved `PING`/`PONG` auto-replies, graceful `CLOSE` handshake, and strict frame/message caps.
  - Web bridge `web/net_ws.js` wrapping browser `WebSocket` (`binaryType = 'arraybuffer'`, bounded RX queue, `HEAPU8.slice()`), wired via `--pre-js` only when `net_enabled`.
  - `net_transport_ws` adapts `net_ws` into `NET_TRANSPORT` with file-static vtable, generational `NET_PEER_ID` handles, pre-allocated RX ring, and zero backend leaks (`ynet` runs unmodified on top of it).
- **Bugs caught & fixed during Step 3 verification:**
  - Disabled `MBEDTLS_PSA_CRYPTO_STORAGE_C` and `MBEDTLS_PSA_ITS_FILE_C` in `ywmaa_mbedtls_config.h` after `check_config.h` flagged them without `MBEDTLS_FS_IO`.
  - Fixed two real concurrency races caught by `net_test_tsan` in [net_http.c](../engine/src/net/net_http.c): guarded `s->occupied`/`s->runs_on_worker` access in `net_http_poll` & `net_http_request` under `client->mutex`, and changed `http_slot_step()` to return `b8` (`true` on finish) so `http_io_worker_job` never reads `s->io_state` after unlocking and releasing a reusable slot; also made `TEST_HTTP_SERVER.stop` atomic in [net_http_tests.c](../test/src/net/net_http_tests.c).
  - Added JSON header escaping to `net_http.c`'s Web bridge (and removed duplicate copy from the `YNET_DISABLED` stub section).
  - Scoped `libengine` `-Dnet=false` ELF symbol check for `-getsockname`/`-getaddrinfo` to `accesskit_file == null` after verifying `engine/thirdparty/accesskit/bin/linux-x86_64/accesskit.o` supplies both symbols.
- **Tests added ([net_test_certs.h](../test/src/net/net_test_certs.h), [net_tls_tests.c](../test/src/net/net_tls_tests.c), [net_http_tests.c](../test/src/net/net_http_tests.c), [net_ws_tests.c](../test/src/net/net_ws_tests.c), [net_tests.c](../test/src/net/net_tests.c)):**
  - Offline 100-year ECDSA P-256 test CA + `localhost`/`127.0.0.1`/`::1` leaf cert/key + untrusted self-signed cert/key + leaf SHA-256 pin (zero internet access required).
  - Non-blocking TCP loopback + EOF + IP literal resolution; TLS verified handshake & encrypted I/O; rejection of untrusted cert, SNI hostname mismatch, and wrong SHA-256 pin; zero leaks under `YMEMORY_DEBUG=1`.
  - HTTP/1.1 URL parser, request serializer (CRLF injection rejection), byte-by-byte incremental `Content-Length` & chunked parser (extensions/trailers/malformed/conflicting/oversized rejection), and async localhost HTTP + HTTPS GET/POST/PUT/DELETE, oversized response rejection, request cancellation, and untrusted-cert rejection on `job_system`.
  - RFC 6455 accept key test vector, frame/mask round-trips & protocol rejections, localhost `ws://` & `wss://` echo + fragmentation + interleaved `PING`/`PONG` + close `1000` + untrusted-cert rejection, full unmodified `ynet` encrypted handshake & 4-channel exchange (incl. 4 KB fragmented reliable message) over `net_transport_ws` (`ws://` & `wss://`), and extended `YNET_DISABLED` stubs.

**Verified (2026-12-29):**

| Suite / Build | Result |
|---|---|
| `zig build test-net` (ReleaseSafe, Debug `YMEMORY_DEBUG=1`, `-DYMEMORY_NO_THREADS` ReleaseSafe & Debug, `-DYNET_DISABLED` + extended ELF symbol check) | **38/38, 38/38, 37/37, 37/37, 1/1** (0 `NET` leaks, no OS socket/DNS/crypto/TLS symbols when disabled) |
| `zig build test-tsan` (all 9 suites incl. `net_test_tsan` + TSan-instrumented Monocypher & mbedTLS) | Passed (exit 0, 0 warnings, 0 data races) |
| `zig build test-unit` (4 parts, incl. `test/src/net/*`) | **778 passed, 0 failed, 1 skipped** (`263 + 194 + 151 + 170`) |
| `zig build test` (full suite) | Passed (exit 0, 5m34s) |
| `zig build -Dnet=false` + `YTEST_ONLY='Net:' zig build test-unit -Dnet=false` + `libengine.so` symbol check (`-Daccessibility=false`) | Passed (exit 0; 1 passed, 0 failed; 0 socket/DNS/crypto/TLS symbols) |
| `zig build -Dtarget=x86_64-windows` & `-Dui=none` | Passed (exit 0) |
| `zig build -Dtarget=aarch64-linux-android` & `-Dopenxr=true` | Passed (exit 0) |
| `zig build -Dtarget=wasm32-emscripten` (`libengine.a` + full `emcc` link with `web/net_http.js` & `web/net_ws.js`) & `-Dnet=false` | Passed (exit 0; `app.js` 564 KB, `app.wasm` 35 MB) |
| `zig build memory-library` | Passed (exit 0) |

---

### Step 4 — WebRTC DataChannel Transport (`net_transport_webrtc`), Browser JS Bridge, Optional `-Dwebrtc=true` Plugin, & Signaling Helper

Added WebRTC DataChannel support behind the existing `NET_TRANSPORT` vtable (`ynet` runs unmodified on top of it), a `SharedArrayBuffer`-safe browser `RTCPeerConnection` bridge, an optional `-Dwebrtc=true` native `libdatachannel` plugin (completely excluded from default builds), and a minimal vendor-agnostic JSON signaling helper + `net_ws` client + in-process localhost relay.

- **Pure-C plugin interface & transport ([net_webrtc_plugin.h](../engine/src/net/net_webrtc_plugin.h), [net_transport_webrtc.h](../engine/src/net/net_transport_webrtc.h), [net_transport_webrtc.c](../engine/src/net/net_transport_webrtc.c)):**
  - Zero third-party or OS headers leaked into public headers; clean stubs under `YNET_DISABLED` / `YPLATFORM_NONE`.
  - Implements `NET_TRANSPORT` (`.name = "webrtc"`) with generational `NET_PEER_ID` handles, pre-allocated RX ring, bounded signaling event queue, unreliable/unordered (UDP-like: `ordered = false, max_retransmits = 0`) and reliable (`reliable = true`) channel configs (rejecting conflicting `max_retransmits` + `max_packet_lifetime_ms`), and strict pure-C ICE/STUN/TURN validation (`stun:`, `stuns:`, `turn:`, `turns:`, IPv4/hostname/`[IPv6]`, port bounds, `?transport=udp|tcp`, CR/LF & control char rejection).
  - Thread-safe `YMUTEX` protection for callback threads with deadlock-free teardown (`peer_destroy` and `peer_send` always invoked outside `t->mutex`). All engine-side allocations routed through `ALLOCATOR` / `MEMORY_TAG_NET`.
- **Browser JS bridge ([web/net_webrtc.js](../web/net_webrtc.js)):**
  - Wraps `RTCPeerConnection` + `RTCDataChannel` (`binaryType = 'arraybuffer'`), re-reading `HEAPU8`/`HEAPU32` on every call (`ALLOW_MEMORY_GROWTH=1`) and copying via `HEAPU8.slice()` (`USE_PTHREADS=1` / `SharedArrayBuffer`).
  - Wired via `--pre-js web/net_webrtc.js` in [build.zig](../build.zig) strictly when `net_enabled` is true (verified `0` `netWebRtc` references in `app.js` under `-Dnet=false`).
- **Optional native plugin (`-Dwebrtc=true`, default `false`, [net_webrtc/](../net_webrtc/README.md)):**
  - Vendored minimal third-party sources isolated under `net_webrtc/thirdparty/` (never touched when `-Dwebrtc=false`):
    - `libdatachannel v0.25.0` (MPL-2.0, SHA-256 `319a49bce81255bbac4ee28d1e3a8e12b1466030705319de4a4ed566541dc34a`)
    - `libjuice` commit `9924b454794e00237192c799b7d07d9c7b00af2e` (MPL-2.0, SHA-256 `fae77ffe265e7d0634d70b19fe4d1b19de7268a2f89b48691a49768095f00338`, `JUICE_ENABLE_LOCALHOST_ADDRESS=1`)
    - `usrsctp` commit `6a768c4618ca2442cfda21064075f84ff94c1863` (BSD-3-Clause, SHA-256 `ffa7076ee8b93d10a7048af9a45be38bf45f3b05cecfa4334c087120898be1ed`)
    - `plog` commit `94899e0b926ac1b0f4750bfbd495167b4a6ae9ef` (MIT, SHA-256 `92a08bce559b5f28aa88d3fd9071567414b9f43a83fe2a05a6dd14f1da536072`)
  - Reuses `engine/thirdparty/mbedtls/library/*.c` (3.6.8 LTS) compiled separately into a hidden-visibility `mbedtls_webrtc` static lib via [ywmaa_mbedtls_webrtc_config.h](../net_webrtc/src/ywmaa_mbedtls_webrtc_config.h) and `std::mutex`-backed [threading_alt.h](../net_webrtc/src/threading_alt.h).
  - Thin C++ wrapper [net_webrtc_plugin_main.cpp](../net_webrtc/src/net_webrtc_plugin_main.cpp) uses `std::shared_ptr<PeerWrapper>` in callbacks for teardown safety and compiles with `-fvisibility=hidden -DYEXPORT -Wall -Werror` — verified via `readelf` that `libnet_webrtc.so` exports only a single symbol: `net_webrtc_create`.
- **Minimal signaling helper & localhost relay ([net_webrtc_signal.h](../engine/src/net/net_webrtc_signal.h), [net_webrtc_signal.c](../engine/src/net/net_webrtc_signal.c)):**
  - Pure-C RFC 8259 JSON encoder/decoder for `join`, `leave`, `offer`, `answer`, `ice` messages with strict validation (rejects missing required fields, empty SDP/candidate, unknown fields, invalid ID chars, unescaped control chars, trailing garbage, oversized payloads).
  - `net_ws` client (`ws://` & `wss://`) auto-sending `join` on open / `leave` on destroy, plus convenience `net_webrtc_signal_client_send_event`.
  - In-process native `net_ws_server` signaling relay routing room `join` (including existing room member announcements to newly joining clients), `leave`, and unicast/broadcast `offer`/`answer`/`ice` messages.
- **ELF symbol checks & opt-out ([build.zig](../build.zig)):**
  - Extended `-Dnet=false` symbol checks on `libengine` and `net_test_disabled` with `+net_transport_webrtc_is_available`, `+net_webrtc_signal_encode`, `-rtcCreate`, `-juice_`, `-usrsctp_`, `-net_webrtc_create`.
  - Added default `-Dnet=true -Dwebrtc=false` symbol checks on `libengine` and `net_test` asserting `-rtcCreate`, `-juice_`, `-usrsctp_`, `-net_webrtc_create`, `-_ZN3rtc`.
- **Bugs caught & fixed during Step 4:**
  - Restored `track.{cpp,hpp}`, `mediahandler.cpp`, `dtlssrtptransport.{cpp,hpp}`, and `rtp.cpp` into `net_webrtc/thirdparty/libdatachannel/` (referenced by `peerconnection.cpp` / `track.cpp` even with `RTC_ENABLE_MEDIA=0`).
  - Updated `net_webrtc_signal_relay_poll` to announce existing room peers to newly joining clients so both peers see `JOIN` regardless of connection order.
  - Removed duplicate `-D_WIN32_WINNT=0x0602` from `common_cxx` in `build.zig` to fix `-Werror` macro redefinition on `x86_64-windows -Dwebrtc=true`.
  - Registered `net_webrtc_create` via `plugin_builtin_register("net_webrtc", net_webrtc_create)` inside `test/src/net/net_webrtc_tests.c` when `!defined(YNET_WEBRTC_DIRECT)` (matching `physics_jolt`'s test pattern so `ld.lld --as-needed` keeps `libnet_webrtc.so` and `test-unit -Dwebrtc=true` finds it without `../lib/`).
- **Tests added ([net_webrtc_tests.c](../test/src/net/net_webrtc_tests.c), [net_tests.c](../test/src/net/net_tests.c)):**
  - Signaling JSON codec round-trips (`join`, `offer` with `\r\n`/quotes/backslashes, `ice` with `mid`) and strict malformed/oversized rejection.
  - ICE URL validation, default `-Dwebrtc=false` stub check, generational `NET_PEER_ID` invalidation on disconnect/reuse, and full unmodified `ynet` 4-channel exchange over an in-process mock `NET_WEBRTC_PLUGIN`.
  - Localhost `ws://` and `wss://` signaling relay exchange (`JOIN`, unicast `OFFER`/`ANSWER`, `LEAVE` on disconnect).
  - Real `libdatachannel v0.25.0` localhost WebRTC DataChannel (unreliable/unordered) + `ws://` relay + unmodified `ynet` encrypted handshake & 4-channel exchange (incl. 4 KB fragmented reliable message) + reliable-channel smoke test (`-Dwebrtc=true`), all verified with 0 `NET` leaks under `YMEMORY_DEBUG=1`.

**Verified (2026-12-29):**

| Suite / Build | Result |
|---|---|
| `zig build test-net` (default `-Dwebrtc=false`: ReleaseSafe, Debug `YMEMORY_DEBUG=1`, `-DYMEMORY_NO_THREADS` × Release/Debug, `-DYNET_DISABLED` + ELF symbol checks for `-Dnet=false` & `-Dwebrtc=false`) | **41/41, 41/41, 40/40, 40/40, 1/1** (0 `NET` leaks) |
| `zig build test-net -Dwebrtc=true` (real localhost `libdatachannel` + relay + `ynet`, ReleaseSafe & Debug `YMEMORY_DEBUG=1`) | **42/42, 42/42** (0 `NET` leaks; `libnet_webrtc.so` exports only `net_webrtc_create`) |
| `zig build test-unit -Dwebrtc=true` (`YTEST_ONLY='Net WebRTC:'` via `libengine.so` + `plugin_loader`) | **4/4** passed (0.18s) |
| `zig build test-tsan` (all 9 suites incl. `net_test_tsan`) | Passed (exit 0, 0 warnings, 0 data races) |
| `zig build test -Dui=ywmaa,imgui` (full suite incl. 4 unit parts & 60 UI pictures) | Passed (**787 passed, 0 failed, 1 skipped** across `194 + 266 + 176 + 151`) |
| `zig build -Dnet=false` + `YTEST_ONLY='Net:' test-unit -Dnet=false` + `-Dnet=false -Daccessibility=false` + `test-net -Dnet=false -Daccessibility=false` | Passed (exit 0, extended `libengine.so` & `net_test_disabled` symbol checks clean) |
| `zig build -Dtarget=x86_64-windows`, `-Dui=none`, & `-Dwebrtc=true` | Passed (exit 0) |
| `zig build -Dtarget=aarch64-linux-android` & `-Dopenxr=true` | Passed (exit 0) |
| `zig build -Dtarget=wasm32-emscripten` (`app.js` 574 KB w/ `web/net_webrtc.js`, `app.wasm` 35 MB) & `-Dnet=false` (`0` `netWebRtc` refs) | Passed (exit 0) |
| `zig build memory-library` | Passed (exit 0) |

---

### Step 5 — Headless Dedicated Server & `YWORLD` State Replication

Added Layer 3 server-authoritative `YWORLD` state replication (`net_replication`), typed reliable/unreliable entity RPCs (`net_rpc`), generational `NET_ID` mapping with zero globals (multi-world safe), `YPROP_NETWORK` delta bitstreams with canonicalized quantization, and a portable headless dedicated server target/sample (`samples/headless_server/main.c`, `zig build headless-server -Dui=none`).

- **State replication & generational `NET_ID` ([net_replication.h](../engine/src/net/net_replication.h), [net_replication.c](../engine/src/net/net_replication.c)):**
  - Verified existing `YPROP_NETWORK = 0x4` and `YPROP_ALL` flags in [yreflect.h](../engine/src/core/yreflect.h) (no changes required to `yreflect.{h,c}`).
  - Zero global state: all tables, rings, and scratch buffers live inside `NET_REPL_CONTEXT` (one per `YWORLD`), pre-allocated once at `net_repl_create` via `allocator_allocate` / `allocator_free` (`MEMORY_TAG_NET` default) with zero steady-state per-tick heap allocations.
  - Generational `NET_ID` (`index` + `generation`, invalid sentinel, retired at `0xFFFFFFFFU`) mapped bidirectionally to `ENTITY_HANDLE` via a pre-allocated slot table + freelist and an open-addressing reverse hash map with backward-shift deletion.
  - Shared `yreflect` ↔ `ybitstream` codec (`net_reflect_{write,read}_{property,struct}`) covering `BOOL`, `I32`/`U32` (varints), `I64`/`U64`, `F32`/`F64`, `VEC2`/`VEC3`/`VEC4`/`COLOR`, `QUAT`, `STRING` (strict length bounds + NUL padding), `YNAME`, `ASSET_ID`, `ENTITY_HANDLE` (`ENTITY_HANDLE` ↔ `NET_ID` translation), `ENUM`/`FLAGS`, nested `STRUCT` (depth cap 8), `ARRAY`, and `YLIST` (strict capacity validation).
  - Non-`YPROP_NETWORK` fields stay strictly server-side (and `nr_handle_spawn` updates only `YPROP_NETWORK` fields in-place when a client recipe callback pre-attaches a component).
  - Wire protocol (`0x10..0x14`): reliable `SCHEMA` (name-hash mapping supporting differing component registration orders between worlds/clients), reliable `SPAWN` (`ASSET_ID` recipe + initial `YPROP_NETWORK` delta vs defaults + local ownership flag), reliable `DESPAWN` (sent before slot reuse spawns), `SNAPSHOT` (1-bit field dirty masks, byte-aligned per-entity MTU-budgeted packing with round-robin fairness, server-tick monotonicity, atomic decode-before-mutate), and `SNAPSHOT_ACK` (32-bit ACK bitmask + monotonic `last_spawn_seq`).
  - Quantization (`NET_PROP_QUANT`: bounded float/vec3, smallest-three quaternion defaulting to 10 bits / 32 bits total, octahedral unit vec3) canonicalized by round-tripping through `ybitstream` when capturing into the server snapshot ring so server baselines match decoded client bits identically.
  - Idle-entity dirty-tick tracking (`last_dirty_tick`) yields 0 snapshot bytes/tick once converged, even past the snapshot history window.
- **Typed Reliable/Unreliable RPCs ([net_rpc.h](../engine/src/net/net_rpc.h), [net_rpc.c](../engine/src/net/net_rpc.c)):**
  - Zero-global `NET_RPC_CONTEXT` bound to a `NET_REPL_CONTEXT`, supporting typed reflected-struct (`YSTRUCT_DESC`) and raw bounded-byte RPCs across `NET_RPC_RELIABLE_ORDERED`, `NET_RPC_RELIABLE_UNORDERED`, and `NET_RPC_UNRELIABLE` channels (wire tag `0x20`).
  - Security invariants enforced on receipt before invoking handlers: strict bounds & trailing-byte checks, unknown-RPC & direction checks, global + per-RPC token-bucket client rate limits (with automatic reset when a peer handle slot is reused), generational `NET_ID` liveness checks (rejecting destroyed or mismatched-generation IDs), and fail-closed server-side ownership enforcement (`NET_RPC_AUTH_OWNER_ONLY` default; explicit `NET_RPC_AUTH_ANY_CONNECTED` opt-in).
- **Headless Dedicated Server sample ([samples/headless_server/main.c](../samples/headless_server/main.c)):**
  - Portable C sample (`zig build headless-server -Dui=none`, `run-headless-server`) running multiple independent `YWORLD` rooms (`--worlds=<N>`, `--port=<u16>`, `--tick-rate=<Hz>`, `--max-ticks=<N>`) with `render_scene_create(false)` (`attach_gpu = false`, zero GPU/windowing) over `ynet` + `net_transport_udp`.
  - Includes `--self-test` verifying live loopback UDP handshake, recipe spawn, delta snapshot replication, C2S owner-only RPC, S2C broadcast RPC, non-`YPROP_NETWORK` isolation, and zero `MEMORY_TAG_NET` leaks under `ymemory_checkpoint_end`.
- **Opt-out & symbol checks ([build.zig](../build.zig)):**
  - Clean `YNET_DISABLED` stubs for `net_replication` and `net_rpc`, exercised in [net_tests.c](../test/src/net/net_tests.c).
  - Extended ELF symbol checks on `libengine` (`-Dnet=false`) and `net_test_disabled` with `+net_repl_is_available` and `+net_rpc_is_available`.
  - Wired `net_replication_tests.c`, `net_rpc_tests.c`, `yworld.c`, `yecs.c`, `yreflect.c`, `yname.c`, and `uuid.c` into both `addNetProgram` and `net_tsan_srcs`, and initialized `yname_system_init()` / `yname_system_shutdown()` in [test/net/main.c](../test/net/main.c).
- **Bugs caught & fixed during Step 5:**
  - Fixed empty-probe ping-pong loop in `net_replication.c` caught by the 10%-loss 60 ms-RTT convergence test: previously the server emitted a new 11-byte empty probe whenever `last_sent_snapshot_seq > last_acked_snapshot_seq` and `now - last_tx >= 50 ms`, which kept re-probing in flight when RTT exceeded 50 ms; fixed to probe only when a spawn or entity update is actually unacked (`next_spawn_seq > acked_spawn_seq` or any active entity has `acked_tick < last_dirty_tick`), restoring exact 0 B/tick idle steady-state traffic.
  - Updated `nr_handle_spawn` to preserve client-local non-`YPROP_NETWORK` fields when `on_recipe_spawn` pre-attaches a component.
  - Fixed test pump helpers in `net_replication_tests.c` and `net_rpc_tests.c` to collect all peers connecting on the same tick and drain final in-flight packets before `memory_system_lock(false)`.
- **Tests added ([net_replication_tests.c](../test/src/net/net_replication_tests.c), [net_rpc_tests.c](../test/src/net/net_rpc_tests.c), [net_tests.c](../test/src/net/net_tests.c)):**
  - Generational `NET_ID` mapping, slot reuse generation bump, and full `yreflect` bitstream round-trip (all property types, `ENTITY_HANDLE` ↔ `NET_ID`, `YPROP_NETWORK` filtering).
  - Two clients + headless server over `net_transport_sim` under **10% simulated packet loss & 30 ms latency** (with reversed component registration order on client 2, mid-run despawn + slot-reusing respawns, quantized positions & quats): verified delta compression well below 25% of full-struct equivalent bandwidth, 0 B/tick idle traffic once converged, bit-exact client 1 == client 2 state, exact server match within quantization bounds, and zero `server_secret` leakage.
  - Zero steady-state allocations under `memory_system_lock(true)` and zero `NET`/`ENTITY` leaks under `YMEMORY_DEBUG=1`.
  - Tight 160 B MTU budget round-robin deferral + convergence across 24 dirty entities, plus malformed/truncated/stale packet, oversized `STRING`, and oversized `YLIST` rejection.
  - Multi-world isolation (two independent `YWORLD` servers/clients in one process with reversed component orders).
  - Typed C2S/S2C/broadcast (with `exclude_peer`)/raw RPCs across all 3 reliability modes, plus stale `NET_ID`, unauthorized ownership, global/per-RPC token-bucket rate limit (with refill check), unknown RPC, wrong direction, and malformed payload rejection.

**Verified (2026-12-29):**

| Suite / Build | Result |
|---|---|
| `zig build test-net` (ReleaseSafe, Debug `YMEMORY_DEBUG=1`, `-DYMEMORY_NO_THREADS` × Release/Debug, `-DYNET_DISABLED` + ELF symbol checks) | **49/49, 49/49, 48/48, 48/48, 1/1** (`19/19` steps; 0 `NET`/`ENTITY` leaks) |
| `zig build headless-server -Dui=none` + `--self-test --worlds=2 --port=0` + `--max-ticks=30 --worlds=2 --port=0` | Passed (`8/8` steps; live UDP loopback self-test passed across 2 rooms) |
| `zig build test-tsan` (all 9 suites incl. incremental `net_test_tsan` on final `net_replication.c`) | Passed (`289/289` steps, 0 warnings, 0 data races) |
| `zig build test -Dui=ywmaa,imgui` (full suite incl. 4 unit parts & UI/editor pictures) | Passed (**809 passed, 0 failed, 1 skipped** across `220 + 184 + 250 + 155`, `268/268` steps) |
| `zig build -Dnet=false` + `YTEST_ONLY='Net:' zig build test-unit -Dnet=false` + `zig build test-net -Dnet=false -Daccessibility=false` | Passed (`28/28`, `29/29` w/ `1 passed`, `19/19` w/ ELF checks clean) |
| `zig build -Dtarget=x86_64-windows` & `headless-server -Dtarget=x86_64-windows -Dui=none` | Passed (exit 0; `8/8` steps on `headless-server`) |
| `zig build -Dtarget=aarch64-linux-android` & `-Dopenxr=true` | Passed (exit 0) |
| `zig build -Dtarget=wasm32-emscripten` (`app.js` 554 KB, `app.wasm` 35 MB) & `-Dnet=false` | Passed (`14/14` steps each; 0 `net_repl_is_available` refs) |
| `zig build memory-library` | Passed (`3/3` steps) |

---

### Step 6 — Interest Management, Prediction, Reconciliation, Interpolation & Lag Compensation

Added Layer 3 spatial/relevance interest filtering (`net_interest`), client-side prediction / server reconciliation / remote entity interpolation (`net_prediction`, wire tags `0x30`/`0x31`), and server-side lag compensation / rewind buffers (`net_lag_comp`), all zero-global with fixed pre-allocated memory (`MEMORY_TAG_NET`, zero steady-state allocations) and clean `YNET_DISABLED` stubs.

- **Spatial & relevance interest management ([net_interest.h](../engine/src/net/net_interest.h), [net_interest.c](../engine/src/net/net_interest.c)):**
  - Zero-global per-world `NET_INTEREST_CONTEXT` integrated backward-compatibly into [net_replication.h](../engine/src/net/net_replication.h) / [net_replication.c](../engine/src/net/net_replication.c) via `net_repl_set_interest` (when `NULL`, all entities remain relevant to all clients with the Step 5 round-robin path intact).
  - Pre-allocated spatial hash grid (`cell_size`, 3D or XZ distance) with hysteresis (`enter_radius` < `exit_radius`) preventing spawn/despawn thrashing at boundaries, plus per-entity overrides (`SPATIAL`, `ALWAYS`, `OWNER_ONLY`, `NEVER`, custom radius/base priority) and optional `custom_filter` (`FORCE_RELEVANT` / `FORCE_IRRELEVANT` / `DEFER` + priority multiplier).
  - Per-client visibility sets drive reliable `DESPAWN` on exit and fresh reliable `SPAWN` on re-entry (clearing `acked_gen`/`acked_tick` baselines cleanly), while a priority accumulator boosts near, moving, and owned entities and frequency-throttles distant entities under tight MTU budgets (in-place deterministic shellsort on pre-allocated scratch buffers, zero starvation).
  - Added read-only/attachment hooks on `net_replication` (`net_repl_set_interest`, `net_repl_get_interest`, `net_repl_max_entities`, `net_repl_slot_net_id`, `net_repl_current_tick`, `net_repl_slot_last_dirty_tick`).
- **Client-side prediction, reconciliation & remote interpolation ([net_prediction.h](../engine/src/net/net_prediction.h), [net_prediction.c](../engine/src/net/net_prediction.c)):**
  - Compact bitstream codec for plain-data `INPUT_ACTION_SNAPSHOT` frames (bitmasks + sparse non-zero `Vector2` values, finite checks; zero dependency on `input_action.c`).
  - `NET_PRED_CLIENT`: fixed ring buffer of `(tick, INPUT_ACTION_SNAPSHOT, predicted_state)`, sends redundant recent input bundles (wire tag `0x30`, default 4 frames) over `ynet`, reconciles against authoritative server states (wire tag `0x31`), replays all unacked inputs through caller `sim_step` on mismatch beyond deadzone, and maintains separate visual correction offsets that blend exponentially to zero (hard-snapping only above `teleport_snap_threshold`).
  - `NET_PRED_SERVER`: per-client token-bucket rate limiter, strict bounds/finite/trailing-byte validation, monotonic tick-window jump guard, duplicate skipping, monotonic input pop ring, and pre-allocated authoritative state sender.
  - `NET_INTERP_CONTEXT`: fixed-capacity per-entity timestamped snapshot ring (`position`, `Quaternion_slerp` rotation, `velocity`, up to 4 custom floats) with fixed or jitter-adaptive delay (`net_interp_update_network_jitter`), teleport snapping, stale/NaN rejection, and bounded linear extrapolation capped at `max_extrapolation_s` on packet starvation.
- **Server-side lag compensation ([net_lag_comp.h](../engine/src/net/net_lag_comp.h), [net_lag_comp.c](../engine/src/net/net_lag_comp.c)):**
  - Zero-global fixed-memory ring buffer storing timestamped authoritative poses/bounds (`NET_LAG_SHAPE_SPHERE`, `NET_LAG_SHAPE_AABB`, `NET_LAG_SHAPE_CAPSULE` with rotation) with `max_rewind_s` clamped strictly to `[0, 0.500 s]` (default `0.250 s`).
  - Computes client rewind timestamp from `ynet` peer SRTT + client interpolation delay, supports raycast + sphere/capsule/AABB overlap queries (exact segment-AABB & segment-segment distance) with `ignore_net_id` and `layer_mask` filtering, excludes destroyed/stale/mismatched-generation `NET_ID`s (and optionally checks live `NET_REPL_CONTEXT`), and offers non-reentrant zero-alloc scoped `YWORLD` rewind/restore (`net_lag_comp_rewind_begin` / `end`).
- **Opt-out & symbol checks ([build.zig](../build.zig), [net_tests.c](../test/src/net/net_tests.c)):**
  - Clean `YNET_DISABLED` stubs for `net_interest`, `net_prediction`, `net_lag_comp`, and the 6 new `net_repl_*` hooks; wired all 3 new source files and 3 new test files into `addNetProgram` and `net_tsan_srcs`.
  - Extended ELF symbol checks on `libengine` (`-Dnet=false`) and `net_test_disabled` with `+net_interest_is_available`, `+net_pred_is_available`, and `+net_lag_comp_is_available`.
- **Bugs caught & fixed during Step 6:**
  - Replaced undeclared `UINT64_MAX` in `net_prediction.c` with `(~(u64)0ULL)` to stay clean under `-Wall -Wpedantic -Werror`.
  - Pre-warmed the client empty archetype, component archetype, and transition edge before `memory_system_lock(true)` in `net_interest_tests.c` (and unlocked before assertions across tests so one failure cannot poison subsequent tests).
  - Tightened the `net_lag_comp_tests.c` SRTT convergence poll step from 25 ms to 5 ms so `ynet`'s estimated SRTT matches the simulated 120 ms RTT closely enough that `srtt + 0.100 s` sits cleanly inside the `0.250 s` anti-cheat rewind cap.
- **Tests added ([net_interest_tests.c](../test/src/net/net_interest_tests.c), [net_prediction_tests.c](../test/src/net/net_prediction_tests.c), [net_lag_comp_tests.c](../test/src/net/net_lag_comp_tests.c)):**
  - **Interest management:** spatial hysteresis across `enter_radius=20 m` / `exit_radius=25 m` (zero thrashing, clean `DESPAWN` & re-entry baseline reset, zero allocs under `memory_system_lock(true)`), `ALWAYS`/`OWNER_ONLY`/`NEVER`/custom filter policies, and priority throttling under tight 64 B MTU budget with 0 B/tick idle convergence and multi-world isolation.
  - **Prediction & interpolation:** compact input codec round-trip + malformed/oversized/future-tick/flood rejection; end-to-end **120 ms RTT + 5% loss** over `net_transport_sim` with forced 1.5 m knockback reconciliation, bounded single-frame visual jump via exponential smoothing, 12 m teleport hard snap, exact post-drain convergence, and locked-heap zero-alloc check; remote entity `slerp` interpolation across dropped packets, 500 ms blackout extrapolation clamp, teleport snap, adaptive delay, and multi-world isolation.
  - **Lag compensation:** **120 ms RTT** moving-target hit-check (misses live, hits rewound via `ynet` SRTT + interp delay), anti-cheat `max_rewind_s` clamp (`0.500 s` hard cap) & out-of-range rejection, Sphere/AABB/rotated-Capsule ray & overlap queries with `ignore_net_id`/`layer_mask` filtering, stale/destroyed `NET_ID` exclusion, and non-reentrant zero-alloc scoped `YWORLD` rewind/bit-exact restore.

**Verified (2026-12-29):**

| Suite / Build | Result |
|---|---|
| `zig build test-net` (ReleaseSafe, Debug `YMEMORY_DEBUG=1`, `-DYMEMORY_NO_THREADS` × Release/Debug, `-DYNET_DISABLED` + ELF symbol checks) | **58/58, 58/58, 57/57, 57/57, 1/1** (0 `NET`/`ENTITY` leaks; `+net_interest_is_available`, `+net_pred_is_available`, `+net_lag_comp_is_available` clean) |
| `zig build test-tsan` (all 9 suites incl. `net_test_tsan`) | Passed (exit 0, 0 warnings, 0 data races; note: an earlier run caught a non-networking race in `scene_test_tsan` that did not reproduce on rerun `96/96` or in the full round) |
| `zig build test -Dui=ywmaa,imgui` (full suite incl. 4 unit parts & UI/editor pictures) | Passed (**834 passed, 0 failed, 1 skipped** across `223 + 162 + 239 + 210`) |
| `zig build headless-server -Dui=none` + `--self-test --worlds=2 --port=0` | Passed (live UDP loopback self-test passed across 2 rooms) |
| `zig build -Dnet=false` + `YTEST_ONLY='Net:' zig build test-unit -Dnet=false` + `zig build test-net -Dnet=false -Daccessibility=false` | Passed (exit 0; extended ELF symbol checks clean) |
| `zig build -Dtarget=x86_64-windows` & `-Dui=none` | Passed (exit 0) |
| `zig build -Dtarget=aarch64-linux-android` & `-Dopenxr=true` | Passed (exit 0) |
| `zig build -Dtarget=wasm32-emscripten` & `-Dnet=false` (`app.js` 554 KB, `app.wasm` 35 MB, 0 `net_interest_is_available` refs) | Passed (exit 0) |
| `zig build memory-library` | Passed (exit 0) |

---

### Step 7 — Repeatable Worlds: CoW Snapshots, Cross-Platform Sim Math/PRNG, Double-Tick Checker & Forbidden-Call Guard

Added copy-on-write `YWORLD` snapshots with pooled metadata blobs and Debug integrity hashing, pure-C cross-platform simulation math (`ysim_math`) + per-`YWORLD` PCG32 PRNG (`YSIM_RNG`), a Debug forbidden-call guard hooked into clock/random APIs, `SCENE_PHYSICS` snapshot/restore/hash hooks, canonical property-aware world hashing (`yworld_hash`), and a run-each-tick-twice determinism checker (`YWORLD_DET_CHECKER`) with thread-count alternation.

- **Pure-C simulation math, PRNG & Debug forbidden-call guard ([ysim_math.h](../engine/src/math/ysim_math.h), [ysim_math.c](../engine/src/math/ysim_math.c)):**
  - `#pragma STDC FP_CONTRACT OFF`, zero `<math.h>` libm transcendentals, strict-aliasing-safe `memcpy` bit casts, and canonical quiet NaN (`0x7FC00000U` / `0x7FF8000000000000ULL`) and `-0.0 -> +0.0` outputs across `ysim_abs`, `floor`, `ceil`, `trunc`, `round`, `fmod` (exact binary long division), `sqrt` (exact integer-bit IEEE-754 round-to-nearest-even), `sincos`/`sin`/`cos`/`tan` (Cody-Waite 3-term split for `|x| <= 2^19`, 320-bit Payne-Hanek `2/pi` reduction for `|x| > 2^19`), `atan`/`atan2`/`asin`/`acos`, `exp2`/`exp`/`log2`/`log`/`pow`, `ysim_vec3_normalize`, `ysim_quat_from_axis_angle`, and `ysim_quat_slerp`.
  - Per-world deterministic **PCG-XSH-RR-32** PRNG (`YSIM_RNG`), stored directly inside `YWORLD` and snapshotted/restored automatically (`yworld_rng_{seed,state,state_set}`, `yworld_rand_{u32,range_i32,f32,range_f32}`).
  - Debug forbidden-call guard (`_DEBUG || YMEMORY_DEBUG`, no-op in Release) using atomic global depth (covering parallel workers) and `_Thread_local` suspend depth. Hooked into `yrandom`, `yrandom_in_range`, `fyrandom`, `fyrandom_in_range` ([ymath.c](../engine/src/math/ymath.c)), `clock_start`/`clock_update` ([clock.c](../engine/src/core/clock.c)), and `platform_get_absolute_time()` (all 5 platforms + `test/scene/engine_mock.c`), with suspend/resume around internal profiling in [thread_profiler.c](../engine/src/core/thread_profiler.c).
  - Enabled `-ffp-contract=off` uniformly across `engine_flags`, `addScheduleProgram`, `addDeterminismProgram`, `addSceneProgram`, and TSan builds in [build.zig](../build.zig).
- **Copy-on-write chunks & TSan-clean parallel detach ([yecs.h](../engine/src/scene/yecs.h), [yecs.c](../engine/src/scene/yecs.c), [yworld.h](../engine/src/scene/yworld.h), [yworld.c](../engine/src/scene/yworld.c), [yworld_jobs.c](../engine/src/scene/yworld_jobs.c), [plugin_schedule.c](../engine/src/core/plugin_schedule.c)):**
  - Added 64-byte aligned `ECS_CHUNK_HEADER` (`STATIC_ASSERT(sizeof == 64)`) holding `refcount`, `chunk_size`, monotonic `version`, `debug_hash`, `dirty_flag`, and `next_free` before every chunk payload.
  - Added `slot_version`, `chunk_version_seq`, and `tag_versions[]` on `ECS_STORAGE`, plus `ecs_chunk_{alloc,retain,release,release_with_allocator,prepare_write,prewarm}` and `ecs_storage_detach_shared_chunks`.
  - Added read-only `yworld_get_const` and `yquery_column_const` (never trigger CoW or dirty chunks); mutable `yworld_get`, `yquery_column`, `values_add`, `ecs_row_add`, `row_fill`, and `components_cut` detach shared chunks before mutating.
  - Parallel queries (`yworld_query_parallel`) and schedule stages (`yworld_schedule_begin_writes` from `plugin_schedule.c`) pre-detach shared chunks and mark `dirty_flag = 1` on the **launcher thread** before dispatching workers — zero concurrent writes to `ECS_CHUNK_HEADER` (TSan-clean by construction).
  - Added `job_system_set_force_single_threaded` ([job_system.h](../engine/src/systems/job_system.h), [job_system.c](../engine/src/systems/job_system.c)) to toggle 1T vs NT execution without destroying worker threads.
- **CoW snapshot ring, per-component hash & double-tick checker ([yworld_snapshot.h](../engine/src/scene/yworld_snapshot.h), [yworld_snapshot.c](../engine/src/scene/yworld_snapshot.c)):**
  - Fixed-capacity `YWORLD_SNAPSHOT_RING` with refcounted pooled `YWORLD_SNAP_BLOB`s for slot pages & sparse tag bitsets (zero steady-state heap allocations on ring wrap-around), per-archetype chunk retention, `YWORLD_SNAP_COMP_EXCLUDE` / `YWORLD_SNAP_COMP_CUSTOM` policies (with `on_post_restore` fixups and one-time Debug warning for components with `drop()` and no `YSTRUCT_DESC`), external subsystem hooks (`YWORLD_SNAPSHOT_HOOK`), and Debug per-chunk FNV-1a integrity verification (`yworld_snapshot_ring_verify_integrity`).
  - Canonical property-aware `yworld_hash` & `yworld_hash_diff` (read-only, never triggers CoW; skips padding/excluded components, canonicalizes floats/bools/strings/lists, folds RNG, alive entities, sparse tags, and live external hook state).
  - `YWORLD_DET_CHECKER` runs each tick twice from the same snapshot (optionally alternating NT vs forced 1T) and pinpoints the exact tick, divergence kind (`RNG`, `ENTITY_SET`, `SPARSE_TAG`, `COMPONENT_PROPERTY`, `COMPONENT_BYTES`, `EXTERNAL`), entity handle, component name, and nested property path (e.g. `health`, `stats.mana`, `worker_id`).
- **`SCENE_PHYSICS` snapshot integration ([scene_physics.h](../engine/src/scene/scene_physics.h), [scene_physics.c](../engine/src/scene/scene_physics.c)):**
  - Added `scene_physics_snapshot_{save,restore,hash,hook}` with `"YSP1"` binary layout, pre-validation before mutating state, full body/character/list/pair/event restoration, and underlying `yphysics_world_snapshot_{save,restore,hash}` integration.
- **Cross-architecture determinism probe ([cross_arch_probe.c](../test/determinism/cross_arch_probe.c)):**

| Architecture / Runtime | `math_hash` | `rng_hash` | `world_hash` | `combined_hash` | Replay |
|---|---|---|---|---|---|
| `x86_64` (Linux native) | `7a32620a7943cf3f` | `3e3328a8c030c344` | `9f8e607627653687` | `d22c21a41a731617` | `1` |
| `ARM64` (`aarch64-linux-musl` via `qemu-aarch64`) | `7a32620a7943cf3f` | `3e3328a8c030c344` | `9f8e607627653687` | `d22c21a41a731617` | `1` |
| `wasm32-wasi` (Node.js `22.16.0`) | `7a32620a7943cf3f` | `3e3328a8c030c344` | `9f8e607627653687` | `d22c21a41a731617` | `1` |

  Golden hash `0x7a32620a7943cf3fULL` is locked into `test_ysim_math_accuracy_and_edges` in [yworld_snapshot_tests.c](../test/src/scene/yworld_snapshot_tests.c).
- **10,000-entity CoW snapshot benchmark (`zig build snapshot-benchmark`, [snapshot_benchmark.c](../test/scene/snapshot_benchmark.c), 64-slot ring, ReleaseFast):**

| Workload | Dirty Chunks | Delta / Snapshot | Ring Memory | Save (med / p99) | Restore (med) | Hash (med) | Steady Allocs |
|---|---:|---:|---:|---:|---:|---:|---:|
| `0% dirty` | 0 / 25 | 120.0 KiB\* | 7.89 MiB | 6.3 / 11.3 µs | 3.8 µs | 480.2 µs | `0` |
| `1% clustered` | 1 / 25 | 136.1 KiB | 8.88 MiB | 5.7 / 18.5 µs | 3.8 µs | 475.1 µs | `0` |
| `1% scattered` | 25 / 25 | 521.6 KiB | 32.60 MiB | 11.5 / 79.8 µs | 3.8 µs | 492.2 µs | `0` |
| `10% clustered` | 3 / 25 | 168.2 KiB | 10.86 MiB | 9.6 / 25.4 µs | 3.8 µs | 497.8 µs | `0` |
| `10% scattered` | 25 / 25 | 521.6 KiB | 32.60 MiB | 11.1 / 79.7 µs | 3.8 µs | 494.1 µs | `0` |
| `100% dirty` | 25 / 25 | 521.6 KiB | 32.60 MiB | 11.0 / 67.3 µs | 3.8 µs | 496.1 µs | `0` |

  \*The benchmark calls `yworld_snapshot_ring_restore` every iteration, which bumps `slot_version` and copies slot page metadata (120 KiB); in forward play with no restore/spawn, `0% dirty` copies `0.0 KiB` (asserted in `test_cow_snapshot_sharing_and_zero_allocs`).
- **Bugs caught & fixed during Step 7:**
  - `ysim_sqrt_f64_pos` shifted `m << 1` before the 54-iteration digit-by-digit loop, dropping bit 54 on odd exponents (off by √2 in `asin`/`acos`); fixed to `u64 src = m;`.
  - `yworld_snapshot_ring_save` only checked `!hook->save(...)`, missing size-query hooks like `scene_physics_snapshot_save` that return `true` when `out_buffer == NULL`; fixed to also trigger buffer growth on `(needed > 0 && (!eb->data || needed > eb->capacity))`.
  - `yworld_hash` hashed the previously saved snapshot blob instead of live external hook state when `hook->hash == NULL`; fixed to invoke `hook->save` into a 1,024 B stack buffer (with allocator fallback).
  - `ecs_chunk_prewarm` released each chunk back onto `storage->free_chunks` inside the loop so subsequent iterations reused the same single chunk; fixed to batch all `count` chunks into a linked list before pushing to `free_chunks`.
  - Removed 6 duplicate math stub functions (`yabs`/`ysqrt`/`ysin`/`ycos`/`ytan`/`yacos`) from `test/scene/engine_mock.c` so standalone targets link `engine/src/math/ymath.c` directly.
- **API docs regenerated:** `zig build docs` updated [world.md](scripting/reference/world.md) and [physics.md](scripting/reference/physics.md) (`zig build test-docs` passing).

**Verified (2026-12-30):**

| Suite / Build | Result |
|---|---|
| `zig build test-scene` (64-bit, Debug, no-threads × 2, 32-bit × 2) | **101/101, 103/103, 100/100, 102/102, 101/101, 103/103** |
| `zig build test-determinism` (ReleaseSafe, Debug, no-threads × 2) | **8/8, 10/10, 7/7, 9/9** (catches thread-count `worker_id` bug) |
| `zig build test-scene-physics` (ReleaseSafe, Debug, no-threads × 2, `none`) | **26/26 × 4, 2/2** (incl. `snapshot_rollback_bit_exact` + double-tick checker) |
| `zig build test-physics` (4 variants + `none`), `test-schedule` (4 variants), `test-net` (5 variants) | **36/36 × 4 + 2/2**, **10/10 × 4**, **57/57+** |
| `zig build snapshot-benchmark` (ReleaseFast, standalone) | Passed (`allocs=0 ok=1` across all 6 cases) |
| `zig build test-tsan` (all suites incl. `scene_test_tsan`, `determinism_test_tsan`, `scene_physics_test_tsan`, `schedule_test_tsan`, `net_test_tsan`) | Passed (exit 0, 0 warnings, 0 data races) |
| `zig build test -Dui=ywmaa,imgui` (4 unit parts + suites) | All **845 passed, 0 failed, 1 skipped** (`240 + 215 + 208 + 182`); `test-docs` passed after `zig build docs` |
| `zig build -Dnet=false`, `-Dphysics=none`, `memory-library` | Passed (exit 0) |
| `zig build -Dtarget=x86_64-windows`, `wasm32-emscripten`, `aarch64-linux-android`, `aarch64-linux-android -Dopenxr=true` | Passed (exit 0) |
