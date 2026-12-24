# AccessKit (screen readers on desktop)

[accesskit-c](https://github.com/AccessKit/accesskit-c) 0.24.0 (MIT / Apache-2.0, parts from Chromium under its BSD license) tells the system's screen reader what is in the UI: AT-SPI on Linux, UI Automation on Windows. Only `engine/src/platform/platform_access.c` uses it.

- `include/accesskit.h`: its C API.
- `bin/`: prebuilt and trimmed. Building the engine needs no Rust and no download.
- `trim.sh`: makes `bin/` from a release. Run it after calling another AccessKit function on Linux, or for a new version.

Leave it out of a build with `-Daccessibility=false`. Other platforms build without it.
