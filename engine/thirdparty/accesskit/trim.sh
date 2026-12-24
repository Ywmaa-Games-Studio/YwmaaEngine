#!/usr/bin/env bash
# Makes bin/ from an unpacked accesskit-c release (https://github.com/AccessKit/accesskit-c/releases):
#   ./trim.sh <folder of the release>
# Linux: one object file with only the functions the engine calls, and no other symbols, so its Rust runtime can't
# mix with naga's. Windows: the library without debug information.
# Needs GNU binutils and LLVM, on NixOS: nix-shell -p binutils-unwrapped llvm --run "./trim.sh <folder>"
set -euo pipefail
release=$(realpath "$1")
cd "$(dirname "$0")"
functions=$(grep -oh "accesskit_[a-z_]*(" ../../src/platform/platform_access.c | tr -d "(" | grep -v windows | sort -u)
work=$(mktemp -d)
trap 'rm -r "$work"' EXIT
ld -r --gc-sections $(printf -- "-u %s " $functions) -o "$work/all.o" "$release/lib/linux/x86_64/static/libaccesskit.a"
mkdir -p bin/linux-x86_64 bin/windows-x86_64
objcopy --strip-debug --strip-unneeded $(printf -- "--keep-global-symbol=%s " $functions) "$work/all.o" bin/linux-x86_64/accesskit.o
cp "$release/lib/windows/x86_64/mingw/static/libaccesskit.a" bin/windows-x86_64/
llvm-strip --strip-debug bin/windows-x86_64/libaccesskit.a
cp "$release/include/accesskit.h" include/
cp "$release/LICENSE-MIT" "$release/LICENSE.chromium" .
ls -l bin/*
