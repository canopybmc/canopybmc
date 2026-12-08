{
  description = "CanopyBMC host test image on this machine";

  # To follow a branch or pin a commit, change the URL to
  # github:canopybmc/canopybmc/<branch-or-rev>?dir=test-image
  # and run test-image-update.
  inputs.test-image.url = "@url@";

  outputs = { test-image, ... }: {
    nixosConfigurations.test-image = test-image.lib.mkSystem {
      modules = [
        ./hardware-configuration.nix
        ./host.nix
      ];
    };
  };
}
