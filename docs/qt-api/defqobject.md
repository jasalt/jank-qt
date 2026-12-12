# Defining QObject classes from ClojureNative

`cljn-qt.moc/defqobject` generates a real QObject subclass through Qt's moc.
It removes embedded C++ class syntax and callback glue without replacing Qt's
meta-object system. Requires moc when compiling/loading declarations; ordinary
AOT execution does not invoke moc.

## Raw versus DSL demos

```sh
./dev moc-demo          # existing raw C++ declarations + bridge, nREPL
./dev qobject-demo      # same counter idea, defqobject, nREPL
./dev qobject-events    # typed event source → slot → property → label
./run qobject-demo      # standalone AOT versions
./run qobject-events
./run-tests            # raw and DSL regressions
```

The raw examples remain unchanged: `examples/cljn_qt/moc_demo.jank` and
`examples/cljn_qt/dbus_monitor.jank`. They show what the generator replaces,
and remain the escape hatch for arbitrary C++ types and native integration.
The D-Bus receiver is not a DSL demo: custom D-Bus converters are not part of
this initial implementation.

## Define a class

```clojure
(ns example
  (:require [cljn-qt.core :as qt]
            [cljn-qt.moc :as moc]))

(moc/defqobject Counter
  (property value :int {:default 0 :notify changed})
  (signal changed [value :int])
  (slot advance [] #'advance!)
  (invokable resetValue [value :int] #'reset-value!))

(defn advance! [self]
  (qt/set! self :value (inc (qt/get self :value))))

(defn reset-value! [self value] (qt/set! self :value value))
```

Class names are globally unique native names, not ClojureNative vars. Define each class
in one namespace, then require that namespace elsewhere. Use an application
prefix to avoid class-name collisions. The generated type is a final QObject
subclass, unless it extends a widget base (below).

### Widget bases and virtual overrides

`extends` picks a base that `defwidget` supports (`:QWidget`,
`:QAbstractListModel`). `override` adds a virtual function from
`cljn-qt.widget/overrides`, with the same handlers, conversions and fallback
rules as `defwidget`. One class then combines a native base, overrides and
new metadata:

```clojure
(moc/defqobject Pad
  (extends :QWidget)
  (override :size-hint (fn [_] {:width 150 :height 60}))
  (override :mouse-press-event #'press!)
  (property presses :int {:notify pressed})
  (signal tapped [x :int]))

(defn press! [self e]
  (qt/set! self :presses (inc (qt/get self :presses)))
  true)
```

`(w/doc-overrides)` lists the keys. Overrides need a base other than QObject,
and required overrides (`:row-count`, `:data` for list models) must be
present. Override handlers may be functions or vars; slot handlers must be
vars. Without `extends`, nothing changes.

Member and argument names use C++ identifiers (`lastMessage`, not
`last-message`). Existing Qt APIs use kebab-case keywords (`:last-message`).
The compiler still diagnoses C++ reserved names or inherited-name conflicts.

### Types

| DSL | Native Qt/C++ | ClojureNative |
|---|---|---|
| `:int` | `int` | integer (signed 32-bit when calling/emitting) |
| `:double` | `double` | number |
| `:bool` | `bool` | boolean |
| `:string` | `QString` | string |

Parameters alternate names and types: `[text :string urgent :bool]`.
At most ten parameters; methods return void. No overloads in the DSL yet.
Unsupported types/options fail at macro expansion rather than silently
converting to nil.

### Properties

```clojure
(property count :int)                            ; default 0, countChanged(int)
(property title :string {:default "hello"})       ; default otherwise ""
(property enabled :bool {:default true})          ; default otherwise false
(property ratio :double {:default 1.5})           ; default otherwise 0.0
(property value :int {:notify changed})
(signal changed [value :int])                     ; optional explicit declaration
```

Each property generates native storage, getter, setter, Q_PROPERTY and NOTIFY.
The setter returns without emitting when `old == new`. A generated NOTIFY
takes one argument of the property's type. An explicit matching signal is
reused if it takes no arguments or exactly the property's type (the same rule
as `cljn-qt.dynamic`); otherwise it is generated. Only `:default` and `:notify` are supported options.
These are stored writable properties; no external atom backing, read-only
accessors or reset methods yet.

```clojure
(def c (qt/make :Counter))       ; within qt/run! setup or after qt/start!
(qt/get c :value)
(qt/on! c :changed println)
(qt/set! c :value 4)             ; stores and emits, unless unchanged
(qt/set-quiet! c :value 5)       ; stores without emitting
(qt/describe c)
```

This is notification, not automatic dependency tracking. Reactive libraries
can bridge it explicitly; the DSL has no dependency graph or batching.

### Slots and invokables

```clojure
(slot advance [] #'advance!)
(invokable resetValue [value :int] #'reset-value!)
```

Both generate void native method stubs. The distinction is the native Qt
method category (`Slot` versus `Method`/Q_INVOKABLE). Each handler receives
`[self-handle & converted-arguments]` and its result is ignored.

Handler vars are resolved on every call, not captured in Qt-owned memory.
Local forward references work. Existing qualified vars, including aliases,
are resolved during expansion. An unresolved qualified forward reference
must use its full namespace, not an alias. Missing/non-callable handlers are
reported through the usual native callback error boundary.

```clojure
(moc/invoke! c "advance()")
(moc/invoke! c "resetValue(int)" 10)
(moc/emit! c "changed(int)" 42)
```

Methods and signals can be named by keyword: `(moc/invoke! c :reset-value
10)`, `(moc/emit! c :changed 42)`. A keyword names the only method with that
name; for overloaded native methods it throws and lists the signatures.

`invoke!` calls a void Qt method by keyword or **exact native signature**, synchronously
on the GUI thread. `emit!` additionally requires a signal. It emits an event;
it does **not** update property storage. Both validate argument counts/types.
Methods with unsupported parameter or return types are rejected. This is not
a general replacement for all C++ interop.

Generated slot exceptions follow `qt/on-error` and the `:on-error :quit` policy
of `qt/run!`; they never unwind through Qt's event loop.

### Ownership and cleanup

```clojure
(def c (qt/make :Counter {} window)) ; parent-owned, like other Qt objects
(qt/alive? c)
(qt/off! c :changed)
(qt/destroy! c)                      ; deleteLater; handle dies after Qt processes it
```

Factory registration supplements the fixed widget whitelist. All the usual
handle, property, signal and lifetime APIs work. Do not retain a generated
object past its parent's lifetime. Qt callbacks hold no ClojureNative closures or
unrooted ClojureNative state.

## REPL workflow

From `./dev qobject-demo`, evaluate separately:

```clojure
(require '[cljn-qt.qobject-demo :as demo])
(require '[cljn-qt.core :as qt])
(demo/advance!)

(alter-var-root #'demo/advance-counter!
  (fn [_]
    (fn [self] (qt/set! self :value (+ 10 (qt/get self :value))))))

(demo/advance!)
```

The native instance and connections survive. Redefine `changed!` to change
presentation, or `advance-counter!` to change slot behavior.

Identical declarations can be repeated in one JIT session using a generated
include guard. A changed declaration fingerprint reports “restart the process”.
Do not treat this as namespace/class hot reload: change behavior via vars,
restart for native shape changes, and use one class definition per AOT program.
AOT/JIT caching still follows ClojureNative's normal rules.

## Implementation and next experiment

- `src/cljn_qt/qobject.jank`: validation and source generator (`source` is
  public for inspection).
- `src/cljn_qt/moc.jank`: macro, moc compilation, runtime invocation API and
  live-var dispatch.
- `src/cljn_qt/qobject.hpp`: native dispatch and typed Qt invocation.
- `src/cljn_qt/kernel.hpp`: additive custom factory registry.

`defqobject` currently emits C++ and calls moc; it is **not** a dynamic
PySide-style binding. The separate [runtime prototype](dynamic.md) declares properties, signals,
slots and methods without moc. It handles shape changes by building new
immutable class versions rather than changing live classes; runtime generation
does not make in-place class mutation safe.

See the [ADR](../adr/2026-12-09-defqobject-moc-backed-qobject-dsl.md) and
[raw moc guide](moc.md).
