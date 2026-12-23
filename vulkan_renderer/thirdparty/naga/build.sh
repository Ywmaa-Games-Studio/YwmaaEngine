#!/usr/bin/env bash
# Rebuilds the prebuilt libraries in bin/. Only needed after changing src/lib.rs or the naga version.
# Static libraries need no linker for the target, so every platform builds from one machine.
# Needs rustup and a C compiler, on NixOS: nix-shell -p rustup gcc --run ./build.sh
set -euo pipefail
cd "$(dirname "$0")"
declare -A targets=(
    [linux-x86_64]=x86_64-unknown-linux-gnu
    [linux-aarch64]=aarch64-unknown-linux-gnu
    [windows-x86_64]=x86_64-pc-windows-gnu
    [macos-x86_64]=x86_64-apple-darwin
    [macos-aarch64]=aarch64-apple-darwin
    [android-aarch64]=aarch64-linux-android
    [android-armv7]=armv7-linux-androideabi
)
toolchain=1.95.0
export CARGO_TARGET_DIR="${CARGO_TARGET_DIR:-$(mktemp -d)}"
rustup toolchain install "$toolchain" --profile minimal
rustup target add --toolchain "$toolchain" "${targets[@]}"
for name in "${!targets[@]}"; do
    cargo "+$toolchain" build --release --locked --target "${targets[$name]}"
    mkdir -p "bin/$name"
    cp "$CARGO_TARGET_DIR/${targets[$name]}/release/libynaga.a" "bin/$name/libynaga.a"
done
ls -l bin/*
