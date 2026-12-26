# This nix file was made for Nix OS because I use it as my main, but it can be a guide for the required dependecies.
let
  unstable = import (fetchTarball https://nixos.org/channels/nixos-unstable/nixexprs.tar.xz) { };
in
{ pkgs ? (import <nixpkgs> {}) }:
with pkgs;
  mkShell {
  packages = [ #These are only specific to NixOS because it doesn't provide it at runtime
    #X11
    #xorg.libX11
    #xorg.libxcb
    #xorg.libXi
    #libxkbcommon

    #Wayland
    #wayland #libwayland-client
    #wayland-scanner
    #libdecor

    #Vulkan
    vulkan-loader
    vulkan-validation-layers
    vulkan-tools        # vulkaninfo

    renderdoc           # Graphics debugger
    #tracy               # Graphics profiler
    vulkan-tools-lunarg # vkconfig

    #OpenXR (VR, run with --xr). The runtime comes from your system (SteamVR, Monado, ...).
    openxr-loader
    monado # simulates a headset, for `zig build pictures`
    gdb # Debugger for vs code

    clang-tools
  ];

  buildInputs = with pkgs; [ # Required packages for build
    unstable.zig_0_17 # pinned: bump with build.zig.zon minimum_zig_version

    # For Android, only required when building for Android
    jdk17
    unstable.sdkmanager
  ];

  #These are only specific to NixOS because it doesn't provide it at runtime
  LD_LIBRARY_PATH = "${pkgs.wayland}/lib:${pkgs.libxkbcommon}/lib:${pkgs.libx11}/lib:${pkgs.libxcb}/lib:${pkgs.libxi}/lib:${pkgs.dbus.lib}/lib:${pkgs.libpulseaudio}/lib:${pkgs.alsa-lib}/lib:${vulkan-loader}/lib:${vulkan-validation-layers}/lib:${openxr-loader}/lib";

  # Android SDK build-tools (zipalign, aapt2) need their bundled libc++, otherwise nix-ld's
  # libc++.so (a linker script) is picked up and they fail with "file too short".
  # Keep the version in sync with build_tools_version in build.zig.
  shellHook = ''
    if [ -n "$ANDROID_HOME" ]; then
      export LD_LIBRARY_PATH="$ANDROID_HOME/build-tools/35.0.0/lib64:$LD_LIBRARY_PATH"
    fi
  '';
}
