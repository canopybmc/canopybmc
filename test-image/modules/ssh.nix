# Root logs in over SSH with the GitHub keys of the team or with the team
# password. The FirmwareCI key comes from the base image, and each
# machine can add GitHub users and keys in its host.nix.
{
  imports = [ ./github-ssh-keys.nix ];

  testImage.ssh.githubUsers = [
    "AtomicFS"
    "llogen"
    "haeckle"
    "MDr164"
    "micgor32"
    "mynetz"
    "pmaione"
    "pointbazaar"
    "RiSKeD"
    "sinuscosinustan"
    "walterchris"
  ];

  users.users.root.hashedPassword = "$6$PMzNoROd0SygtGd9$O.XdsiwxEPivNBq1cFDxkqlgt/BELltofkqR3fFXSwAJVoQ0n65wYwj3nsLh4YX9xBfzsaX.f0voaOrt0MiPG/";

  services.openssh.settings.PasswordAuthentication = true;
}
