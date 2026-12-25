{
  config,
  lib,
  modulesPath,
  example,
  flakeSources,
  ...
}:
{
  imports = [
    "${modulesPath}/installer/cd-dvd/installation-cd-minimal.nix"
    ./common.nix
  ];

  image.baseName = lib.mkForce "test-image-installer-${config.system.nixos.label}";
  isoImage.volumeID = "TEST_IMAGE_INSTALLER";

  # The kernel can use only one serial port as console, so the boot menu has an entry per port.
  isoImage.configurationName = lib.mkDefault "(serial console ttyS0)";
  specialisation.ttyS1.configuration = {
    testImage.serialConsole = "ttyS1";
    isoImage.configurationName = "(serial console ttyS1)";
  };

  # The ISO contains the test image and the sources of its flake, so the
  # installation copies them instead of downloading them.
  isoImage.storeContents = [ example.config.system.build.toplevel ] ++ flakeSources;
}
