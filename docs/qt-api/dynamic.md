# Experimental runtime QObject classes (no moc)

This prototype uses Qt's private `QMetaObjectBuilder` API to construct class
metadata at runtime. One generic native QObject implementation handles all
classes. Unlike `moc/raw` and `moc/defqobject`, defining a new runtime class
neither runs moc nor compiles class-specific C++.

## Run separately

```sh
./dev dynamic-demo                  # JIT + nREPL
./run dynamic-demo                  # AOT
JQT_MOC=/nonexistent/moc ./run dynamic-test
JQT_TEST_DYNAMIC=1 ./run-tests       # includes optional private-API tests
```

Install Qt private development headers matching your Qt libraries. The build
scripts add versioned private include paths only for these dynamic targets.
Tested with Qt 6.11.2; Qt private APIs have no stable ABI guarantee.

`./dev pyside-style-demo` is a fuller example combining runtime classes
with event hooks, keyed handlers, structured values and object state.

The raw examples (`moc-demo`, `dbus-monitor`) and moc-backed DSL examples
(`qobject-demo`, `qobject-events`) remain unchanged and separate.

## Runtime definitions

```clojure
(require '[jank-qt.dynamic :as d] '[jank-qt.core :as qt])

(defn advance! [self] (qt/set! self :value (inc (qt/get self :value))))
(defn scaled [self factor] (* factor (qt/get self :value)))

;; Within qt/run! setup or after qt/start!:
(def Counter
  (d/define! "Counter"
    {:properties [{:name "value" :type :int :default 0}] ; NOTIFY valueChanged(int)
     :signals [{:name "reached" :params [:int]}]
     :slots [{:name "advance" :handler #'advance!}]
     :methods [{:name "scaled" :params [:int] :result :int :handler #'scaled}]}))

(def obj (qt/make Counter {:value 5}))
(qt/on! obj :value-changed println)
(d/invoke! obj "advance()")          ; => nil, prints 6
(d/invoke! obj "scaled(int)" 10)     ; => 60
(d/emit! obj "reached(int)" 6)
(qt/set! obj :value nil)             ; reset to default 0
(qt/describe obj)
(qt/destroy! obj)
```

`define!` is a function, not a macro: declarations are runtime data. It returns
the class keyword for `qt/make`.

### Properties

- Stored per instance, readable, writable and resettable (to `:default`).
- `qt/get`, `qt/set!`, `qt/set-quiet!`, `qt/props` and `qt/describe` work as for
  native classes. Writing an equal value does not emit NOTIFY.
- NOTIFY defaults to `<name>Changed(<type>)`. `:notify` may name an explicit
  signal that takes either no arguments or exactly the property type.
- Values are converted by Qt; `qt/set!` rejects wrong jank types.
- Not bindable (`QProperty`) and no custom getter/setter hooks; observe changes
  through NOTIFY.

Free-form jank data that Qt never needs to see belongs in object state
(`qt/swap-state!`, `qt/state`) rather than a `:variant` property.

### Slots and methods

- `:slots` and `:methods` (Q_INVOKABLE equivalents) take a handler var or a
  fully-qualified symbol. Handlers receive the object handle, then arguments.
  The var is resolved on every call, so redefinition takes effect live.
- `:result` may be `:void` (default) or a supported type; `invoke!` returns the
  converted result. A handler result of the wrong type is reported through the
  normal error policy and the caller receives the type's default value.
- Handler exceptions follow `qt/on-error` like other Qt callbacks.

### Class versions

Class shapes are immutable. Identical repeated definitions return the existing
class. Changing a definition throws unless versioning is requested:

```clojure
(d/define! "Counter" new-spec {:on-change :version}) ; => :Counter_2
(d/class-of "Counter")                                ; => :Counter_2
```

A new native class is built; existing instances keep their old metadata,
indexes and connections. Recreate objects (or the UI) from the new keyword.
There is no instance migration; that is application policy. Old class
metadata remains allocated while the process runs.

## Value types

| Type | Qt type | jank value |
|------|---------|------------|
| `:int` `:double` `:bool` `:string` | int, double, bool, QString | number, boolean, string |
| `:variant` | QVariant | nil, boolean, number, string, keyword (as string), vector, map |
| `:list` | QVariantList | vector/list/set in, vector out |
| `:map` | QVariantMap | map in; out with **string keys** (`{:a 1}` reads back as `{"a" 1}`) |
| `:object` | QObject* | object handle or nil |

Conversion is recursive. Keywords become strings because Qt has no keyword
type; atoms, functions and other jank values are rejected rather than
stringified. `:object` properties default to nil, never own their target, and
reset to nil (with NOTIFY) when the target is destroyed. Passing a handle to a
destroyed object throws.

The same conversions apply to native Qt signals and properties: QVariant,
QVariantList, QStringList, QVariantMap and QObject*-typed values now arrive as
jank values/handles (previously strings or nil) and such properties are
writable through `qt/set!`.

## Supported surface and limits

- Types: see above.
- Maximum ten parameters, no overloads; names must not shadow QObject members
  (`destroyed`, `objectName`, …). Q-prefixed class names are reserved.
- Exact native signatures for `invoke!` and `emit!`; synchronous through the
  GUI-thread gateway.
- Base class is always QObject (no widgets, no inheritance between runtime
  classes), no QML registration, no enums. Arbitrary jank values (atoms,
  functions) cannot cross into Qt.
- Runtime classes are not registered with `QMetaType`, so they cannot be used
  as argument types or in queued connections across threads by pointer.

The native instance follows moc's `qt_metacall` chaining contract and emits
through `QMetaObject::activate`. Metadata is shared by instances using native
shared ownership; no jank objects are stored in the Qt heap. This is a
PySide-style runtime metadata experiment, not a dependency on PySide.

See the [ADR](../adr/2026-12-09-runtime-metaobject-prototype.md).
