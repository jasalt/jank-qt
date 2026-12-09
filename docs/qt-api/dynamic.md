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
This was tested with Qt 6.11.2; Qt private APIs have no stable ABI guarantee.

The raw examples (`moc-demo`, `dbus-monitor`) and moc-backed DSL examples
(`qobject-demo`, `qobject-events`) remain unchanged and separate.

## Runtime definitions

```clojure
(require '[jank-qt.dynamic :as d] '[jank-qt.core :as qt])

(defn receive! [self value]
  (println "received" self value))

;; Within qt/run! setup or after qt/start!:
(d/define! "RuntimeEvents"
  {:signals [{:name "changed" :params [:int]}]
   :slots [{:name "receive" :params [:int]
            :handler 'your.namespace/receive!}]})

(def obj (qt/make :RuntimeEvents))
(qt/on! obj :changed println)
(d/emit! obj "changed(int)" 42)
(d/invoke! obj "receive(int)" 42)
(qt/describe obj)
(qt/destroy! obj)
```

`define!` is a function, not a macro: declarations may be assembled as data at
runtime. Handler symbols must be fully qualified (no alias expansion); they
are resolved on every call, so redefining the function changes behavior without
rebuilding metadata. Each slot receives the object handle and its arguments.
Callback exceptions follow the existing Qt error-reporting policy.

Names use native identifiers and must be globally unique. This API reserves
Q-prefixed class names. Identical repeated definitions are no-ops; changed
class definitions throw a restart-required error. Definitions remain registered
for the process lifetime. Parent an instance through `qt/make` for ordinary Qt
ownership and automatic connection cleanup.

## Supported surface

- Signals and void slots, maximum ten arguments.
- `:int`, `:double`, `:bool`, `:string` → int, double, bool, QString.
- Exact native signatures for `invoke!` and `emit!`.
- Existing handles, introspection, event handlers and QObject ownership.
- Inherited QObject properties, such as `:object-name`.

**Not implemented:** stored properties, return values, overloads, inheritance,
QML, arbitrary converters, queued cross-thread slot execution or shape hot
reload. API calls marshal synchronously through the existing GUI-thread gateway.
The counter demo keeps its count in a jank atom; it is not property-equivalent
to the moc DSL counter yet.

The native instance overrides Qt's meta-object dispatch and emits through
`QMetaObject::activate`. Metadata is shared by instances using native shared
ownership; no jank objects are stored in the Qt heap. This is a PySide-style
runtime metadata experiment, not a dependency on or replacement for PySide.

See the [ADR](../adr/2026-12-09-runtime-metaobject-prototype.md).
