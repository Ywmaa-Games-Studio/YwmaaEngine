# script_wasm

Optional WebAssembly scripting backend powered by [WAMR](https://github.com/bytecodealliance/wasm-micro-runtime) (WebAssembly Micro Runtime, classic pure-C interpreter) on native, Android, and Quest targets. Web builds (`wasm32-emscripten`) never compile or link anything in this directory — they delegate straight to the browser's built-in `WebAssembly` API through [web/script_wasm.js](../web/script_wasm.js). Builds with `-Dscript-wasm=false` compile zero WAMR symbols.

## Vendored Third-Party Sources (`thirdparty/wamr/`)

| Library | Tag | Commit SHA | License |
|---|---|---|---|
| `wasm-micro-runtime` | `WAMR-2.4.6` | `0fa421193212b3fb45c7f59ec53662cc2851fcc7` | Apache-2.0 WITH LLVM-exception |

## Included Minimal Subset

- `LICENSE`
- `core/config.h` (minimal classic-interpreter configuration)
- `core/iwasm/include/` (`wasm_export.h`, `lib_export.h`)
- `core/iwasm/common/` (core runtime, exec env, memory, native registry, `arch/invokeNative_general.c` — zero assembly)
- `core/iwasm/interpreter/` (`wasm.h`, `wasm_loader.{c,h}`, `wasm_runtime.{c,h}`, `wasm_interp.h`, `wasm_interp_classic.c`, `wasm_opcode.h`)
- `core/shared/utils/` (common helpers, hashmap, list, queue, vector, leb128, log, assert)
- `core/shared/mem-alloc/` (`mem_alloc.{c,h}` and `ems/`)
- `core/shared/platform/include/` (`platform_common.h`, `platform_api_vmcore.h`, `platform_api_extension.h`)

Excluded: tests, samples, docs, cmake, AOT, Fast-JIT, LLVM-JIT, WASI, libc-builtin, libc-emcc, debugger, multi-module, shared-memory, thread-mgr, GC, `wasm_c_api.c`, `wasm_interp_fast.c`, `wasm_mini_loader.c`, all assembly `.s`/`.asm` files, and all OS-specific platform directories.

## Local Patch: `#if WASM_ENABLE_FUEL != 0`

Four small guards were added to support exact 64-bit per-call instruction fuel budgets with remaining-fuel readback and an exhaustion flag:
1. `core/iwasm/common/wasm_exec_env.h`: added `fuel_remaining`, `fuel_enabled`, `fuel_exhausted` to `WASMExecEnv`.
2. `core/iwasm/common/wasm_exec_env.c`: added `wasm_runtime_set_fuel`, `wasm_runtime_get_fuel`, `wasm_runtime_is_fuel_exhausted`.
3. `core/iwasm/include/wasm_export.h`: declared those three functions.
4. `core/iwasm/interpreter/wasm_interp_classic.c`: hooked `CHECK_INSTRUCTION_LIMIT()` to decrement `exec_env->fuel_remaining` and trap with `"fuel exhausted"` at zero (covering both computed-goto and switch dispatch paths).

## Platform & Memory Routing

- `src/platform_ywmaa/` routes all WAMR allocations through a thread-local `YHEAP` scope (or engine `ymemory` with `MEMORY_TAG_GAME` for global runtime metadata) using a 16-byte aligned owner-heap header so frees always return to their originating heap.
- Third-party WAMR sources compile with `-w -fvisibility=hidden -fno-sanitize=undefined`.
- `src/platform_ywmaa/wamr_platform_ywmaa.c` and `src/script_wasm_wamr.c` compile with `-Wall -Wpedantic -Werror -Wno-gnu -Wno-missing-braces`.
