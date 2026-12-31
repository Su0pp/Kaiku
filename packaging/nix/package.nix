# Kaiku for Nix and NixOS. Used by flake.nix, default.nix and the module; see "NixOS" in the README.
{
  lib,
  stdenv,
  cmake,
  ninja,
  pkg-config,
  qt6,
  taglib,
  mpv-unwrapped, # libmpv (the plain `mpv` is a wrapper without the library's headers)
  ffmpeg,
  yt-dlp,
  chromaprint,
}:

stdenv.mkDerivation {
  pname = "kaiku";
  version = "0.1.0";

  # only what the build reads: a build folder or the Android files lying around do not make it build again
  src = lib.fileset.toSource {
    root = ../..;
    fileset = lib.fileset.unions [
      ../../CMakeLists.txt
      ../../README.md
      ../../data
      ../../qml
      ../../src
      ../../third_party
    ];
  };

  nativeBuildInputs = [
    cmake
    ninja
    pkg-config
    qt6.wrapQtAppsHook
  ];

  buildInputs = [
    qt6.qtbase
    qt6.qtdeclarative
    qt6.qtsvg
    qt6.qtwayland
    taglib
    mpv-unwrapped
  ];

  cmakeFlags = [ "-DKAIKU_BUILD_TESTS=OFF" ];

  # The programs for downloads, converting, ReplayGain and fingerprints. A newer one on your own PATH goes first.
  qtWrapperArgs = [
    "--suffix PATH : ${
      lib.makeBinPath [
        ffmpeg
        yt-dlp
        chromaprint
      ]
    }"
  ];

  meta = {
    description = "Music player for your local library";
    homepage = "https://github.com/Su0pp/Kaiku";
    license = lib.licenses.gpl3Plus;
    platforms = lib.platforms.linux;
    mainProgram = "kaiku";
  };
}
