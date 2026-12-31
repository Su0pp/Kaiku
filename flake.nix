{
  description = "Kaiku, a music player for your local library";

  # This repository uses SHA-256 git, which Nix cannot read yet. Use the address of GitHub's archive instead of
  # github:Su0pp/Kaiku, and `path:.` (or nix-build / nix-shell) in a clone. See "NixOS" in the README.
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs =
    { self, nixpkgs }:
    let
      systems = [
        "x86_64-linux"
        "aarch64-linux"
      ];
      eachSystem = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});
    in
    {
      packages = eachSystem (pkgs: rec {
        kaiku = pkgs.callPackage ./packaging/nix/package.nix { };
        default = kaiku;
      });

      devShells = eachSystem (
        pkgs:
        {
          default = import ./shell.nix { inherit pkgs; };
        }
        // nixpkgs.lib.optionalAttrs (pkgs.stdenv.hostPlatform.system == "x86_64-linux") {
          android = import ./packaging/nix/android-shell.nix { inherit pkgs; };
        }
      );

      nixosModules.default = import ./packaging/nix/module.nix;
    };
}
