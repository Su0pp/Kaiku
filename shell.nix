# nix-shell: everything for building Kaiku and running its tests by hand (cmake -S . -B build -G Ninja ...).
# `nix-shell packaging/nix/android-shell.nix` is the one for the Android app.
{
  pkgs ? import <nixpkgs> { },
}:

let
  qt = [
    pkgs.qt6.qtbase
    pkgs.qt6.qtdeclarative
    pkgs.qt6.qtsvg
    pkgs.qt6.qtwayland
  ];
in
pkgs.mkShell {
  inputsFrom = [ (pkgs.callPackage ./packaging/nix/package.nix { }) ];
  packages = [
    pkgs.ffmpeg
    pkgs.yt-dlp
    pkgs.chromaprint
    pkgs.dbus
    pkgs.glib
    (pkgs.python3.withPackages (p: [ p.mutagen ]))
  ];

  # An installed Kaiku has a wrapper that says where Qt's plugins and QML modules are; build/kaiku has none.
  QT_PLUGIN_PATH = pkgs.lib.makeSearchPath pkgs.qt6.qtbase.qtPluginPrefix qt;
  QML_IMPORT_PATH = pkgs.lib.makeSearchPath pkgs.qt6.qtbase.qtQmlPrefix qt;
}
