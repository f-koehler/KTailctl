# Builds a command that runs a program inside a hermetic Qt/KDE theming
# environment, e.g. to take screenshots that are independent of the theme,
# icons and fonts configured on the machine they are taken on.
#
#   nix run .#theme-breeze-light                       # runs ./build/bin/ktailctl
#   nix run .#theme-breeze-light -- ./build/bin/ktailctl --help
#
# The theme is assembled from nixpkgs packages plus a generated `kdeglobals`.
# Nothing is read from the user's own setup (kdeglobals, icon themes, fonts,
# xdg-desktop-portal, ...) and the program gets its own empty XDG directories
# and session bus, so it can also run next to a regular KTailctl instance.
#
# Note that the window decoration (title bar, shadow, rounded corners) is drawn
# by the compositor, not by Qt, and is therefore not covered by this.
{ pkgs, qtDeps }:
{
  # Name of the resulting command.
  name,
  # Packages providing the widget style, icon theme, color scheme, ...
  themePackages,
  # Path to the `.colors` file that is used as color scheme.
  colorScheme,
  # Name of the icon theme (directory below `share/icons`).
  iconTheme,
  # Name of the Qt widget style, e.g. "Breeze" (also used for qqc2-desktop-style).
  widgetStyle,
  # Packages providing the only fonts that are visible to the program. KDE's
  # defaults are Noto Sans and Hack.
  fonts ? [
    pkgs.noto-fonts
    pkgs.hack-font
  ],
  # Additional `kwriteconfig6` arguments, one list per key, to add to kdeglobals,
  # e.g. [ "--group" "General" "--key" "TerminalApplication" "konsole" ].
  extraKdeglobals ? [ ],
}:
let
  inherit (pkgs) lib;
  kf = pkgs.kdePackages;

  # The platform theme (plasma-integration) is what makes Qt honor kdeglobals.
  libs = lib.unique (
    qtDeps
    ++ [
      kf.plasma-integration
      pkgs.hicolor-icon-theme
    ]
    ++ themePackages
  );
  qtPath = sub: lib.makeSearchPath "lib/qt-6/${sub}" libs;

  # System-wide default config: the color scheme file is a valid kdeglobals
  # (it contains the `[Colors:*]` groups), the rest is added on top of it.
  config =
    pkgs.runCommand "${name}-config"
      {
        nativeBuildInputs = [ kf.kconfig ];
      }
      ''
        mkdir -p $out/etc/xdg
        cp ${colorScheme} $out/etc/xdg/kdeglobals
        chmod +w $out/etc/xdg/kdeglobals
        write() { kwriteconfig6 --file $out/etc/xdg/kdeglobals "$@"; }
        write --group Icons --key Theme ${lib.escapeShellArg iconTheme}
        write --group KDE --key widgetStyle ${lib.escapeShellArg widgetStyle}
        ${lib.concatMapStringsSep "\n" (args: "write ${lib.escapeShellArgs args}") extraKdeglobals}
      '';

  fontsConf = pkgs.makeFontsConf {
    fontDirectories = fonts;
    impureFontDirectories = [ ];
    includes = [ ];
  };
in
pkgs.writeShellApplication {
  inherit name;
  runtimeInputs = [
    pkgs.coreutils
    pkgs.dbus
  ];
  text = ''
    if [ "$#" -eq 0 ]; then
      set -- ./build/bin/ktailctl
    fi
    if ! command -v "$1" > /dev/null; then
      echo "${name}: cannot find '$1', pass the command to run or build KTailctl first" >&2
      exit 127
    fi

    # Fresh, empty user directories, so that no settings leak in or out.
    root="$(mktemp -d "''${TMPDIR:-/tmp}/${name}.XXXXXX")"
    trap 'rm -rf "$root"' EXIT
    mkdir "$root"/{config,data,cache,state}
    export XDG_CONFIG_HOME="$root/config"
    export XDG_DATA_HOME="$root/data"
    export XDG_CACHE_HOME="$root/cache"
    export XDG_STATE_HOME="$root/state"
    export XDG_CONFIG_DIRS=${config}/etc/xdg
    export XDG_DATA_DIRS=${lib.makeSearchPath "share" libs}
    export FONTCONFIG_FILE=${fontsConf}

    export QT_PLUGIN_PATH=${qtPath "plugins"}
    export QML2_IMPORT_PATH=${qtPath "qml"}
    export QT_QPA_PLATFORMTHEME=kde
    export QT_STYLE_OVERRIDE=${lib.escapeShellArg widgetStyle}
    export QT_QUICK_CONTROLS_STYLE=org.kde.desktop
    unset QT_QUICK_CONTROLS_CONF QT_ADDITIONAL_PACKAGES_PREFIX_PATH

    # Own session bus: no clash with a running KTailctl (it is a unique
    # application), and no color scheme preference from a desktop portal.
    dbus-run-session -- "$@"
  '';
}
