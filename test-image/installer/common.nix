{
  config,
  lib,
  pkgs,
  example,
  testImageSource,
  upstreamUrl,
  ...
}:
let
  install = pkgs.writeShellApplication {
    name = "install-test-image";
    runtimeInputs = with pkgs; [
      config.nix.package
      config.system.build.nixos-generate-config
      config.system.build.nixos-install
      (callPackage ../pkgs/github-ssh-keys.nix { })
      coreutils
      curl
      dosfstools
      e2fsprogs
      gawk
      gnugrep
      gnused
      gptfdisk
      iproute2
      systemd
      util-linux
    ];
    text = ''
      TEST_IMAGE_SOURCE=${testImageSource}
      TEST_IMAGE_URL=${lib.escapeShellArg upstreamUrl}
      TEST_IMAGE_STATE_VERSION=${config.system.nixos.release}
      TEAM_GITHUB_USERS=${lib.escapeShellArg (toString example.config.testImage.ssh.githubUsers)}
      HOST_FLAKE=${./host-flake.nix}

      ${builtins.readFile ./install-test-image.sh}
    '';
  };
in
{
  imports = [
    ../modules/ssh.nix
    ../modules/serial-console.nix
  ];

  networking.hostName = "test-image-installer";

  boot.supportedFilesystems.zfs = lib.mkForce false;
  boot.kernelPackages = example.config.boot.kernelPackages;
  hardware.enableAllFirmware = true;
  nixpkgs.config.allowUnfree = true;

  nix.settings.experimental-features = [ "nix-command" "flakes" ];

  users.users.root.initialHashedPassword = lib.mkForce null;

  environment.systemPackages = [ install ];

  services.getty.helpLine = lib.mkForce ''

    CanopyBMC host test image installer. To install, run:

        sudo install-test-image

    Root also logs in over SSH with the team's GitHub keys, once the
    installer is online, or with the team password.
  '';

  programs.bash.loginShellInit = ''
    case "$(tty)" in
      /dev/tty1|/dev/ttyS*|/dev/ttyAMA*|/dev/hvc*)
        if [ "$(id -un)" = nixos ]; then
          sudo install-test-image || true
        fi
        ;;
    esac
  '';
}
