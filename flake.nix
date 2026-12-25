{
  description = "Development environment for KTailctl";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs =
    { self, nixpkgs }:
    let
      systems = [
        "x86_64-linux"
        "aarch64-linux"
      ];
      forAllSystems = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});

      # Qt/KDE libraries KTailctl links against, their plugins and QML modules have to be
      # on the search paths to run a build from the build directory.
      qtDepsFor =
        pkgs:
        let
          kf = pkgs.kdePackages;
        in
        [
          kf.threadweaver
          kf.qtbase
          kf.qtdeclarative
          kf.qtsvg
          kf.qtwayland
          kf.breeze-icons
          kf.kconfig
          kf.kcoreaddons
          kf.kdbusaddons
          kf.kguiaddons
          kf.ki18n
          kf.kiconthemes
          kf.kirigami.unwrapped
          kf.knotifications
          kf.kwindowsystem
          kf.kirigami-addons
          kf.qqc2-desktop-style
          kf.sonnet
        ];

      # Looks to run KTailctl in, see nix/theme-runner.nix. To preview another theme, add an
      # entry with its packages here, it is exposed as `nix run .#theme-<name>`.
      themesFor =
        pkgs:
        let
          kf = pkgs.kdePackages;
          mkThemeRunner = import ./nix/theme-runner.nix {
            inherit pkgs;
            qtDeps = qtDepsFor pkgs;
          };
          # the Flatpak runtime (and so Flathub) uses stock Breeze
          breeze = {
            themePackages = [
              kf.breeze
              kf.breeze-icons
            ];
            widgetStyle = "Breeze";
          };
        in
        pkgs.lib.mapAttrs'
          (
            name: theme:
            pkgs.lib.nameValuePair "theme-${name}" (mkThemeRunner (theme // { name = "theme-${name}"; }))
          )
          {
            breeze-light = breeze // {
              colorScheme = "${kf.breeze}/share/color-schemes/BreezeLight.colors";
              iconTheme = "breeze";
            };
            breeze-dark = breeze // {
              colorScheme = "${kf.breeze}/share/color-schemes/BreezeDark.colors";
              iconTheme = "breeze-dark";
            };
          };
    in
    {
      devShells = forAllSystems (
        pkgs:
        let
          kf = pkgs.kdePackages;
          qtPath = sub: pkgs.lib.makeSearchPath "lib/qt-6/${sub}" qtDeps;
          qtDeps = [
            kf.threadweaver
            kf.qtbase
            kf.qtdeclarative
            kf.qtsvg
            kf.qtwayland
            kf.breeze-icons
            kf.kconfig
            kf.kcoreaddons
            kf.kdbusaddons
            kf.kguiaddons
            kf.ki18n
            kf.kiconthemes
            kf.kirigami.unwrapped
            kf.knotifications
            kf.kwindowsystem
            kf.kirigami-addons
            kf.qqc2-desktop-style
            kf.sonnet
          ];

          mkDevShell =
            {
              name,
              stdenv ? pkgs.stdenv,
              extraBuildInputs ? [ ],
            }:
            (pkgs.mkShell.override { inherit stdenv; }) {
              inherit name;

              nativeBuildInputs = [
                pkgs.cmake
                pkgs.ninja
                pkgs.pkg-config
                pkgs.go
                pkgs.git
                kf.extra-cmake-modules
                kf.wrapQtAppsHook
              ];

              buildInputs = qtDeps ++ extraBuildInputs;

              packages = [
                pkgs.clang-tools
                pkgs.gdb
                pkgs.golangci-lint
                pkgs.pre-commit
                pkgs.cppcheck
                kf.qtdeclarative
              ];

              GOTOOLCHAIN = "auto";

              shellHook = ''
                unset CMAKE_TOOLCHAIN_FILE

                export SSL_CERT_FILE="''${SSL_CERT_FILE:-${pkgs.cacert}/etc/ssl/certs/ca-bundle.crt}"

                export QML2_IMPORT_PATH="${qtPath "qml"}"
                export QT_PLUGIN_PATH="${qtPath "plugins"}"
                export XDG_DATA_DIRS="${pkgs.lib.makeSearchPath "share" qtDeps}''${XDG_DATA_DIRS:+:$XDG_DATA_DIRS}"
              '';
            };
        in
        {
          default = mkDevShell { name = "ktailctl-dev"; };
          clang = mkDevShell {
            name = "ktailctl-dev-clang";
            stdenv = pkgs.clangStdenv;
            extraBuildInputs = [ pkgs.llvmPackages.openmp ];
          };
        }
      );

      formatter = forAllSystems (pkgs: pkgs.nixfmt-rfc-style);
    };
}
