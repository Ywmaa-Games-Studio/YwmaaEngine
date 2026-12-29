# Sample WebAssembly Gameplay Scripts (C, Zig, Rust)

Each sample implements the exact same `Spinner` gameplay script with identical reflected properties (`speed`, `bob_height`, `enabled`, `label`), lifecycle hooks (`on_create`, `on_fixed_update`, `on_update`, `on_event`, `on_destroy`), and deterministic snapshot hooks, compiling to a standalone `.wasm` module runnable identically on native (WAMR), Android (WAMR), and Web (browser `WebAssembly`).

| Sample | Guest SDK | Language Server Config | Build |
|---|---|---|---|
| `c_spinner/` | `include/ywmaa_wasm.h` | `.clangd` + `.ywmaa/compile_flags.txt` | `zig build` |
| `zig_spinner/` | `zig/ywmaa_wasm.zig` | `build.zig` (`zls`) | `zig build` |
| `rust_spinner/` | `rust/ywmaa_wasm/` | `Cargo.toml` + `.cargo/config.toml` (`rust-analyzer`) | `cargo build --release --target wasm32-unknown-unknown` (or `rustc --target wasm32-unknown-unknown`) |
