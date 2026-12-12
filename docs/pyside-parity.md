# PySide parity: gaps in the moc-free runtime backend

Status of `cljn-qt.dynamic` (see [guide](qt-api/dynamic.md),
[ADR](adr/2026-12-09-runtime-metaobject-prototype.md)) against typical
PySide application patterns. Ordered by how often a gap blocks real apps.

For where ClojureNative can go beyond PySide, see the
[improvement plan](pyside-improvement.md).

| # | Gap | Feasibility | Status |
|---|-----|-------------|--------|
| 1 | Multiple handlers per signal | cheap | done (keyed handlers) |
| 2 | Event hooks via event filters | cheap | done (`on-event!`) |
| 3 | QVariant / list / map / QObject* types | moderate | done |
| 4 | Per-object ClojureNative state | cheap | done (`qt/state`) |
| 5 | Model base classes (QAbstractListModel) | per-class native wrapper | list model on `defwidget`; [guide](qt-api/model.md) |
| 6 | Widget base classes, paintEvent | per-class native wrapper | curated `defwidget` overrides; [guide](qt-api/widget.md) |
| 7 | Threads / queued delivery | needs design | background work done ([`cljn-qt.task`](qt-api/threads.md#cljn-qttask)); runtime classes across threads open |
| 8 | QML registration | hard, separate track | open |
| 9 | Runtime class inheritance | moderate | done (`:extends`, `:overrides`, `super`) |
| 10 | Non-slot Qt API coverage | via `cpp/` interop | done (`native/with`); [guide](qt-api/native.md) |
| 11 | Private-header packaging | inherent | accepted |

## 1. Virtual overrides of native base classes (largest gap)

PySide apps override virtual functions Qt calls internally: `paintEvent`,
`mousePressEvent`, `resizeEvent`, `closeEvent`, `keyPressEvent`;
`QAbstractListModel.rowCount`/`data` for model/view; `QThread.run`,
`QValidator.validate`, `QSyntaxHighlighter.highlightBlock`.

Runtime classes always derive from QObject. Runtime metadata cannot fix this:
virtuals are C++ vtable dispatch, not meta-object lookup.

- **Cheap partial step:** event filters. A handler installed on an existing
  object sees its events (mouse, key, resize, close, …) and may consume them.
  Covers most input handling; not painting.
- **Done:** `on-event!`/`off-event!` install a per-object filter for any
  QEvent type with typed maps for mouse, wheel, key and resize events; `true`
  consumes. Works on all objects. Paint events can be observed but not drawn
  into (no QPainter access), so custom painting still needs item 6.
- **Done (curated):** [`defwidget`](qt-api/widget.md) generates a subclass
  of QWidget or QAbstractListModel overriding a curated set of virtuals
  (events, size hints, paint, list-model methods). Paint and model are built
  on it.
- **Full solution:** one native trampoline class per supported base
  (QWidget, QAbstractListModel, QAbstractTableModel, …) forwarding a chosen
  virtual set to ClojureNative handlers. This is what PySide's Shiboken generates for
  every class.

## 2. Value types

PySide passes QColor, QPoint, QDateTime, QByteArray, lists/dicts,
enums/flags, QObject*, and arbitrary Python objects. The runtime backend
originally supported only int, double, bool and QString.

- **Done:** `:variant`, `:list`, `:map`, `:object` in the runtime backend,
  recursively converted; QObject* as handles, auto-nulled when the target dies.
  Native Qt signals/properties of these types convert too.
- **Done:** any other ClojureNative value (atoms, functions) passes through a
  `:variant` as itself, GC-rooted while Qt holds it (`jqt::rooted_value`,
  experiment E2). Qt can carry it but not interpret it.
- Remaining difference: `:map` keys come back as strings. See the
  [value types table](qt-api/dynamic.md#value-types).

## 3. Per-object ClojureNative state

`self.foo = anything` is natural in Python. **Done:** `qt/state`,
`qt/assoc-state!` and `qt/swap-state!` attach any ClojureNative value to any live
object. State lives in a ClojureNative atom keyed by handle (Qt holds no ClojureNative
references) and is dropped by the existing destruction hook. Use properties
when the value must be visible to Qt (bindings, NOTIFY, introspection).

## 4. Multiple connections per signal

`qt/on!` stored one handler per (object, signal); a second call replaced the
first. PySide allows many connections and disconnecting a specific one.
**Done:** `(on! id signal key f)` adds keyed handlers; `(off! id signal key)`
removes one. Unkeyed `on!` still replaces only the default handler, keeping
REPL re-evaluation idempotent. Keys play the role of PySide connection
handles. Applies to all objects, not just runtime classes.

## 5. Threads

Worker QObjects moved to threads and queued signals back to the GUI are
common. Here delivery is direct, calls marshal synchronously to the GUI
thread, and runtime classes are not metatype-registered. **Done:**
[`cljn-qt.task`](qt-api/threads.md#cljn-qttask) covers the worker pattern
(`start!`, `latest`, `worker`, `pmapv`) with `future`s and results delivered
on the GUI thread. Still open: queued delivery of runtime-class signals
across threads and handler thread affinity.

## 6. QML

`QmlElement`-style registration of runtime types needs private QML
registration and an engine setup. NOTIFY support helps. Separate track.

## 7. Inheritance between runtime classes

PySide has `class B(A)` and `super()`. **Done:** `:extends` chains the
runtime QMetaObjects. Inherited properties, signals, slots and methods work on
subclass instances, and `:overrides` replaces an inherited handler.
`d/super` calls the base implementation, and `d/instance-of?`/`d/superclass`
cover `isinstance`/`__bases__`. Only runtime classes can be bases; native
virtuals still need item 1's wrappers. See the
[guide](qt-api/dynamic.md#inheritance).

## 8. Non-slot Qt API

PySide exposes the entire API. Reflection reaches only properties, signals and
invokables (QPainter, `QLayout::addWidget`, … are not reachable). **Done:**
`cljn-qt.native/with` binds an object id to a checked, typed C++ pointer for
one body, on the GUI thread. The body then calls any public method through
ClojureNative's `cpp/` interop. `defnative` adds classes beyond the built-in set. Still
missing: per-class ClojureNative wrappers, which PySide's generated bindings provide.
Painting has its own scoped API ([paint](qt-api/paint.md)).

## 9. Packaging

The runtime backend needs Qt private headers matching the installed Qt
(`qt6-qtbase-private-devel` on Fedora). PySide avoids this by shipping
matched builds. Accepted cost of the experiment; moc remains the fallback.

## Demo

`examples/cljn_qt/pyside_style_demo.jank` (`./dev pyside-style-demo`) uses
items 1–4 together; `test/cljn_qt/pyside_style_test.jank` drives it with real
mouse and key events. It also uses the native paint widget (item 6) to draw
saved strokes in blue and the in-progress stroke in orange. Its test renders
the widget to an image and checks pixels.

| Feature | In the demo |
|---|---|
| Keyed handlers | `strokesChanged` has `:status`, `:title`, `:stats`; the checkbox adds/removes only `:log` |
| Event hooks | canvas press/move/release record strokes; window key-press handles Ctrl+Z and Escape, other keys pass through |
| Value types | `strokes` (`:list`), `stats` (`:map`), `tool` (`:object`, nulled when the button dies); `summary` takes a list and returns a map |
| Object state | in-progress stroke and undo history, PySide's `self.current`/`self.undone` |

## Remaining

Items 1–6 and 9–10 are done. Open: runtime classes across threads (7), QML
(8), table/tree model bases and per-class ClojureNative wrappers for non-slot API.
