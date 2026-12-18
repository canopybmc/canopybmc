{
  description = "CanopyBMC host test image";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.11";
    firmwareci-base-image = {
      url = "github:BlindspotSoftware/firmwareci-base-image/2c348c04864646a6dfff64781494028e0e411875";
      inputs.nixpkgs.follows = "nixpkgs";
      inputs.pre-commit-hooks.inputs.nixpkgs.follows = "nixpkgs";
    };
  };

  outputs = { self, nixpkgs, firmwareci-base-image, ... }:
    let
      inherit (nixpkgs) lib;
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};

      # Installed machines pull their updates from here.
      upstreamUrl = "github:canopybmc/canopybmc?dir=test-image";

      mkSystem = { modules ? [ ] }: lib.nixosSystem {
        inherit system;
        modules = [ self.nixosModules.default ] ++ modules;
      };

      flakeSources =
        let
          collect = flake: [ flake.outPath ]
            ++ lib.concatMap collect (builtins.attrValues (flake.inputs or { }));
        in
        lib.unique (collect self);

      mkInstaller = module: lib.nixosSystem {
        inherit system;
        specialArgs = {
          inherit flakeSources upstreamUrl;
          testImageSource = self.outPath;
          example = self.nixosConfigurations.example;
        };
        modules = [ module ];
      };
    in
    {
      lib = { inherit mkSystem upstreamUrl; };

      nixosModules.default = {
        imports = [
          firmwareci-base-image.nixosModules.base
          firmwareci-base-image.nixosModules.kernel
          ./modules/test-image.nix
          ./modules/ssh.nix
          ./modules/serial-console.nix
          ./modules/update.nix
        ];
        system.configurationRevision = self.rev or self.dirtyRev or null;
      };

      nixosConfigurations = {
        example = mkSystem { modules = [ ./installer/example-host.nix ]; };

        installer = mkInstaller ./installer/iso.nix;
        installer-kexec = mkInstaller ./installer/kexec.nix;
      };

      packages.${system} = {
        installer = self.nixosConfigurations.installer.config.system.build.isoImage;
        kexec = self.nixosConfigurations.installer-kexec.config.system.build.kexecBundle;
        default = self.packages.${system}.installer;
      };

      checks.${system}.example = self.nixosConfigurations.example.config.system.build.toplevel;

      formatter.${system} = pkgs.nixpkgs-fmt;

      devShells.${system}.default = pkgs.mkShell {
        packages = with pkgs; [ nixpkgs-fmt statix shellcheck ];
      };
    };
}
