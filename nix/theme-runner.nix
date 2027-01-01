# Builds a command that runs a program in its own KWin, nested in the current
# Wayland session, inside a hermetic Qt/KDE theming environment, e.g. to take
# screenshots that are independent of the theme, icons and fonts configured on
# the machine they are taken on.
#
#   nix run .#theme-breeze-light                       # runs ./build/bin/ktailctl
#   nix run .#theme-breeze-light -- <command>          # runs any other command
#
# The program sees a made-up tailnet served by fake-tailscaled.py, so that no real
# device names end up in screenshots. REAL_TAILSCALE=1 uses the real daemon.
#
# Screenshots are taken with Spectacle, including the window decoration and
# shadow: type a name in the terminal to save ./screenshots/<name>.png. The
# nested KWin renders at the scale of the outer compositor (it cannot be set
# separately), so use a scale of 2 there for HiDPI screenshots.
#
# The theme is assembled from nixpkgs packages plus a generated `kdeglobals`.
# Nothing is read from the user's own setup (kdeglobals, icon themes, fonts,
# xdg-desktop-portal, ...) and the program gets its own empty XDG directories
# and session bus, so it can also run next to a regular KTailctl instance.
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
      # KWin's default window decoration
      kf.breeze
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

  # Runs on the private session bus: KWin, the program and the screenshot prompt.
  session = pkgs.writeShellApplication {
    name = "${name}-session";
    runtimeInputs = [
      pkgs.bubblewrap
      pkgs.coreutils
      pkgs.python3
      kf.kwin
      kf.spectacle
    ];
    text = ''
      socket="wayland-${name}-$$"
      trap 'kill $(jobs -p) 2> /dev/null || true; wait' EXIT

      # initial window size within Flathub's 1000x700 limit, it can still be resized
      printf '%s\n' '[General]' count=1 rules=1 \
        '[1]' wmclass=org.fkoehler.KTailctl wmclassmatch=1 size=800,560 sizerule=3 \
        > "$XDG_CONFIG_HOME/kwinrulesrc"

      # lets Spectacle capture without being installed system-wide
      KWIN_SCREENSHOT_NO_PERMISSION_CHECKS=1 kwin_wayland \
        --wayland-display "$WAYLAND_DISPLAY" --socket "$socket" \
        --no-lockscreen --no-global-shortcuts --no-kactivities \
        > "$XDG_STATE_HOME/kwin.log" 2>&1 &
      kwin=$!
      until [ -S "$XDG_RUNTIME_DIR/$socket" ]; do
        if ! kill -0 "$kwin" 2> /dev/null; then
          cat "$XDG_STATE_HOME/kwin.log" >&2
          exit 1
        fi
        sleep 0.1
      done

      export WAYLAND_DISPLAY="$socket" QT_QPA_PLATFORM=wayland
      unset DISPLAY

      # A made-up tailnet, see fake-tailscaled.py, unless the real one is asked for.
      sandbox=()
      if [ -z "''${REAL_TAILSCALE:-}" ]; then
        fake="$XDG_STATE_HOME/fake"
        mkdir -p "$fake/run" "$fake/downloads" "$HOME/Downloads"
        truncate -s 64M "$fake/downloads/Holiday photos.zip"
        python3 ${./fake-tailscaled.py} "$fake/run/tailscaled.sock" &
        daemon=$!
        until [ -S "$fake/run/tailscaled.sock" ]; do
          kill -0 "$daemon"
          sleep 0.1
        done
        # Put the fake socket where the program expects the real one, and keep fake
        # transfers out of ~/Downloads.
        # shortcut: /run/tailscale has to exist, i.e. tailscale must be installed
        sandbox=(bwrap --die-with-parent --dev-bind / /
          --bind "$fake/run" /run/tailscale --bind "$fake/downloads" "$HOME/Downloads" --)
      fi
      "''${sandbox[@]}" "$@" &

      mkdir -p screenshots
      echo "${name}: type a name + Enter to save screenshots/<name>.png, Ctrl-D to quit"
      while read -r shot; do
        [ -n "$shot" ] || continue
        file="$PWD/screenshots/$shot.png"
        if spectacle --background --nonotify --activewindow --output "$file"; then
          echo "saved $file"
        fi
      done
    '';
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
    : "''${WAYLAND_DISPLAY:?needs a running Wayland session}"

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
    export XDG_CURRENT_DESKTOP=KDE KDE_FULL_SESSION=true KDE_SESSION_VERSION=6
    export FONTCONFIG_FILE=${fontsConf}

    export QT_PLUGIN_PATH=${qtPath "plugins"}
    export QML2_IMPORT_PATH=${qtPath "qml"}
    export QT_QPA_PLATFORMTHEME=kde
    export QT_STYLE_OVERRIDE=${lib.escapeShellArg widgetStyle}
    export QT_QUICK_CONTROLS_STYLE=org.kde.desktop
    unset QT_QUICK_CONTROLS_CONF QT_ADDITIONAL_PACKAGES_PREFIX_PATH

    # Own session bus: no clash with a running KTailctl (it is a unique
    # application), and no color scheme preference from a desktop portal.
    dbus-run-session -- ${lib.getExe session} "$@"
  '';
}
