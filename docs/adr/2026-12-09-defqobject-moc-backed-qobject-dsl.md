# ADR: A moc-backed `defqobject` DSL, with a separate moc-free prototype next

- Date: 2026-12-09
- Status: Accepted; initial implementation complete

## Context

`cljn-qt.moc/raw` proves that Qt's moc can run during ClojureNative macro expansion,
with the declaration and generated implementation compiled in the same JIT or
AOT unit. It requires no generated files or separate native library.

The raw counter and D-Bus examples also expose the cost: embedded C++ class
syntax, manually boxed callback arguments, explicit live-var lookup, and
hand-written ownership/connection glue. Application behavior belongs in ClojureNative,
not in un-reloadable native method bodies.

Qt signals are events, not reactive cells. A stored property with an equality
check and NOTIFY signal provides a useful foundation for reactive adapters,
but moc does not implement dependency tracking. Nor does moc prevent tracking:
QML and Qt 6 property bindings supply that separately.

We want an ergonomic declaration language now, while preserving the raw path
for comparison and advanced native integration. A PySide-style dynamic
meta-object backend without moc will be prototyped **next**, not mixed into
this implementation.

## Decision

Add `cljn-qt.moc/defqobject`:

```clojure
(moc/defqobject DslCounter
  (property value :int {:default 0 :notify changed})
  (signal changed [value :int])
  (slot advance [] #'advance-counter!)
  (invokable resetValue [value :int] #'reset-counter!))

(defn advance-counter! [self]
  (qt/set! self :value (inc (qt/get self :value))))

(def c (qt/make :DslCounter))
(moc/invoke! c "advance()")
```

### Declaration model

- One final QObject subclass, with no custom inheritance or constructor code.
- Native class/member/argument names are unqualified C++ identifiers. The
  existing reflective API presents properties/signals as kebab-case keywords.
- Parameters use `[name type ...]`, with an initial closed type vocabulary:
  `:int`, `:double`, `:bool`, `:string`.
- Properties generate storage, getter, guarded setter, Q_PROPERTY and NOTIFY.
  The default notifier is `<property>Changed`. An explicit matching signal is
  reused; otherwise it is generated. Notifiers take exactly one argument of
  the property's type.
- Slots and invokables return void. They forward an object handle and boxed
  arguments to a live ClojureNative var. No closures or ClojureNative state are retained by Qt.
- Reject malformed declarations, unsupported types/options, duplicate names,
  invalid defaults, incompatible NOTIFY signatures and non-var handlers
  before invoking moc. Overloads are deliberately outside the initial DSL.
- `qobject/source` exposes validated source generation for inspection/testing.
  Native compiler/moc diagnostics still handle C++ reserved names and inherited
  method conflicts; this DSL is not a full C++ semantic analyzer.

### Compilation and lifecycle

`defqobject` generates a C++ declaration, invokes the existing moc helper, and
expands to one `cpp/raw` containing both declaration and moc implementation.
Slot stubs compile in that same unit, avoiding the JIT unresolved-symbol issue
found in the raw D-Bus experiment.

A small runtime factory registry supplements the fixed `JQT_CLASSES` whitelist.
The generated class registers its factory, allowing `qt/make`, `describe`,
`get`, `set!`, `set-quiet!`, `on!`, `off!`, ownership and destruction to work
unchanged. Factory names are the native class names and must be globally
unique within a process. Registration contains native function pointers, not
GC-managed values.

Calls through `moc/invoke!` and `moc/emit!` use exact native signatures, validate
arguments and dispatch synchronously on the GUI thread using public Qt APIs.
The initial API supports void methods and at most ten arguments. `emit!`
requires a signal and does not change any property's stored value.

Native callbacks use the kernel's exception boundary and `qt/on-error` policy.
Live vars are looked up on every call; replacing a var does not require
reconnecting or recreating an object.

An include guard and declaration-source fingerprint permit identical repeats
in a JIT session; a changed declaration produces a compiler diagnostic asking
for a process restart. This is not a class hot-reload implementation. In AOT,
normal one-definition rules still apply: define a class in one namespace and
require it elsewhere. Namespace recompilation and cache invalidation remain
ClojureNative's responsibility. The macro still runs moc on an identical repeat.

### Keep raw examples

Keep these as raw/native reference implementations:

- `examples/cljn_qt/moc_demo.jank`
- `examples/cljn_qt/dbus_monitor.jank` and its native D-Bus helper

Add separate DSL demos and regression tests; do not silently replace the raw
examples. Raw remains the escape hatch for arbitrary C++ types, return values,
custom inheritance and Qt modules such as D-Bus.

## Explicit non-goals

- No PySide-style runtime QMetaObject builder in this change.
- No Qt private API dependency.
- No automatic reactive dependency graph, atom-backed properties or batching.
- No arbitrary C++ type strings or custom converter registration yet.
- No QObject pointer/list/map/QVariant DSL types yet. These need explicit
  conversion, identity, ownership and GC contracts, not implicit coercion.
- No non-void callback return conversion, method overloads, inheritance,
  versioned class replacement, QML registration or custom widgets.
- No promise that a native type's shape can change in place. Even a dynamic
  backend must address connections, property indexes and existing instances.

## Alternatives

1. **Only `moc/raw`:** smallest API, but repeats mechanical bridge code and
   exposes C++ where a typed declaration would suffice. Retained as lower level.
2. **Runtime meta-object construction now:** avoids invoking moc, but needs
   additional lifecycle/ABI design and likely Qt private APIs. Defer to the next
   prototype so we can compare the same use cases against the moc baseline.
3. **A broad Qt binding/class system:** premature. Start with the counter and
   typed event/slot cases, then add conversions based on actual needs.
4. **Automatic atom-backed properties immediately:** combines notification,
   thread affinity, subscription cleanup and two possible sources of truth.
   Keep the QObject layer independent of reactive libraries.

## Consequences

Most application behavior can be edited live in ClojureNative. Native declaration shape
remains fixed and moc must be available at compilation/macro-expansion time,
not during ordinary AOT application execution. Type limitations are explicit.
The fixed kernel has one additive factory-registration seam, but is still not
a reactive or declarative UI framework.

The no-moc prototype can use this DSL as a comparison target, but backend
compatibility is an experiment, not a guarantee. A dynamic backend may require
its own API for declaring or changing class shapes.

## Validation

- Existing raw moc regression retained.
- `qobject-test` passes in both JIT and AOT: declarations, primitive argument
  conversions, property defaults, equality suppression, quiet writes, NOTIFY,
  signal emission, void slots/invokables, live var replacement, exception
  reporting, invalid calls and parent-owned cleanup.
- Identical repeated DSL declarations exercised in a fresh JIT process.
- Existing start/thread and widget smoke suites remain green.

See [the API guide](../qt-api/defqobject.md) for running examples and limits.

## Amendment: widget bases and overrides (phase 3b)

`(extends :QWidget)` and `(override :key handler)` lift two non-goals above
("inheritance", "custom widgets") for the bases `defwidget` supports. The
override members, conversions and fallback come from `cljn-qt.widget`'s
registry, so the two macros can't drift. Experiment E4 confirmed that moc
accepts these classes in JIT and AOT. Arbitrary bases, constructor code and
uncurated virtuals remain out of scope.
