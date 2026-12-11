{ config, lib, ... }:
{
  # SOL is ttyS0 on most boards. On others it may be ttyS1, e.g. the HPE Gen11
  # systems.
  options.testImage.serialConsole = lib.mkOption {
    type = lib.types.strMatching "tty[A-Za-z]+[0-9]+";
    default = "ttyS0";
    example = "ttyS1";
    description = "Serial port for the kernel log and the boot messages of systemd.";
  };

  config = {
    # The kernel uses only one port per serial driver as console, so there is
    # one console=ttyS*. It comes last, so it also gets /dev/console.
    boot.kernelParams = [ "console=tty0" "console=${config.testImage.serialConsole},115200n8" ];

    # A login prompt on every serial port with a UART behind it, as boards route different ports to SOL.
    services.udev.extraRules = lib.mkAfter ''
      KERNEL=="ttyS[0-9]*", ATTR{type}!="0", TAG+="systemd", ENV{SYSTEMD_WANTS}+="serial-getty@%k.service"
    '';
  };
}
