# One class spec, three backends

`jank-qt.class/defclass` describes a Qt class as data and picks the backend
that builds it:

```clojure
(require '[jank-qt.class :as cls] '[jank-qt.moc])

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
| `:moc` | [`defqobject`](defqobject.md) | those, or `:QObject` | yes | `:int :double :bool :string`, void handlers | moc at compile time; require `jank-qt.moc` |
| `:runtime` | [`dynamic/define!`](dynamic.md) | QObject, or a runtime class by name (`:extends "Base"`) | no | all dynamic types, typed results | private headers; require `jank-qt.dynamic` |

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
- `:overrides`: `{key handler}` from `jank-qt.widget/overrides`. Needs a
  widget base.
- `:properties`: `[{:name :type :default :notify}]`.
- `:signals`: `[{:name :params}]`, where `:params` is a vector of types.
- `:slots`, `:methods`: `[{:name :params :handler :result}]`. `:moc` builds
  methods as `Q_INVOKABLE` and needs var handlers (`#'f`). `:result` other
  than `:void` needs `:runtime`.

Names are native identifiers (`"lastValue"`). Qt APIs show them as
kebab-case keywords (`:last-value`).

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
