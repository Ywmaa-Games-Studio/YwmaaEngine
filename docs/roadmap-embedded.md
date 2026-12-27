# Embedded & Microcontrollers Roadmap

How YwmaaEngine targets **constrained hardware** in two tiers — **Tier 1 bare-metal / RTOS microcontrollers** (STM32 Cortex-M7/M4, ESP32-S3/RISC-V, RP2040/RP2350) and **Tier 2 Linux single-board computers** (Raspberry Pi, NVIDIA Jetson, industrial ARM panels) — with zero `malloc`, deterministic memory, and instant UI dashboards.

**After each finished step:** update this file (remove the finished step, record results in `docs/embedded-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## What's already in place (measured)

- **`libywmaa_memory.a` (`ReleaseSmall`, `YPLATFORM_NONE` + `-DYMEMORY_NO_THREADS`):** **58,540 B** on Cortex-M7 and **72,908 B** on RISC-V 32, with **0** `ymutex_*`, `platform_allocate`, `platform_free`, `pthread_*`, or `__atomic_*` references.
- **`libywmaa_ui_standalone.a` + `ui_paint_software.h`:** strip-based software painter (RGB565 both byte orders, RGBA, grey, 1-bit monochrome) sending only dirty rectangles; **font-in-program** C files (`zig build ui-font`) and **language-in-C** tables (`zig build language`). A 32-bit settings panel fits in **41–60 KiB** RAM on TLSF (`memory_system_lock` / `ui_memory_lock` = 0 allocations after boot).
- **Headless core seam:** `render_scene_create(attach_gpu = false)` and `YWORLD` run without a window, display server, or GPU.

## Architecture

```text
Tier 1 — Bare-Metal / RTOS Microcontrollers (STM32 · ESP32-S3 · RISC-V · RP2040/RP2350)
  ├── MCU Micro-Core (`zig build micro-core`, static, zero OS, zero malloc, zero threads)
  │     ymath · transform · ring_queue · pool_allocator · tlsf/yheap · memory_system_lock
  ├── Standalone UI (`libywmaa_ui_standalone.a` + `ui_paint_software.h` strip painter)
  │     font-in-program · language-in-C · dirty-rect RGB565/RGBA/grey/1-bit flush
  └── YHAL Board Support Vtables (tiny C driver contract implemented per board/MCU)
        display (SPI/DPI/DMA double-buffered strips) · touch/encoder/buttons
        monotonic timer · GPIO/I2C/SPI/UART/CAN · flash KV config store

Tier 2 — Linux SBCs (Raspberry Pi · NVIDIA Jetson · Industrial ARM)
  ├── Full or headless engine (`attach_gpu = false`, optional GPU or software-painted UI)
  ├── Direct display (`DRM/KMS` + `libinput` — zero X11/Wayland compositor needed)
  └── Linux Hardware Buses (`gpiod` · `/dev/i2c-*` · `/dev/spidev*` · `SocketCAN`)
        → feeds directly into robotics control (roadmap-robotics.md) & HMI panels
```

## Constraints

- **Zero `malloc`, zero threads, zero atomics on Tier 1:** Verified in CI via `nm -u` symbol checks on Cortex-M7 and RISC-V 32 `ReleaseSmall` archives plus 32-bit 64 KiB memory tests.
- **Lock-after-init:** `memory_system_lock(true)` and `ui_memory_lock(true)` guarantee deterministic bounded RAM with zero runtime fragmentation or OOM surprises.
- **Strict flash & RAM budgets:** Every new micro-core or embedded UI change records archive size and peak 32-bit panel RAM.
- **Clean `YPLATFORM_NONE` builds:** No OS headers, stdio file access, or dynamic library loading required on Tier 1.
- **Opt-in everything:** Physics, Audio, Networking, AI/ML, and 3D rendering compile out cleanly on embedded targets.

## Steps

Each step fits roughly one session.

### 1. MCU Micro-Core Static Library (`zig build micro-core`)
- **Scope:** Bundle the freestanding core utilities (`ymath`, `transform`, `ring_queue`, `pool_allocator`, `tlsf`, `yheap`, `linear_allocator`, `memory_system_lock`, optional logging sink) into a single `libywmaa_micro.a` build target alongside `libywmaa_ui_standalone.a`. Add automated CI symbol checks and flash-size regression budgets for Cortex-M7 and RISC-V 32.
- **Files:** `engine/src/micro/`, `build.zig`, freestanding test script.
- **Watch out:** Keep `float` vs `double` clean for single-precision Cortex-M4F/M7 FPUs; add optional fixed-point helpers for no-FPU MCUs.
- **Done when:** `zig build micro-core` emits Cortex-M7 and RISC-V 32 `ReleaseSmall` archives with zero OS/mutex/atomic/malloc references and documented byte sizes.

### 2. Thin Hardware Abstraction Layer (`YHAL`)
- **Scope:** Define minimal pure-C `YHAL` vtables for display strip flush (sync & async DMA double-buffered strips), pointer/touch/rotary-encoder/hardware-button input, monotonic us/ms clock, and bus handles (`GPIO`, `I2C`, `SPI`, `UART`, `CAN`), plus a desktop simulator backend reusing `zig build ui-window` for driverless development.
- **Files:** `engine/src/hal/{yhal,yhal_display,yhal_input,yhal_bus}.h`, `hal_sim/`.
- **Watch out:** Keep structs tiny and zero-alloc; never block inside DMA flush callbacks when a board supports double buffering.
- **Done when:** The existing `ui-window` software-painter demo drives a simulated 320×240 RGB565 panel and rotary encoder exclusively through `YHAL`.

### 3. First Real Silicon Bring-Up (STM32 Cortex-M7, ESP32-S3, or RP2350)
- **Scope:** Port `YHAL` to one concrete dev board (SPI/DPI display + touch or buttons), run the 320×240 settings/dashboard UI using `ui_paint_software.h` + font-in-program, and measure real flash usage, static RAM, full-screen FPS, partial dirty-rect FPS, and DMA strip transfer time.
- **Files:** `samples/mcu_demo/`, board-specific `yhal_board.c`, hardware measurements in `docs/embedded-history.md`.
- **Watch out:** Verify RGB565 byte order matches the panel controller (already supported by `ui_paint_software.h`) and tune strip height to balance SRAM vs. SPI throughput.
- **Done when:** Smooth interactive UI runs on real hardware with zero runtime allocations and recorded flash/RAM/FPS numbers.

### 4. RTOS Glue & Event-Driven Low-Power Sleep
- **Scope:** Add thin optional RTOS adapter stubs (FreeRTOS / Zephyr tick, sleep, and optional ISR-safe event queue feeding `YHAL` input) and event-driven UI idle sleep (wake only on touch, button, timer, or CAN/UART interrupt) for battery-powered handhelds and wearables.
- **Files:** `engine/src/hal/rtos/`.
- **Done when:** An idle dashboard sleeps cleanly with zero wasted redraws and wakes within one tick on touch or incoming bus events.

### 5. Flash KV Storage & Binary Telemetry Bridge
- **Scope:** Implement a tiny wear-aware power-loss-safe key-value store over raw flash/EEPROM (fixed-size caller buffer) and a compact binary telemetry/command framing protocol over UART/CAN/BLE/Wi-Fi so the Desktop Editor or Companion App can inspect sensors, tweak live parameters, and stream memory stats.
- **Files:** `engine/src/hal/yhal_kv.{h,c}`, `engine/src/hal/yhal_telemetry.{h,c}`, tests.
- **Done when:** Power-cycle simulation tests prove zero corruption on interrupted KV writes, and desktop receives live sensor/memory telemetry over serial/loopback.

### 6. Linux SBC Direct Display (`DRM/KMS` + `libinput`)
- **Scope:** Add a compositor-free Linux backend rendering directly to `/dev/dri/card*` via `DRM/KMS` (with GBM/EGL or Vulkan display/WSI, or software-painted framebuffer fallback) and reading touch/keyboard/mouse via `libinput` — zero X11 or Wayland overhead on kiosks, Raspberry Pi, and Jetson devices.
- **Files:** `engine/src/platform/linux/platform_drm.c`, `build.zig`.
- **Done when:** A kiosk/dashboard app boots directly from Linux TTY into `DRM/KMS` with working touch input and clean shutdown/VT restore.
- **Keep open for later:** a [desktop environment](roadmap-desktop.md) could use the same backend, unless it takes the one of wlroots. So don't assume one screen, one program or a fixed mode, and keep the device, its outputs and its input seats in separate structs, without globals.

### 7. Linux SBC Hardware Bus Layer (`gpiod`, I2C, SPI, SocketCAN)
- **Scope:** Implement `YHAL` bus backends for Linux SBCs (`libgpiod` / `/dev/gpiochip*`, `/dev/i2c-*`, `/dev/spidev*`, `SocketCAN`) so application and robotics control code runs identically on Linux SBCs and MCUs, feeding directly into [roadmap-robotics.md](roadmap-robotics.md).
- **Files:** `engine/src/hal/linux/yhal_linux_bus.c`, tests (mock/loopback `vcan0`).
- **Done when:** Loopback `vcan0` and mock bus tests pass, and one `YHAL` driver reads/writes hardware actuators cleanly on a Pi/Jetson.

## Later / Backlog (Post-v1)

- **QEMU automated MCU CI:** run freestanding Cortex-M / RISC-V binaries in CI automatically on every commit.
- **OTA firmware & UI asset updates:** A/B flash slot swap with CRC/signature verification.
- **Safety-critical profile:** strict MISRA-C subset checks and optional `o1heap` worst-case O(1) proof allocator.
- **E-ink / ePaper partial refresh mode:** fast 1-bit partial LUT updates for ultra-low-power displays.

## Decisions

- **Two-tier Embedded target** (owner, 2026-12-25): Tier 1 bare-metal/RTOS MCUs (Cortex-M7/M4, ESP32-S3/RISC-V, RP2040/RP2350 — zero OS/malloc/threads) and Tier 2 Linux SBCs (Raspberry Pi / Jetson — headless engine, `DRM/KMS`, `gpiod`/I2C/SPI/SocketCAN).
- **Thin `YHAL` C vtables** (owner, 2026-12-25): one tiny hardware contract shared across board bring-up, simulator (`ui-window`), RTOS, Linux SBCs, and Robotics hardware drivers.
