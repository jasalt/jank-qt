# Using cljn-qt from another project

cljn-qt has no package; projects load it from source. Put this repository,
[ClojureNative](https://github.com/clojurenative/clojurenative) and your
project side by side:

```sh
git clone --recurse-submodules https://github.com/clojurenative/clojurenative.git
git clone https://github.com/jasalt/cljn-qt.git
mkdir my-app && cd my-app
```

## devenv (recommended)

Use ClojureNative from Nix and take Qt from the **same nixpkgs revision** that ClojureNative is
built with. ClojureNative and Qt then share one glibc, and ClojureNative's JIT loads Qt
directly. These two files are this repository's own setup without its
scripts:

`devenv.yaml`:

```yaml
# Same nixpkgs revision as ../clojurenative/flake.lock; update both together.
inputs:
  nixpkgs:
    url: github:NixOS/nixpkgs/02f5696b0e6097e589076d886b317b83ff0437d7
  jank:
    url: git+file:../clojurenative
```

`devenv.nix`:

```nix
{ pkgs, inputs, ... }:
let
  qt = pkgs.qt6;
  pluginPrefix = qt.qtbase.qtPluginPrefix;
  jank = inputs.jank.packages.${pkgs.stdenv.system}.default;
in
{
  packages = [ jank qt.qtbase qt.qtwayland pkgs.gcc pkgs.pkg-config ];
  env = {
    JANK = "${jank}/bin/jank";
    QT_PLUGIN_PATH = "${qt.qtbase}/${pluginPrefix}:${qt.qtwayland}/${pluginPrefix}";
    FONTCONFIG_FILE = pkgs.makeFontsConf { fontDirectories = [ pkgs.dejavu_fonts ]; };
  };
}
```

The first `devenv shell` builds ClojureNative, which takes a long time.

## Running

Add cljn-qt's `src` to both ClojureNative's module path (for the `.jank` namespaces)
and include path (for the C++ headers they include), plus the Qt flags from
`pkg-config`. ClojureNative takes `-I`, `-D` and `-L` with a separate argument, hence
the splitting loop. Save as `run.sh`:

```sh
#!/usr/bin/env bash
set -euo pipefail
qt_src=${CLJN_QT_SRC:-../cljn-qt/src}
flags=()
for f in $(pkg-config --cflags --libs Qt6Widgets); do   # add Qt6DBus etc. as needed
  case $f in
    -I*|-D*|-L*) flags+=("${f:0:2}" "${f:2}") ;;
    -l*) flags+=("$f") ;;
  esac
done
JANK=${JANK:-jank}
case ${1:-jit} in
  jit) exec "$JANK" "${flags[@]}" -I src -I "$qt_src" \
         --module-path "src:$qt_src" run-main my-app.main ;;
  aot) "$JANK" -O2 "${flags[@]}" -I src -I "$qt_src" \
         --module-path "src:$qt_src" compile my-app.main --name my-app
       exec target/my-app ;;
esac
```

`src/my_app/main.jank`:

```clojure
(ns my-app.main
  (:require [cljn-qt.core :as qt]))

(defn -main [& _]
  (qt/run! (fn []
             (let [w (qt/make :QWidget {:window-title "my-app" :layout :vbox})]
               (qt/make :QLabel {:text "Hello"} w)
               (qt/show! w)))))
```

```sh
devenv shell -- bash run.sh        # JIT
devenv shell -- bash run.sh aot    # AOT binary in target/my-app
```

`QT_QPA_PLATFORM=offscreen` runs without a display, e.g. in tests.

## Notes

- **Without devenv:** a Nix-built ClojureNative and a host Qt use different glibcs.
  Use the host-loader workaround in this repository's `build.sh`, or a
  non-Nix ClojureNative.
- **nREPL:** only available in JIT mode. Before `run!`, set
  `(reset! qt/nrepl-start jank.nrepl.server.core/background-main)` and pass
  `{:nrepl? true}`, as `examples/cljn_qt/dev_counter.jank` does.
- **moc:** `cljn-qt.moc` (`defqobject`, `moc/raw`) runs Qt's `moc` while
  macros expand. It is found through `QLibraryInfo` (the devenv Qt has it);
  override with `JQT_MOC`. See [moc](qt-api/moc.md).
- **Runtime classes:** `cljn-qt.dynamic` additionally needs Qt's private
  headers on the include path; see [runtime classes](qt-api/dynamic.md).
- **Header changes:** ClojureNative caches compiled modules in `target/_cache`. After
  updating cljn-qt, delete it if any `.hpp` changed.
- **Headers in your namespaces:** a namespace that uses
  `cljn-qt.native/with` or other `cpp/` interop with Qt types must `:include`
  the headers it needs, e.g. `(:include "cljn_qt/native.hpp" "QComboBox")`.

[jank-synth](https://github.com/jasalt/jank-synth) uses cljn-qt this way
(`devenv.nix`, `scripts/env.sh`).
