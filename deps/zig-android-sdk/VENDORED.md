# Vendored zig-android-sdk

Upstream: https://github.com/silbinarywolf/zig-android-sdk
Commit:   24de0c1a610efd26092e64b141564b7cf7437a39 (2026-10-06)

Vendored because upstream's Zig 0.17 support was unfinished at that commit
(`@compileError("TODO ...")` in DirectoryFileInput and D8Glob). Local changes,
all behind the existing Zig version checks so Zig 0.16 behaves as upstream:

- DirectoryFileInput: on Zig 0.17+, walk source directories at configure time
  and add each file as a Run input, so aapt2 re-runs when an asset changes.
  Each walked directory is a configure dependency, so adding or removing a
  file reconfigures instead of reusing the cached file list.
- Apk (D8): on Zig 0.17+, pack the javac output directory into one jar with
  the JDK `jar` tool and pass that to d8, instead of globbing *.class files in
  a custom make step.
- Apk: handle the `LazyPath.relative` variant added in Zig 0.17.
- tools (libc paths file): on Zig 0.17+, write `cc_dir` (required for Linux
  targets, Android included; the NDK keeps crtbegin/crtend next to crt1.o) and
  `darwin_sdk_dir`.

Drop this copy and go back to a URL dependency in build.zig.zon once upstream
supports Zig 0.17.
