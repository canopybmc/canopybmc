{
  lib,
  modulesPath,
  pkgs,
  ...
}:
{
  imports = [
    "${modulesPath}/profiles/base.nix"
    "${modulesPath}/profiles/minimal.nix"
    "${modulesPath}/profiles/all-hardware.nix"
  ];

  firmwareci.base = {
    sshAccess = {
      user = "root";
      key = "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIKcSD9iHnCrJXkSt7aGSnfL0tVHUm+x6/EDr/FchmBfu";
    };
    includeChipSec = false;
    enableFwupd = false; # fwupd service not needed for automated testing
  };

  time.timeZone = lib.mkDefault "Europe/Berlin";

  # Keep the nixpkgs flake source out of the system closure.
  nixpkgs.flake = {
    setFlakeRegistry = false;
    setNixPath = false;
  };

  boot.kernelPackages = lib.mkForce pkgs.linuxPackages_6_18;
  boot.supportedFilesystems.zfs = lib.mkForce false;

  # only keep the EFI fallback at EFI/BOOT/BOOTARCH.EFI
  boot.loader.systemd-boot = {
    configurationLimit = 10;
    editor = false;
  };

  environment.systemPackages = with pkgs; [
    ipmitool
    python3
    openssl
  ];

  documentation.enable = false;
  documentation.nixos.enable = false;

  nix = {
    settings.experimental-features = [ "nix-command" "flakes" ];
    gc = {
      automatic = true;
      dates = "weekly";
      options = "--delete-older-than 30d";
    };
  };
}
