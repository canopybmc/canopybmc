{
  config,
  lib,
  pkgs,
  ...
}:
let
  cfg = config.testImage.ssh;
  fetchKeys = pkgs.callPackage ../pkgs/github-ssh-keys.nix { };
  users = lib.concatStringsSep " " cfg.githubUsers;
in
{
  options.testImage.ssh.githubUsers = lib.mkOption {
    type = lib.types.listOf (lib.types.strMatching "[A-Za-z0-9](-?[A-Za-z0-9])*");
    default = [ ];
    example = [ "octocat" ];
    description = "GitHub users whose SSH keys log in as root.";
  };

  config = lib.mkIf (cfg.githubUsers != [ ]) {
    services.openssh.authorizedKeysFiles = [ "/var/lib/github-ssh-keys/%u" ];

    environment.systemPackages = [ fetchKeys ];

    systemd.services.github-ssh-keys = {
      description = "Fetch SSH keys of GitHub users";
      wants = [ "network-online.target" ];
      after = [ "network-online.target" ];
      serviceConfig = {
        Type = "oneshot";
        ExecStart = "${lib.getExe fetchKeys} ${users}";
      };
    };

    # OnActiveSec also runs it after a switch that changes the users,
    # because the changed timer is restarted.
    systemd.timers.github-ssh-keys = {
      wantedBy = [ "timers.target" ];
      restartTriggers = [ users ];
      timerConfig = {
        OnActiveSec = "10s";
        OnCalendar = "daily";
        Persistent = true;
      };
    };
  };
}
