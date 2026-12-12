# Core API (`cljn-qt.core`)

The kernel: integer object handles, kebab-case properties and signals, plain
values, replaceable handlers and synchronous GUI-thread calls.

```clojure
(require '[cljn-qt.core :as qt])
(def win (qt/make :QWidget {:window-title "Hello" :layout :vbox}))
(def label (qt/make :QLabel {:text "Hello"} win))
(qt/show! win)
(qt/set! label :text "Updated from the REPL")
```

`examples/cljn_qt/repl_tour.jank` walks through the API form by form.

## Functions

- Lifecycle: `start!`, `run!`, `stop!`/`quit!`, `running?`.
- Objects: `make`, `add!`, `show!`, `destroy!`, `alive?`, `info`, `tree`, `find`, `children`.
- Properties: `get`, `set!`, `set-quiet!`, `props`, `describe`.
- Events: `(on-event! id :mouse-button-press f)` handles any QEvent type (kebab-case name) on any object through an event filter, before the object sees it. `f` gets a map (`:type`, plus `:x :y :button :modifiers` for mouse, `:key :text :auto-repeat :modifiers` for keys, `:width :height` for resize, `:delta-x :delta-y` for wheel); returning exactly `true` consumes the event. `off-event!` removes it. This replaces common PySide `mousePressEvent`/`keyPressEvent`/`closeEvent` overrides. To draw, use [`cljn-qt.paint`](paint.md); for other virtual overrides, [`defwidget`](widget.md).
- Object state: `(qt/assoc-state! id :k v)`, `(qt/swap-state! id f & args)`, `(qt/state id)` / `(qt/state id :k)` attach arbitrary ClojureNative data to any live object (like PySide's `self.attr`). Nothing is stored in Qt; state is dropped when the object is destroyed, and reading a dead object's state throws.
- Signals: `on!`, `off!`, `handlers`. `(on! id signal f)` replaces the signal's default handler; `(on! id signal key f)` adds a handler under `key` alongside others, and `(off! id signal key)` removes just that one. Handlers run in connection order; a throwing handler is reported and the rest still run. `handlers` returns keyword keys for default (fewest-argument) overloads and exact signature strings for other overloads, so none are hidden. These keys can be passed directly to `off!`.
- Scheduling: `later!`, `gui`, `*gui-timeout-ms*`, `on-error`.
- Batching: `(qt/batch! [[:set! a {:text "x"}] [:show! w]])` runs several `set!`, `set-quiet!`, `show!`, `destroy!`, `add!` and `assoc-state!` operations in one GUI-thread call. Ops are checked first, then run in order; a failure throws with `:index` and `:op`.

`(make cls props parent)` parents a child and adds it to the parent's layout. `:layout` accepts `:vbox`, `:hbox`, or `:grid`. `add!` accepts `{:stretch n}` or `{:row r :column c}`.

A keyword signal selects the overload with fewest arguments, so `:clicked` selects `clicked()`. Use an exact signature such as `"clicked(bool)"` to select another overload. Handlers receive signal arguments positionally.

`destroy!` defers deletion to the event loop; once the loop has stopped it deletes immediately.

## Names and values

| Qt | ClojureNative |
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

Read-only properties (`describe` reports them as `:read-only`) read with the same conversions and throw on write. Writing `nil` resets a resettable property and otherwise throws. `set!` preserves Qt signal behavior and skips the write when Qt already holds an equal value (setters such as `QLineEdit::setText` would otherwise reset the cursor); `set-quiet!` uses `QSignalBlocker`. Writes from a map occur in key order. Unknown properties and invalid values throw `ex-info` with `:class`, `:prop`, and `:suggestions`.

## Threading and REPL rules

Object operations (`make`, `get`, `set!`, `on!`, `gui`, …) may be called from any thread while the event loop runs: calls from outside the GUI thread are queued and waited on, up to `*gui-timeout-ms*` (default 5000). Before an application exists they run inline; once the loop has stopped, calls from other threads throw `"cljn-qt: GUI event loop is stopped"`. Lifecycle functions have their own thread rules (see [below](#lifecycle-and-nrepl)): `run!` must be called on the application thread. Handlers and `later!` jobs run on the GUI thread. Do long work in a `future`, then update widgets with normal API calls or `later!`; a busy GUI thread causes callers to receive a `"GUI thread busy"` exception. `cljn-qt.task` runs background work with progress, cancellation and results delivered on the GUI thread. See [threads.md](threads.md).

Re-evaluating `on!` replaces that signal's handler (or the handler under the same key). Pass a var (`#'on-click`) when redefinition should take effect immediately. Use `defonce` for windows you do not want to recreate on every evaluation.

Callback exceptions go to `(@on-error e ctx)` and do not terminate the app by default; `ctx` has `:kind`, `:phase` (`:handler`, `:override` or `:call`) and `:id` with `:signal` (`:override` for native overrides) or `:context`. When one of a signal's handlers throws, the others still run. An `on-error` that itself throws is reported and the app keeps running. `run!` with `{:on-error :quit}` exits and rethrows. If `run!`'s setup function throws, `run!` always stops and rethrows.

## Lifecycle and nREPL

- `start!` runs Qt on a `future` (Linux REPL mode) and requires a fresh process; it cannot be restarted after stopping. Use `run!` on the main thread for portable applications.
- `run!` may be called again only on the original application thread. After the loop stops, calls from other threads fail rather than touching Qt objects on the wrong thread.
- Only one `QApplication` and one active event loop are supported.
- AOT nREPL is not available in the tested ClojureNative runtime, so standalone `{:nrepl? true}` is a no-op unless `qt/nrepl-start` has been set. `./dev` runs in JIT mode and installs the nREPL starter.

## Limits

The class whitelist is the `JQT_CLASSES` X-macro in `src/cljn_qt/kernel.hpp`; adding a class takes one entry and a rebuild. Classes defined with [`defqobject`](defqobject.md), [`defwidget`](widget.md) or [`dynamic/define!`](dynamic.md) are added through a runtime factory registry. There is no QML support. C++ header changes require recompilation and are not REPL-redefinable (`build.sh` clears the affected module cache).

## Platform notes

Tested on Linux x86-64, Fedora 44, Qt 6.11.2, with `QT_QPA_PLATFORM=offscreen`:

- **S1:** `start!` created the application and event loop on a `future`; a label was created, shown offscreen, read and written.
- **S2:** AOT nREPL failed to link because the ClojureNative static runtime lacks native server/JIT symbols. `./dev` therefore uses `run-main` JIT mode; AOT applications and tests do not link nREPL.
- **S3:** 1,000 cross-thread queued property writes/reads completed (`start-test`). The smoke suite separately verifies a short-timeout error while the GUI thread sleeps.
