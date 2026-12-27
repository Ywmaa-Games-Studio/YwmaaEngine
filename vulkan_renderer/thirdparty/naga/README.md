# naga (WGSL to SPIR-V)

The Vulkan renderer compiles WGSL shaders with [naga](https://github.com/gfx-rs/wgpu/tree/trunk/naga) 29.0.1 (MIT / Apache-2.0), the shader compiler inside wgpu. The WebGPU renderer reads the same `.wgsl` files directly.

- `include/ynaga.h`: the C API the engine calls.
- `src/`: that API, in Rust. `layout.rs` fixes naga output that strict Vulkan validation rejects.
- `bin/`: prebuilt static libraries. Building the engine needs no Rust.

## Rebuilding `bin/`

The SPIR-V that is kept in `.ywmaa/cache/shaders` belongs to the library that made it: the build puts a hash of the file into the renderer, so nothing has to be deleted after an update.

Only needed after changing `src/` or the naga version in `Cargo.toml`. It builds every platform from one machine:

```sh
nix-shell -p rustup gcc --run ./build.sh   # or ./build.sh with rustup and a C compiler installed
```

## Writing shaders for both renderers

- Entry points are `vs_main` and `fs_main`.
- Bind groups follow the shader's `.shadercfg`: global uniforms, then instance/local uniforms, then one `sampler` + `texture` pair per sampler uniform, in declaration order. The Vulkan renderer maps them to its descriptor sets by itself.
- Local uniforms (`model`) are push constants on Vulkan. Use `#ifdef VULKAN` / `#else` / `#endif`, as in `assets/shaders/shadow.wgsl`. Defined names are `WEBGPU`, `VULKAN`, and `VULKAN` + `MDI` for Vulkan's bindless multi-draw pipelines. Engine shaders also have variants with more names, such as `CUTOUT`, `DOUBLE_SIDED`, `MULTIVIEW` and `MATERIAL`, and `#define NAME` in a shader sets one from its line on (`MOVES` for materials with a `vertex()`). These are the only directives supported (`engine/src/renderer/shader_preprocessor.h`).
- `select()` evaluates both values. Use `if` when they sample textures.
