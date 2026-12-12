# cljn-qt

Qt 6 Widgets for [ClojureNative](https://jank-lang.org) (formerly jank),
built for the REPL. Objects are integer handles, properties and signals are
kebab-case keywords, values are plain data, handlers can be replaced, and
object calls made from other threads run on the GUI thread while its event
loop runs. Optional layers on top add declarative UI, custom painting, list
models, class definitions and typed C++ access.

Formerly jank-qt: namespaces are now `cljn-qt.*` and headers `cljn_qt/*.hpp`.
The tooling and sources still use the `jank` binary and `.jank` files, which
ClojureNative keeps supporting during its
[rename](https://jank-lang.org/blog/2026-12-11-clojurenative/).

```clojure
(require '[cljn-qt.core :as qt] '[cljn-qt.ui :as ui])

(def win (qt/make :QWidget {:window-title "Hello" :layout :vbox}))
(def label (qt/make :QLabel {:text "Hello"} win))
(qt/show! win)
(qt/set! label :text "Updated from the REPL")

;; Or declaratively, re-rendered when the atom changes:
(defonce n (atom 0))
(defn view []
  [:QWidget {:layout :vbox}
   [:QLabel {:text (str "Count: " @n)}]
   [:QPushButton {:text "+1" :on {:clicked #(swap! n inc)}}]])
(qt/show! (ui/root (ui/mount! nil #'view {:watch [n]})))
```

## Getting started

Requires Linux x86-64 (tested on Fedora 44, Qt 6.11.2). The recommended setup
uses [devenv](https://devenv.sh) with a
[ClojureNative](https://github.com/clojurenative/clojurenative) checkout next
to this one (`../clojurenative`). It provides ClojureNative, Qt 6, a C++ toolchain and
`pkg-config` from one pinned nixpkgs revision.

```sh
git clone --recurse-submodules https://github.com/clojurenative/clojurenative.git
git clone https://github.com/jasalt/cljn-qt.git
cd cljn-qt
devenv shell -- dev        # first run builds ClojureNative
```

`./dev [example]` runs an example in JIT mode with nREPL (default: `counter`).
Connect your editor to the printed port, open
[`examples/cljn_qt/repl_tour.jank`](examples/cljn_qt/repl_tour.jank) and
evaluate its forms in order (skip `qt/start!` when the app is already
running). `./run <example>` builds and runs an AOT binary, and `./run-tests`
(or `devenv shell -- test`) runs the headless test suite.

Without devenv, install ClojureNative, Qt 6 Widgets development files, `pkg-config`, a
C++ toolchain and, for a Nix ClojureNative on a non-Nix host, `patchelf`.

To use cljn-qt from your own project, see
[using it as a library](docs/using-as-a-library.md).
[jank-synth](https://github.com/jasalt/jank-synth), a live-coded synthesizer
with a cljn-qt patch editor, is a complete example (`devenv.nix`,
`scripts/env.sh`).

## Examples

| `./dev …` | Shows |
|---|---|
| `counter` | The minimal app ([source](examples/cljn_qt/counter.jank)) |
| `model-demo` | Editable `QListView` backed by a ClojureNative list model |
| `qobject-demo`, `qobject-events` | QObject classes with properties, signals and slots via `defqobject` |
| `moc-demo` | The same through raw C++ and moc, run during macro expansion |
| `dynamic-demo` | Runtime-defined classes without moc (needs Qt private headers) |
| `pyside-style-demo` | Sketch recorder: event hooks, keyed handlers, object state, painting (needs Qt private headers) |
| `dbus-monitor` | Live D-Bus signal viewer ([guide](docs/dbus-monitor.md)) |

Sources are in [`examples/cljn_qt`](examples/cljn_qt); every example also
runs standalone with `./run`.

## Documentation

API guides in [`docs/qt-api`](docs/qt-api):

- [Core](docs/qt-api/core.md): objects, properties, signals, events, values, threading and error rules
- [Declarative UI](docs/qt-api/ui.md): `ui/build` and `ui/mount!`
- [Threads and tasks](docs/qt-api/threads.md): Qt's threading rules and `cljn-qt.task`
- [Paint widgets](docs/qt-api/paint.md) and [list models](docs/qt-api/model.md)
- [Native Qt API](docs/qt-api/native.md) through `cpp/` interop, and [native resources](docs/qt-api/resource.md) (images, byte arrays)
- Defining classes: [`defclass`](docs/qt-api/class.md) (choose a backend), [`defwidget`](docs/qt-api/widget.md) (virtual overrides), [`defqobject`](docs/qt-api/defqobject.md), [raw moc](docs/qt-api/moc.md), [runtime classes](docs/qt-api/dynamic.md)

Background:

- [ClojureNative gotchas](docs/clojurenative-gotchas.md) and [ClojureNative issues](docs/clojurenative-issues.md): read before writing ClojureNative code against this library
- [PySide parity](docs/pyside-parity.md) and [beyond PySide](docs/pyside-improvement.md) (design plan, benchmarks)
- [Design decisions](docs/adr) and [Qt signals vs reactive signals](docs/concepts/qt-signals-vs-datastar.md)

## Limits

Widgets classes are a whitelist (`JQT_CLASSES` in
[`src/cljn_qt/kernel.hpp`](src/cljn_qt/kernel.hpp)), extended by the class
definition macros. No QML. One `QApplication` per process. C++ header changes
need a rebuild. AOT binaries have no nREPL. Details in the
[core guide](docs/qt-api/core.md#limits).

## License

MIT. The C++ interop and error/lifecycle patterns are adapted from
[glimmer-qt](https://github.com/jasalt/jankyard/tree/master/glimmer-qt); see
[`LICENSE`](LICENSE).
