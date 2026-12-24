# To try typing Chinese without installing an input method: `nix-shell input_method.nix` runs Fcitx 5
# with Pinyin until Ctrl+C. It works for the whole Wayland desktop meanwhile, and its settings are in
# a temporary folder. Ctrl+Space switches between English and Pinyin. X11 programs need XMODIFIERS=@im=fcitx.
{ pkgs ? (import <nixpkgs> {}) }:
pkgs.mkShell {
  packages = [ (pkgs.qt6Packages.fcitx5-with-addons.override { addons = [ pkgs.qt6Packages.fcitx5-chinese-addons ]; }) ];

  shellHook = ''
    settings="$NIX_BUILD_TOP/settings"  # nix-shell deletes this folder at the end
    mkdir -p "$settings/fcitx5/conf"
    cat > "$settings/fcitx5/profile" <<END
    [Groups/0]
    Name=Default
    Default Layout=us
    DefaultIM=pinyin

    [Groups/0/Items/0]
    Name=keyboard-us

    [Groups/0/Items/1]
    Name=pinyin

    [GroupOrder]
    0=Default
    END
    # Nothing that is typed goes to the internet.
    echo "CloudPinyinEnabled=False" > "$settings/fcitx5/conf/pinyin.conf"
    echo "Fcitx 5 is running. Ctrl+Space switches to Pinyin and back, Ctrl+C here stops it."
    XDG_CONFIG_HOME="$settings" XDG_DATA_HOME="$settings/data" fcitx5 --disable=cloudpinyin > "$settings/log" 2>&1
    exit
  '';
}
