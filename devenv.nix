{ pkgs, inputs, ... }:
let
  qt = pkgs.qt6;
  pluginPrefix = qt.qtbase.qtPluginPrefix;
  jank = inputs.jank.packages.${pkgs.stdenv.system}.default;
in
{
  packages = [
    jank
    qt.qtbase
    qt.qtwayland
    pkgs.gcc
    pkgs.pkg-config
  ];

  env = {
    # Use the same glibc for ClojureNative and Qt; no host-binary patching is needed.
    JQT_NIX_ENV = "1";
    JANK = "${jank}/bin/jank";
    QT_PLUGIN_PATH = "${qt.qtbase}/${pluginPrefix}:${qt.qtwayland}/${pluginPrefix}";
    FONTCONFIG_FILE = pkgs.makeFontsConf { fontDirectories = [ pkgs.dejavu_fonts ]; };
  };

  scripts.dev.exec = ''
    cd "$DEVENV_ROOT" && exec ./dev "$@"
  '';
  scripts.test.exec = ''
    cd "$DEVENV_ROOT" && exec ./run-tests "$@"
  '';

  enterTest = ''
    test
  '';
}
