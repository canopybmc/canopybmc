{
  config,
  lib,
  modulesPath,
  pkgs,
  flakeSources,
  ...
}:
let
  kexecBoot = pkgs.replaceVars ./kexec-boot.sh {
    init = "${config.system.build.toplevel}/init";
    # kexec-boot adds the serial console of the running system.
    kernelParams = toString (lib.filter (p: !lib.hasPrefix "console=ttyS" p) config.boot.kernelParams);
  };

  kexecTools = pkgs.pkgsStatic.kexec-tools;
in
{
  imports = [
    "${modulesPath}/installer/netboot/netboot-minimal.nix"
    ./common.nix
  ];

  netboot.storeContents = flakeSources;

  hardware.enableRedistributableFirmware = lib.mkOverride 60 true;

  # networkd applies the settings from before kexec
  networking.networkmanager.enable = lib.mkForce false;
  networking.useNetworkd = true;
  services.resolved.enable = true;

  system.stateVersion = lib.trivial.release;

  systemd.services.kexec-restore-network = {
    description = "Network settings from before kexec";
    wantedBy = [ "systemd-networkd.service" ];
    before = [ "systemd-networkd.service" ];
    unitConfig.DefaultDependencies = false;
    serviceConfig = {
      Type = "oneshot";
      RemainAfterExit = true;
    };
    script = builtins.readFile ./restore-network.sh;
  };

  system.build.kexecBundle = pkgs.runCommand "test-image-kexec" { } ''
    dir=test-image-kexec
    mkdir "$dir"
    cp ${config.system.build.kernel}/${config.system.boot.loader.kernelFile} "$dir/bzImage"
    cp ${config.system.build.netbootRamdisk}/initrd "$dir/initrd"
    install -m 755 "$(find ${kexecTools} -name kexec -type f | head -n 1)" "$dir/kexec"
    install -m 755 ${kexecBoot} "$dir/kexec-boot"

    mkdir -p $out
    tar --owner=0 --group=0 --mtime=@1 --sort=name -cf $out/test-image-kexec.tar "$dir"
  '';
}
