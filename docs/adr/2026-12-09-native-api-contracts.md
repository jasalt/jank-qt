# Value, lifetime, error and execution contracts for cljn-qt

Date: 2026-12-09

## Context

cljn-qt grew several layers: reflective (`qt/get`, `set!`, `on!`), typed
native (`native/with`), class definition (runtime, moc, native wrappers), and
planned tasks and declarative UI ([plan](../pyside-improvement.md)). Each
layer chose its own shapes and error types. The same `QPoint` came back as
`{:x :y}` from `qt/get` and as `[x y]` from a signal; errors arrived as
ex-info, `std::exception` or `jank.error_ref` depending on the path. New
layers need one set of rules to build on.

## Decision

### Values

Public values use maps for structured Qt values, everywhere:

| Qt | ClojureNative |
|----|------|
| `QPoint`, `QPointF` | `{:x :y}` |
| `QSize`, `QSizeF` | `{:width :height}` |
| `QRect`, `QRectF` | `{:x :y :width :height}` |
| `QModelIndex` | `{:row :column :model id}`, or nil when invalid |
| `QColor` | `"#rrggbb"`, or `"#aarrggbb"` when not opaque |
| `QString`, `QUrl` | string |
| `QStringList` | vector of strings |
| QObject pointer | integer id (typed interop: arguments take ids, checked with `qobject_cast`) |
| enum / flags | keyword / set of keywords (typed interop: declared enums, `Q_FLAG` flags) |

Paint display lists keep flat `[x y]` point vectors on purpose: they are dense
hot-path data, not Qt values. That is the only exception.

`QByteArray` is never converted implicitly. Arbitrary bytes don't survive a
text conversion, so callers choose `resource/utf8` (throws on invalid UTF-8)
or `resource/bytes` (vector of integers).

### Lifetime

| Category | Representation | Lifetime |
|----------|---------------|----------|
| Plain values | strings, numbers, keywords, maps, vectors | immutable copies |
| QObject references | checked integer ids | weak; invalid after destruction |
| Borrowed pointers | typed pointer inside `native/with`, paint or an override | the dynamic extent of the call only |
| Native resources (`QImage`, `QByteArray`) | opaque handle owning a heap copy (`cljn-qt.resource`) | until GC finalization or `release!`; use after release throws |
| Arbitrary ClojureNative values in `QVariant` | the value itself, opaque to Qt (`jqt::rooted_value`) | while any QVariant copy holds it (uncollectable GC cell) |

### Errors

- Every public entry point throws ex-info. Native exceptions are translated at
  the layer boundary.
- Common ex-data keys: `:id :class :prop :signal :override :method :phase` (`:prop`
  is the existing reflective-API key). `:phase`
  is one of `:convert :call :handler :override :task`.
- Handler and override exceptions never unwind through Qt. They are reported
  through `qt/on-error` with the same keys.
- When one signal handler throws, it is reported and the remaining handlers
  for that emission still run.
- `run!`'s setup fn is not a callback: if it throws, the loop stops and
  `run!` rethrows under every `:on-error` mode.
- Conversion traits throw `jqt::convert_error`, so a failure can be told apart
  from a failing call.

### Execution

All Qt access happens on the GUI thread. `qt/gui` blocks the caller and is
for the REPL and simple code. The GUI thread never waits for a worker that
itself uses `qt/gui`, because that deadlocks until the timeout. Application
code uses `cljn-qt.task` for background work and `qt/batch!` to apply many
operations in one GUI-thread call.

### Capabilities

| Operation | JIT / REPL | AOT | From runtime data |
|-----------|-----------|-----|-------------------|
| Runtime metadata class (`dynamic`) | yes | yes | yes |
| `defnative` declaration | yes | yes, compiled in | no |
| moc-backed class (`defqobject`, `moc/raw`) | yes; needs moc while compiling | yes; no moc at runtime | no |
| Generated virtual overrides (`defwidget`) | yes | yes, compiled in | no |
| Redefining a native class in place | no: use a new class name | no | – |
| Redefining a handler var | yes | only with `--runtime dynamic` | – |

A macro cannot both declare C++ and reference it in the same expansion, and
`cpp/raw` affects one global C++ environment. Evaluating the same
declaration twice in one process is accepted.

## Consequences

- Signal arguments, `d/invoke!` results and model indexes change shape. This
  is a breaking change for code that destructured `[x y]` or
  `[row column model]`.
- One conversion layer (`src/cljn_qt/convert.hpp`) serves both the reflective
  and the typed path, so the two cannot drift.
- Native resources and ClojureNative values inside `QVariant` stay unsupported until
  their experiments decide a representation.
