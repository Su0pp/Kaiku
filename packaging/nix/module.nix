# NixOS module:
#   programs.kaiku.enable = true;
#   programs.kaiku.openFirewall = true;   # sync, sending music and the remote control between devices
{
  config,
  lib,
  pkgs,
  ...
}:

let
  cfg = config.programs.kaiku;
  port = 47817; # SyncService::kPort
in
{
  options.programs.kaiku = {
    enable = lib.mkEnableOption "Kaiku, a music player for your local library";
    package = lib.mkOption {
      type = lib.types.package;
      default = pkgs.callPackage ./package.nix { };
      defaultText = lib.literalExpression "pkgs.callPackage ./package.nix { }";
      description = "The Kaiku package to install.";
    };
    openFirewall = lib.mkOption {
      type = lib.types.bool;
      default = false;
      description = "Let paired devices in the local network reach Kaiku (port ${toString port}, TCP and UDP).";
    };
  };

  config = lib.mkIf cfg.enable {
    environment.systemPackages = [ cfg.package ];
    networking.firewall = lib.mkIf cfg.openFirewall {
      allowedTCPPorts = [ port ];
      allowedUDPPorts = [ port ];
    };
  };
}
