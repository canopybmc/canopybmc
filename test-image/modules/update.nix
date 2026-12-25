{ config, lib, pkgs, ... }:
let
  minUptime = config.testImage.update.minUptimeMinutes;

  update = pkgs.writeShellApplication {
    name = "test-image-update";
    runtimeInputs = [ config.nix.package config.system.build.nixos-rebuild pkgs.git ];
    text = ''
      flake=/etc/nixos
      action=switch
      update=1
      force=
      min_uptime=$((${toString minUptime} * 60))

      usage() {
        cat <<EOF
      Usage: $0 [options]

      Updates the test image from the URL in $flake/flake.nix and switches to it.
      Machine settings stay in $flake/host.nix.

      The host must be up for at least ${toString minUptime} minutes, unless only building.

        --no-update  rebuild with the current lock
        --boot       activate on the next boot instead of now
        --build      only build, change nothing
        --force      update even if the host has been up for less time
        -h, --help   show this help
      EOF
      }

      while [ $# -gt 0 ]; do
        case "$1" in
          --no-update) update= ;;
          --boot) action=boot ;;
          --build) action=build ;;
          --force) force=1 ;;
          -h|--help) usage; exit 0 ;;
          *) usage >&2; exit 2 ;;
        esac
        shift
      done

      if [ "$(id -u)" -ne 0 ] && [ "$action" != build ]; then
        echo "test-image-update: run as root" >&2
        exit 1
      fi

      if [ "$action" != build ] && [ -z "$force" ]; then
        uptime=$(cut -d. -f1 /proc/uptime)
        if [ "$uptime" -lt "$min_uptime" ]; then
          wait=$(((min_uptime - uptime + 59) / 60))
          echo "the host has been up for $((uptime / 60)) minutes," \
            "updating needs at least ${toString minUptime}. Try again in $wait minutes, or use --force." >&2
          exit 1
        fi
      fi

      if [ -n "$update" ]; then
        nix flake update --flake "$flake"
      fi

      nixos-rebuild "$action" --flake "$flake#test-image"

      if [ "$action" = switch ]; then
        echo "Test image revision: $(nixos-version --configuration-revision 2>/dev/null || echo unknown)"
      fi
    '';
  };
in
{
  options.testImage.update.minUptimeMinutes = lib.mkOption {
    type = lib.types.ints.unsigned;
    default = 15;
    description = "How long the host must be up before test-image-update changes the system.";
  };

  config.environment.systemPackages = [ update ];
}
