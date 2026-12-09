# jank-qt

A minimal, REPL-friendly Qt 6 Widgets kernel for [jank](https://jank-lang.org). It exposes integer object handles, kebab-case properties and signals, plain values, replaceable handlers, and synchronous GUI-thread calls. Optional layers add data-driven UI trees (`jank-qt.ui`), custom painting, list models and class definitions on top of that kernel.

The C++ interop and error/lifecycle patterns are adapted from **glimmer-qt** (MIT); see `LICENSE`.

## Native Qt signals from jank

`./dev moc-demo` demonstrates a custom QObject declared directly through
`jank-qt.moc/raw`: moc runs during macro expansion, its output compiles through
jank, and the generated signal calls a live jank var. No generated files or
extra build step are needed. See [docs/qt-api/moc.md](docs/qt-api/moc.md) for the API,
JIT/AOT findings, live-redefinition example, and limitations.

## QObject definitions without C++ strings

`./dev qobject-demo` is the DSL counterpart to the retained raw `moc-demo`;
`./dev qobject-events` demonstrates typed signal → slot → property flow.
Both also run standalone via `./run`.

```clojure
(moc/defqobject Counter
  (property value :int {:default 0 :notify changed})
  (signal changed [value :int])
  (slot advance [] #'advance!))

(defn advance! [self]
  (qt/set! self :value (inc (qt/get self :value))))
;; In Qt setup: (def c (qt/make :Counter))
;; (moc/invoke! c "advance()")
```

Require `[jank-qt.moc :as moc]` and `[jank-qt.core :as qt]`. This generates a
real moc-backed QObject, registered for the existing handle/property/signal
API. Behavior lives in redefinable jank vars; native class shape stays fixed.
`(extends :QWidget)` plus `(override :size-hint #'hint)` makes it a widget
with `defwidget`'s virtual overrides and its own properties and signals.
See [the DSL guide](docs/qt-api/defqobject.md) and
[ADR](docs/adr/2026-12-09-defqobject-moc-backed-qobject-dsl.md).
Raw examples remain available for comparison and custom native integrations.

## Experimental moc-free runtime backend

`./dev dynamic-demo` (or `./run dynamic-demo`) is a clearly separate
PySide-style runtime metadata prototype. `jank-qt.dynamic/define!` accepts
properties, signals, slots and typed methods as runtime data, without moc or
per-class C++ generation. Runtime classes can extend other runtime classes
(`:extends`, `:overrides`, `super`). Changed shapes can be built as new immutable class
versions; live instances are never mutated. It requires matching **Qt private
development headers**. See
[the runtime backend guide](docs/qt-api/dynamic.md) and
[ADR](docs/adr/2026-12-09-runtime-metaobject-prototype.md).
Run its optional tests with `JQT_TEST_DYNAMIC=1 ./run-tests`.
See [PySide parity](docs/pyside-parity.md) for what is still missing.

`./dev pyside-style-demo` is a small sketch recorder combining the PySide-style
features in one app: a runtime class with list/map/object properties, mouse
and key handling through `on-event!` (instead of `mousePressEvent` overrides),
several keyed handlers on one signal toggled independently, and per-object
state (`qt/state`) for the stroke in progress and the undo history. A native
[paint widget](docs/qt-api/paint.md) draws saved strokes in blue and the
in-progress stroke in orange; undo and Escape repaint the canvas. Its test
(`pyside-style-test`) drives it with real Qt events.

Writing jank code against this library? See [jank gotchas](docs/jank-gotchas.md)
(e.g. `catch :default` does not bind the exception).

## Native list models

`./dev model-demo` (or `./run model-demo`) shows an editable `QListView`
backed by jank handlers for a native `QAbstractListModel`. Add/remove rows,
edit by double-clicking, and redefine handler vars in the REPL. This uses
only public Qt APIs—no moc or private headers. See [the model guide](docs/qt-api/model.md).

## Generated overrides

`(jank-qt.widget/defwidget Pad :QWidget {:mouse-press-event #'press! :size-hint #'hint})`
generates a native subclass whose virtual functions call jank vars, falling
back to the base implementation when a handler is unbound, returns `:default`
or throws. The paint widget and list model are built on it. See
[the widget guide](docs/qt-api/widget.md).

`(jank-qt.class/defclass Pad {:backend :moc :extends :QWidget :overrides {…} :properties […]})`
describes a class once as data and expands to `defwidget`, `defqobject` or
`dynamic/define!`. A spec its backend can't build fails with the backends that
can. See [the class guide](docs/qt-api/class.md).

## Declarative UI

```clojure
(ui/mount! nil #'view {:watch [state]})   ; view returns [:QWidget {:layout :vbox} [:QLabel {:text …}] …]
```

`jank-qt.ui/build` creates a widget tree from data; `mount!` re-renders it
when watched atoms change. It keeps the existing widgets, so typed text,
selection and focus survive. Keyed children move instead of being recreated,
and `:on` handlers are replaced, never stacked. See
[the UI guide](docs/qt-api/ui.md) and
[ADR](docs/adr/2026-12-09-declarative-ui-reconciliation.md).

## Native Qt API

Methods that reflection can't reach, such as `QComboBox::addItem`, enums and
other non-slot API, are available through jank's `cpp/` interop.
`(jank-qt.native/with [c QComboBox id] (cpp/.addItem c (str "x")))`
binds a checked, typed pointer for one body on the GUI thread, and
`defsignal`/`connect!` connect signals checked by the C++ compiler. Public
headers only. See [the native guide](docs/qt-api/native.md).

Images and byte arrays are handles owned by jank (`jank-qt.resource`), freed
by the garbage collector or `release!`. Typed calls take and return them
directly. See [the resource guide](docs/qt-api/resource.md).

## D-Bus signal workbench

Run `./dev dbus-monitor` for a QtDBus session-bus signal viewer with nREPL,
filtering, pause/clear controls, and a **Send demo signal** button. Qt6DBus
and Qt's `moc` must be installed (provided by Qt base in devenv). The optional
bridge is separate from the fixed Widgets kernel. Its receiver is declared
with `moc/raw` directly in `dbus_monitor.jank`; no generated header or separate
moc build step is needed.
Standalone: `./run dbus-monitor`.

Connect to its printed nREPL port and evaluate forms individually:

```clojure
(require '[jank-qt.dbus-monitor :as monitor])
(monitor/ping!)
(take-last 3 @monitor/events)
(monitor/filter-changed! "org.freedesktop")
;; Change presentation without losing collected signals or rebuilding widgets:
(alter-var-root #'monitor/format-event
  (fn [_] (fn [{:keys [interface member args]}]
            (str interface "." member " " (pr-str args)))))
(monitor/render!)
(monitor/stop!)   ; unsubscribe, keeping the UI/history
(monitor/start!)  ; idempotent subscription
;; QtDBus requires an interface or member, not an all-wildcard subscription:
(swap! monitor/interfaces conj "org.mpris.MediaPlayer2.Player")
(monitor/start!)  ; replaces subscriptions with the updated interface list
```

Redefine `format-event`, `filter-changed!`, or `receive!` in the
`jank-qt.dbus-monitor` namespace for live development. History is capped at
300 events; pause drops incoming signals. Filtering searches formatted text.
This subscribes to **broadcast signals on selected interfaces**, not private method calls/replies.
Defaults: `org.freedesktop.DBus`, `org.freedesktop.DBus.Properties`,
`org.freedesktop.Notifications`, and `org.jankqt.Demo`. The status line shows
subscription state or startup errors. QtDBus rejects an all-wildcard subscription;
add interfaces explicitly through `monitor/interfaces` and call `start!` again.
It does not use privileged `BecomeMonitor`. Scalar arguments are converted
through the kernel; unsupported compound D-Bus values may appear as nil.
Rendering replaces the text pane per signal, so this is a low/moderate-rate
interactive demo, not a high-throughput protocol analyzer.

Integration test: `./build.sh dbus-test`, then
`QT_QPA_PLATFORM=offscreen dbus-run-session -- ./target/dbus-test`.
Require the output `D-Bus monitor test passed` (jank can exit zero after an
uncaught exception). Host sandbox/SELinux policy may prevent bus access.

## 30-second start

The recommended setup uses [devenv](https://devenv.sh) with a [jank](https://github.com/jank-lang/jank) checkout at `../jank`. It provides jank, Qt 6, a C++ toolchain, and `pkg-config` from one pinned nixpkgs revision:

```sh
devenv shell
dev
# Or, without entering an interactive shell:
devenv shell -- dev
```

For a manual setup, install jank, Qt 6 Widgets development files, `pkg-config`, a C++ toolchain, and (for a Nix jank on a non-Nix host) `patchelf`, then run `./dev`. Run all headless tests with `devenv shell -- test` or `./run-tests`.

`./dev` starts the counter in JIT mode with nREPL on a background thread. Connect your editor to the port printed by jank, open `examples/jank_qt/repl_tour.jank`, and evaluate its `(comment ...)` forms in order. With an already running app, skip `qt/start!`.

Build/run the standalone counter with `./run counter`. AOT nREPL is not available in the tested jank runtime, so standalone `{:nrepl? true}` is a no-op unless `qt/nrepl-start` has been set; `./dev` installs the JIT nREPL starter.

```clojure
(require '[jank-qt.core :as qt])
(def win (qt/make :QWidget {:window-title "Hello" :layout :vbox}))
(def label (qt/make :QLabel {:text "Hello"} win))
(qt/show! win)
(qt/set! label :text "Updated from the REPL")
```


## API

- Lifecycle: `start!`, `run!`, `stop!`/`quit!`, `running?`.
- Objects: `make`, `add!`, `show!`, `destroy!`, `alive?`, `info`, `tree`, `find`, `children`.
- Properties: `get`, `set!`, `set-quiet!`, `props`, `describe`.
- Events: `(on-event! id :mouse-button-press f)` handles any QEvent type (kebab-case name) on any object through an event filter, before the object sees it. `f` gets a map (`:type`, plus `:x :y :button :modifiers` for mouse, `:key :text :auto-repeat :modifiers` for keys, `:width :height` for resize, `:delta-x :delta-y` for wheel); returning exactly `true` consumes the event. `off-event!` removes it. This replaces common PySide `mousePressEvent`/`keyPressEvent`/`closeEvent` overrides; painting is not supported.
- Object state: `(qt/assoc-state! id :k v)`, `(qt/swap-state! id f & args)`, `(qt/state id)` / `(qt/state id :k)` attach arbitrary jank data to any live object (like PySide's `self.attr`). Nothing is stored in Qt; state is dropped when the object is destroyed, and reading a dead object's state throws.
- Signals: `on!`, `off!`, `handlers`. `(on! id signal f)` replaces the signal's default handler; `(on! id signal key f)` adds a handler under `key` alongside others, and `(off! id signal key)` removes just that one. Handlers run in connection order; a throwing handler is reported and the rest still run. `handlers` returns keyword keys for default (fewest-argument) overloads and exact signature strings for other overloads, so none are hidden. These keys can be passed directly to `off!`.
- Scheduling: `later!`, `gui`, `*gui-timeout-ms*`, `on-error`.
- Batching: `(qt/batch! [[:set! a {:text "x"}] [:show! w]])` runs several `set!`, `set-quiet!`, `show!`, `destroy!`, `add!` and `assoc-state!` operations in one GUI-thread call. Ops are checked first, then run in order; a failure throws with `:index` and `:op`.

`(make cls props parent)` parents a child and adds it to the parent's layout. `:layout` accepts `:vbox`, `:hbox`, or `:grid`. `add!` accepts `{:stretch n}` or `{:row r :column c}`.

A keyword signal selects the overload with fewest arguments, so `:clicked` selects `clicked()`. Use an exact signature such as `"clicked(bool)"` to select another overload. Handlers receive signal arguments positionally.

## Names and values

| Qt | jank |
|---|---|
| `windowTitle`, `valueChanged` | `:window-title`, `:value-changed` |
| `Qt::Horizontal` | `:horizontal` |
| `Qt::AlignLeft \| Qt::AlignTop` | `#{:align-left :align-top}` |
| bool, integer, double, `QString` | boolean, integer, floating-point number, string |
| `QSize` | `{:width w :height h}` |
| `QPoint` | `{:x x :y y}` |
| `QRect` | `{:x x :y y :width w :height h}` |
| `QPointF`, `QSizeF`, `QRectF` | the same maps, with doubles |
| `QColor` | `"#rrggbb"` (`"#aarrggbb"` when translucent); writes also take names and keywords such as `:dark-blue` |
| `QStringList`, `QUrl` | vector of strings, string |
| `QModelIndex` | `{:row r :column c :model id}`, or `nil` |
| unsupported readable value | its string, or `nil` |

Read-only properties (`describe` reports them as `:read-only`) read with the same conversions and throw on write. Writing `nil` resets a resettable property and otherwise throws. `set!` preserves Qt signal behavior; `set-quiet!` uses `QSignalBlocker`. Writes from a map occur in key order. Unknown properties and invalid values throw `ex-info` with `:class`, `:prop`, and `:suggestions`.

## Threading and REPL rules

All public Qt operations are safe from any thread. Calls from outside the GUI thread are queued and waited on, up to `*gui-timeout-ms*` (default 5000). Handlers and `later!` jobs run on the GUI thread. Do long work in a `future`, then update widgets with normal API calls or `later!`; a busy GUI thread causes callers to receive a `"GUI thread busy"` exception. `jank-qt.task` runs background work with progress, cancellation and results delivered on the GUI thread (`task/start!`, `task/latest`, `task/worker`, `task/pmapv`). See [docs/qt-api/threads.md](docs/qt-api/threads.md) for Qt's threading rules, jank concurrency status and the task API.

Re-evaluating `on!` replaces that signal's handler (or the handler under the same key). Pass a var (`#'on-click`) when redefinition should take effect immediately. Use `defonce` for windows you do not want to recreate on every evaluation. Callback exceptions go to `(@on-error e ctx)` and do not terminate the app by default; `ctx` has `:kind`, `:phase` (`:handler`, `:override` or `:call`) and `:id` with `:signal` (`:override` for native overrides) or `:context`. When one of a signal's handlers throws, the others still run. An `on-error` that itself throws is reported and the app keeps running. `run!` with `{:on-error :quit}` exits and rethrows. If `run!`'s setup function throws, `run!` always stops and rethrows.

## Platform notes / spikes

Tested on Linux x86-64, Fedora 44, Qt 6.11.2, with `QT_QPA_PLATFORM=offscreen`:

- **S1:** `start!` successfully created the application and event loop on a `future`; a label was created, shown offscreen, read and written. Interactive X11/Wayland behavior was not tested in the headless environment. `start!` remains Linux-oriented; use `run!` on the main thread for portable applications.
- **S2:** AOT nREPL failed to link because this jank static runtime lacks native server/JIT symbols. `./dev` therefore uses `run-main` JIT mode; AOT applications and tests do not link nREPL.
- **S3:** 1,000 cross-thread queued property writes/reads completed successfully. The main smoke suite separately verifies 100 calls and a short-timeout error while the GUI thread sleeps.

## Limits

The class whitelist is the `JQT_CLASSES` X-macro in `src/jank_qt/kernel.hpp`; adding a class takes one entry and a rebuild. There is no QML support. Custom painting (`jank-qt.paint`) is limited to the documented display-list commands, and `ui/mount!` re-renders on watched atoms rather than providing a general reactive-state system. Optional `jank-qt.moc` adds custom QObject classes/signals through `raw` or `defqobject`; the latter supplements the whitelist with a runtime factory registry. C++ header changes require recompilation and are not REPL-redefinable (`build.sh` clears the affected module cache). Only one `QApplication` and one active event loop are supported. `start!` requires a fresh process and cannot be restarted after stopping. `run!` may be called again only on the original application thread. After the loop stops, calls from other threads fail rather than touching Qt objects on the wrong thread.
