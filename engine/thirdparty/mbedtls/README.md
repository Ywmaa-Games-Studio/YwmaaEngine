# Vendored mbedTLS

- **Version:** 3.6.8 LTS
- **Upstream:** https://github.com/Mbed-TLS/mbedtls/releases/tag/mbedtls-3.6.8
- **Tarball:** `mbedtls-3.6.8.tar.bz2`
- **Tarball SHA-256:** `bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b`
- **License:** Apache-2.0 OR GPL-2.0-or-later (see `LICENSE`)

Only the minimal C library sources and public headers (`include/mbedtls/`, `include/psa/`, `library/*.{c,h}`) are vendored here. Tests, programs, docs, scripts, framework, and optional 3rdparty drivers (`everest`, `p256-m`) are excluded.

Engine configuration lives in `ywmaa_mbedtls_config.h` (passed via `-DMBEDTLS_USER_CONFIG_FILE="ywmaa_mbedtls_config.h"`) and `threading_alt.h`. Built with `-w -fvisibility=hidden -fno-sanitize=undefined` and completely excluded under `-Dnet=false` / `YPLATFORM_NONE`.
