# One class spec, three backends

`cljn-qt.class/defclass` describes a Qt class as data and picks the backend
that builds it:

```clojure
(require '[cljn-qt.class :as cls] '[cljn-qt.moc])

(defn hint [_] {:width 150 :height 60})
(defn bump! [self n] (qt/set! self :total (+ n (qt/get self :total))))

(cls/defclass Pad
  {:backend :moc
   :extends :QWidget
   :overrides {:size-hint #'hint}
   :properties [{:name "total" :type :int :default 0 :notify "totalChanged"}]
   :signals [{:name "pinged" :params [:string]}]
   :slots [{:name "bump" :params [:int] :handler #'bump!}]})

(qt/make :Pad {} window)
```

`defclass` evaluates to the class keyword. It expands to the backend's own
form, so everything in that backend's guide still applies.

| Backend | Expands to | Base | Overrides | New metadata | Needs |
|---|---|---|---|---|---|
| `:generated` | [`defwidget`](widget.md) | `:QWidget`, `:QAbstractListModel` | yes | no | public headers |
| `:moc` | [`defqobject`](defqobject.md) | those, or `:QObject` | yes | `:int :double :bool :string`, void handlers | moc at compile time; require `cljn-qt.moc` |
| `:runtime` | [`dynamic/define!`](dynamic.md) | QObject, or a runtime class by name (`:extends "Base"`) | no | all dynamic types, typed results | private headers; require `cljn-qt.dynamic` |

`capabilities` holds this table as data.

## Choosing a backend

- `:generated`: customize a widget or list model by overriding virtuals
  (`:size-hint` etc.) without new Qt metadata. Cheapest: public headers only.
- `:moc`: overrides plus new properties, signals, slots or `Q_INVOKABLE`
  methods with simple types (`:int :double :bool :string`), void var handlers.
  Can also extend `:QObject`.
- `:runtime`: full dynamic types, methods with typed results, or extending
  another runtime class (`:extends "Base"`). Classes can be redefined in a
  live process. No virtual overrides; needs private headers and a running Qt
  application.

## Spec keys

- `:backend`: required. There is no default, so the cost of a backend
  (moc, private headers) is always visible.
- `:extends`: a base keyword, or a runtime class name string for `:runtime`.
  Omitted means QObject.
- `:overrides`: `{key handler}` from `cljn-qt.widget/overrides`. Needs a
  widget base.
- `:properties`: `[{:name :type :default :notify}]`.
- `:signals`: `[{:name :params}]`, where `:params` is a vector of types.
- `:slots`, `:methods`: `[{:name :params :handler :result}]`. `:moc` builds
  methods as `Q_INVOKABLE` and needs var handlers (`#'f`). `:result` other
  than `:void` needs `:runtime`.
- `:on-change`: `:version` (only `:runtime`). A changed shape then creates a
  new class version instead of throwing.

Names are native identifiers (`"lastValue"`). Qt APIs show them as
kebab-case keywords (`:last-value`).

## Sharing members: merge specs

Specs are data, so the default way to share members is to merge maps, not to
inherit:

```clojure
(def counting
  {:properties [{:name "total" :type :int :default 0}]
   :slots [{:name "bump" :params [:int] :handler #'bump!}]})

(cls/defclass Counter
  (merge-with into counting {:backend :moc :signals [{:name "reset" :params []}]}))

(cls/defclass CounterPad
  (merge counting {:backend :moc :extends :QWidget :overrides {:size-hint #'hint}}))
```

A non-literal spec is evaluated when the form expands, also in AOT builds.
Its handlers must be vars (`#'f`), because a plain function value can't be
written into generated code. Everything it refers to (`counting`, `bump!`)
must be defined earlier in the file or in a required namespace.

Use `:extends` (`:runtime`, with a runtime class name) only when Qt itself
must see the hierarchy: `dynamic/instance-of?`, `qobject_cast`, or inherited
handlers that `dynamic/super` should call.

## Capability errors

A spec its backend can't build fails at macro expansion. The message says what
is missing and which backends could build it; `(ex-data e)` has `:needs` and
`:supported-by`:

```clojure
(cls/defclass Bad {:backend :generated :extends :QWidget
                   :properties [{:name "a" :type :int}]})
;; defclass: backend :generated can't build properties; use :moc
```

## Backend differences that remain

- `:generated` and `:moc` classes exist when the namespace is compiled.
  `:runtime` classes are created when `defclass` runs, which needs a running
  Qt application. Evaluate it inside `run!` setup or later.
- Shape changes: `:generated` and `:moc` need a fresh process. `:runtime` can
  create versions through `dynamic/define!` with `{:on-change :version}`.
- Method calls: `moc/invoke!` for `:moc`, `dynamic/invoke!` for `:runtime`
  (which returns typed results).

## REPL workflow

Behavior is live on every backend: handlers passed as vars (`#'f`) are
resolved on every call, so redefining the function takes effect immediately.
Instances and connections survive. `:generated` can also swap override
handlers with `w/set-handlers!`.

Shape (base, overrides, properties, signals, slots, methods) is where the
backends differ:

| | `:generated` | `:moc` | `:runtime` |
|---|---|---|---|
| Re-evaluate the same definition | replaces handlers | no-op | returns the existing class |
| Change the shape | throws; new name or restart | throws; restart | throws; or a new version with `:on-change :version` |
| Existing instances | unchanged | unchanged | keep the old class; recreate them from the new keyword |
| Class built | at compile time (C++) | at compile time (moc + C++) | when `define!` runs, no compiler |

With `:on-change :version` in a `:runtime` spec, a changed shape creates a
new class (`:Pad_2`) and `defclass` returns its keyword.
`dynamic/class-of` returns the latest version.
Old versions stay allocated and instances are not migrated. Runtime
subclasses pick up a new base version only when they are redefined.

In practice: on `:generated` and `:moc`, iterate on handlers and restart for
shape changes. Use `:runtime` while the shape is still changing, then move to
`:moc` or `:generated` once it settles, if the spec fits their limits.

## Whole programs on `:runtime`

An application can use `:runtime` as its only class backend, PySide-style:
native widgets for the UI, runtime classes for state and logic (models,
controllers, services). `./dev pyside-style-demo` is built this way.

Runtime classes always root at QObject, so widget-side customization comes
from public-header helpers instead of subclasses:

| Need | Use |
|---|---|
| UI | whitelisted native widgets via `qt/make` (properties, signals, layouts) |
| Mouse, key, resize, close events | `qt/on-event!` |
| Custom drawing | [`paint/make`](paint.md) |
| List model | [`model/make`](model.md) |
| Per-object ClojureNative data | `qt/state`, `qt/swap-state!` |

Use `:generated` or `:moc` instead when you need a real widget subclass, a
virtual those helpers don't cover, or no dependency on private headers.

Limits of an all-`:runtime` program:

- Classes exist only after Qt starts, so they are defined in `run!` setup,
  not at namespace load.
- No QML registration or enums. Runtime classes aren't registered with
  `QMetaType`, so they can't be signal/slot argument types or pass by pointer
  through queued cross-thread connections.
- Qt private API (`QMetaObjectBuilder`): no stable ABI, tested with Qt 6.11.2,
  and users need matching private headers. The backend is experimental.
- New widget types still mean a `JQT_CLASSES` entry and a rebuild, whatever
  the backend.

AOT builds (`./run dynamic-demo`) and the full REPL workflow, including
class versions, work.
