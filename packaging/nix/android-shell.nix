# nix-shell packaging/nix/android-shell.nix: a shell for tools/android-build.sh on NixOS.
#
# Qt's Android kit, the Android SDK and the NDK are ready-made programs that expect a usual Linux with /usr and /lib,
# which NixOS does not have. This shell looks like one. Install Qt (the Android kit and "Desktop") with Qt's online
# installer and the SDK with sdkmanager, both from inside this shell, into ~/Qt and ~/Android/Sdk.
{
  pkgs ? import <nixpkgs> { },
}:

let
  fhs = pkgs.buildFHSEnv {
    name = "kaiku-android";
    targetPkgs =
      p: with p; [
        cmake
        ninja
        gcc
        gnumake
        python3
        git
        curl
        unzip
        which
        procps
        jdk21
        android-tools # adb
        # what the programs of Qt (and its installer), the SDK and the NDK are linked with
        zlib
        zstd
        glib
        dbus
        openssl
        krb5
        icu
        pcre2
        libGL
        libxkbcommon
        fontconfig
        freetype
        libx11
        libxcb
        libxcb-util
        libxcb-image
        libxcb-keysyms
        libxcb-render-util
        libxcb-wm
        libxcb-cursor
      ];
    profile = ''
      export JAVA_HOME=${pkgs.jdk21.home}
    '';
    runScript = "bash";
  };
in
# .env can only be entered (nix-shell, nix develop); .fhs is the same as a program, which can be built and run (nix.yml)
fhs.env // { inherit fhs; }
