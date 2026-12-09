# Native Qt API access (`jank-qt.native`)

Reflection (`qt/get`, `qt/set!`, `qt/on!`, `d/invoke!`) only reaches
properties, signals, slots and `Q_INVOKABLE`s. The rest of Qt is plain C++:
`QComboBox::addItem`, `QHeaderView::setSectionResizeMode`, enums, value types.
jank's `cpp/` interop can call it directly. `jank-qt.native` adds a safe way
to get a typed pointer from an object id. Public Qt headers only.

```clojure
(require '[jank-qt.native :as n])

(n/with [c QComboBox combo]                 ; combo is an object id
  (cpp/.addItem c (cpp/jqt.qstr "one"))
  (cpp/.setSizeAdjustPolicy c cpp/QComboBox.AdjustToContents)
  (cpp/.count c))                          ; => 1, a jank value
```

`with` runs its body on the GUI thread through `qt/gui`, so it is safe from
any thread. For each binding it:

- checks that the id is an integer naming a live object (ex-info otherwise);
- `qobject_cast`s it to the class (C++ exception on a mismatch);
- binds the symbol to the typed pointer for the body only.

Several bindings are allowed: `(n/with [l QLabel a, w QWidget b] ...)`.

## Classes

QObject and every class `qt/make` knows (`QWidget`, `QComboBox`, `QLabel`, …)
are predefined. For any other public Qt class, declare it once at top level:

```clojure
(n/defnative QHeaderView)               ; #include <QHeaderView>
(n/defnative QFormLayout "QFormLayout") ; explicit header
```

`with` can't use the class name directly because jank can't call
`qobject_cast<T *>` here: neither the `#cpp` DSL form nor `cpp/cast`/
`cpp/unsafe-cast` performs the downcast. `defnative` generates `jqt::as::T(id)` instead. It is
C++ and has to be compiled before use, so put it in a top-level form ahead of
the `with` (see [gotchas](../jank-gotchas.md)).

## Converting values

| C++ | jank |
|-----|------|
| `QString` argument | `(cpp/jqt.qstr s)` |
| `QString` result | `(cpp/jqt.str q)` |
| enum argument | `cpp/QComboBox.AdjustToContents` (scoped name) |
| enum result | `(cpp/cast cpp/int e)` |
| int, double, bool | pass and return directly |
| `QObject *` result | `(cpp/jqt.id_of p)` turns it into a handle |

## Rules

- **Never keep the pointer.** Don't return it, `cpp/box` it or close over it.
  The object can be destroyed at any later point, and only the id is checked.
  Return jank values and use ids (`cpp/jqt.id_of`) to refer to objects.
- **Don't block the GUI thread on a worker** that itself calls `with` (or any
  `qt/` function): the worker waits for the GUI thread, which times out as
  "GUI thread busy". Send results back with `qt/later!`.
- Qt objects owned by jank-qt (`qt/make`, children) are destroyed by Qt
  parenting or `qt/destroy!`. Don't `delete` them through the pointer.
- Calls run unchecked native code. A wrong argument type fails at compile
  time; a logic error, such as an out-of-range index, does whatever Qt does.

Use reflection when it is enough (it is dynamic and checked); use `with`
for everything else.

`./run-tests` includes `native-test`.
