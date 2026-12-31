# nix-build: builds Kaiku with the nixpkgs of your system. The result is in ./result
{
  pkgs ? import <nixpkgs> { },
}:

pkgs.callPackage ./packaging/nix/package.nix { }
