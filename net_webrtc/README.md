# net_webrtc

Optional native WebRTC DataChannel plugin powered by [libdatachannel](https://github.com/paullouisageneau/libdatachannel) behind the engine's pure-C `NET_WEBRTC_PLUGIN` interface ([net_webrtc_plugin.h](../engine/src/net/net_webrtc_plugin.h)). Default builds (`-Dwebrtc=false`) never compile, link, or touch anything in this directory.

## Vendored Third-Party Sources (`thirdparty/`)

| Library | Version / Commit | Tarball SHA-256 | License |
|---|---|---|---|
| `libdatachannel` | `v0.25.0` | `319a49bce81255bbac4ee28d1e3a8e12b1466030705319de4a4ed566541dc34a` | MPL-2.0 |
| `libjuice` | `9924b454794e00237192c799b7d07d9c7b00af2e` | `fae77ffe265e7d0634d70b19fe4d1b19de7268a2f89b48691a49768095f00338` | MPL-2.0 |
| `usrsctp` | `6a768c4618ca2442cfda21064075f84ff94c1863` | `ffa7076ee8b93d10a7048af9a45be38bf45f3b05cecfa4334c087120898be1ed` | BSD-3-Clause |
| `plog` | `94899e0b926ac1b0f4750bfbd495167b4a6ae9ef` | `92a08bce559b5f28aa88d3fd9071567414b9f43a83fe2a05a6dd14f1da536072` | MIT |

**Reused (not duplicated):** DTLS/X509/PSA crypto reuses `engine/thirdparty/mbedtls/library/*.c` (3.6.8 LTS), compiled separately into a hidden-visibility `mbedtls_webrtc` static library with `src/ywmaa_mbedtls_webrtc_config.h` and `src/threading_alt.h` ONLY when `-Dwebrtc=true`.

## Excluded Files

- `libdatachannel`: tests, examples, cmake, deps, docs, media/RTP/SRTP sources, and WebSocket/HTTP sources (`RTC_ENABLE_MEDIA=0`, `RTC_ENABLE_WEBSOCKET=0`, `USE_MBEDTLS=1`, `USE_NICE=0`).
- `libjuice`: test, fuzzer, cmake.
- `usrsctp`: programs, fuzzer, cmake.
- `plog`: samples, test.

## Visibility & Flags

- Third-party C/C++ files compile with `-w -fvisibility=hidden -fno-sanitize=undefined`.
- `src/net_webrtc_plugin_main.cpp` compiles with `-DYEXPORT -Wall -Werror` and exports only `net_webrtc_create`.
- `libjuice` enables `JUICE_ENABLE_LOCALHOST_ADDRESS=1` so offline localhost tests can connect over loopback without external STUN/TURN servers.
