{
  description = "M5StickCとBugC向けの再現可能で安全な開発環境";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs =
    { nixpkgs, ... }:
    let
      supportedSystems = [
        "x86_64-linux"
        "aarch64-linux"
      ];
      forAllSystems = nixpkgs.lib.genAttrs supportedSystems;
    in
    {
      devShells = forAllSystems (
        system:
        let
          pkgs = import nixpkgs { inherit system; };
        in
        {
          default = pkgs.mkShell {
            packages = with pkgs; [
              actionlint
              arduino-cli.pureGoPkg
              coreutils
              findutils
              git
              go-task
              gnugrep
              python3
              ripgrep
              shellcheck
              shfmt
              usbutils
              uv
            ];

            shellHook = ''
              export M5BUGC_DEV_SHELL=1
              echo "BugC開発環境: task stick:bind / task arduino:setup / task checker:build"
            '';
          };
        }
      );
    };
}
