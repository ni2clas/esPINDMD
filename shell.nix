# nixpkgs is pinned, so the pipeline and local builds use the same tools and
# a change in nixos-unstable can't break the build, e.g. a PlatformIO
# dependency that no longer builds. To update, pick a newer revision of
# nixos-unstable that builds the firmware, and get its hash with:
#   nix-prefetch-url --unpack https://github.com/NixOS/nixpkgs/archive/<revision>.tar.gz
{ pkgs ? import (fetchTarball {
    # nixos-unstable of 2026-12-16
    url = "https://github.com/NixOS/nixpkgs/archive/23bf3288d87fd6d46b0f2ef6e7050b770839f5d6.tar.gz";
    sha256 = "0cggrqwjrvj94v1wdg914z9qcs055ikcm8wygdiv11gxyrvbh59p";
  }) {}
}:
pkgs.mkShell {
  # nativeBuildInputs is usually what you want -- tools you need to run
  nativeBuildInputs = with pkgs.buildPackages; [
    doxygen
    gnumake
    libclang
    platformio
  ];
}
