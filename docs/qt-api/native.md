# Native Qt API access (`cljn-qt.native`)

Reflection (`qt/get`, `qt/set!`, `qt/on!`, `d/invoke!`) only reaches
properties, signals, slots and `Q_INVOKABLE`s. The rest of Qt is plain C++:
`QComboBox::addItem`, `QHeaderView::setSectionResizeMode`, enums, value types.
ClojureNative's `cpp/` interop can call it directly. `cljn-qt.native` adds a safe way
to get a typed pointer from an object id. Public Qt headers only.

```clojure
(require '[cljn-qt.native :as n])

(n/with [c QComboBox combo]                 ; combo is an object id
  (cpp/.addItem c (str "one"))             ; ClojureNative string -> QString
  (cpp/.setSizeAdjustPolicy c cpp/QComboBox.AdjustToContents)
  (cpp/.count c))                          ; => 1, a ClojureNative value
```

`with` runs its body on the GUI thread through `qt/gui`, so it is safe from
any thread. For each binding it:

- checks that the id is an integer naming a live object (ex-info otherwise);
- `qobject_cast`s it to the class (C++ exception on a mismatch);
- binds the symbol to the typed pointer for the body only.

Several bindings are allowed: `(n/with [l QLabel a, w QWidget b] ...)`.

## Classes

QObject and every class `qt/make` knows (`QWidget`, `QComboBox`, `QLabel`, …)
are predefined; declaring them is a no-op. For any other public Qt class,
declare it at top level. Repeating a declaration (`require :reload`) is
harmless, as for `defenum`, `defsignal` and `defctor`:

```clojure
(n/defnative QHeaderView)               ; #include <QHeaderView>
(n/defnative QFormLayout "QFormLayout") ; explicit header
```

`with` can't use the class name directly because ClojureNative can't call
`qobject_cast<T *>` here: neither the `#cpp` DSL form nor `cpp/cast`/
`cpp/unsafe-cast` performs the downcast. `defnative` generates `jqt::as::T(id)` instead. It is
C++ and has to be compiled before use, so put it in a top-level form ahead of
the `with` (see [gotchas](../clojurenative-gotchas.md)).

## Converting values

cljn-qt teaches ClojureNative's interop (`jank::runtime::convert<T>`, in
`src/cljn_qt/convert.hpp`) to convert common Qt value types both ways, using
the same shapes as `qt/get`:

| C++ | ClojureNative |
|-----|------|
| `QString` | string |
| `QStringList` | vector of strings |
| `QPoint`, `QSize`, `QRect` | `{:x :y}`, `{:width :height}`, `{:x :y :width :height}` (integers) |
| `QPointF`, `QSizeF`, `QRectF` | the same maps (numbers) |
| `QColor` | `"#rrggbb"`/`"#aarrggbb"`; arguments also take names and keywords (`:dark-blue`) |
| `QUrl` | string |
| int, double, bool | pass and return directly |
| registered enum (see below) | kebab-case keyword: `Qt::AlignLeft` ↔ `:align-left` |
| registered flags (`Qt::Alignment`) | set of keywords; arguments also take a keyword, any collection or an integer mask |
| other enums | `cpp/QComboBox.AdjustToContents` in; `(cpp/cast cpp/int e)` out |
| `QObject *` and subclasses | id (nil for null); arguments take an id or nil, checked with `qobject_cast` |

Arguments convert implicitly; so do results returned from the body.
Where ClojureNative needs the C++ type explicitly (for example `cpp/.resize`'s
overloads), use `(cpp/cast cpp/QSize {:width 64 :height 48})`.

A value that doesn't fit throws `jqt::convert_error` (a `std::exception`):

```clojure
(try (n/with [w QWidget id] (cpp/.resize w (cpp/cast cpp/QSize {:width 1.5 :height 2})))
     (catch cpp/jqt.convert_error e (cpp/.what e)))
```

Pointer results become ids only where they cross into ClojureNative: at the end of a
`with` body, or when bound with `let`. Inside a C++ expression such as
`(cpp/.parentWidget x)` passed straight to another call, the pointer stays
native. An argument with the wrong class or a dead id throws
`jqt::convert_error`. No ownership changes hands: an unparented object
returned from C++ lives until `qt/destroy!`, and a parented one belongs to
its parent.

### Constructing objects

ClojureNative's `cpp/new` allocates on the GC heap, but Qt frees owned objects with
`delete`, which crashes. Declare typed constructors instead:

```clojure
(n/defctor QToolBar [] [QString QWidget*])    ; top level: one vector per overload
(def bar (n/make QToolBar (str "Tools") window))  ; id, on the GUI thread
```

Arguments convert as above. Repeating a declaration is harmless. Static
methods need no declaration: `(cpp/QDir.cleanPath (str "/a/../b"))`.
Parameters of view types such as `QAnyStringView` (`QColor::fromString`)
don't convert; wrap them in a `cpp/raw` function taking `QString`. Classes in
`qt/make`'s built-in list don't need `defctor`.

### Enums and flags

Enums convert to keywords once declared. ClojureNative's own conversion turns every
enum into an integer, so keywords need an explicit specialization per enum:

```clojure
(n/defenum QComboBox InsertPolicy)            ; top level, before first use
(n/with [c QComboBox combo]
  (cpp/.setInsertPolicy c :insert-at-top)
  (cpp/.insertPolicy c))                       ; => :insert-at-top
```

- Common `Qt::` enums are already declared: `Orientation`, `CheckState`,
  `SortOrder`, `ScrollBarPolicy`, `FocusPolicy`, `CursorShape`, `TextFormat`,
  `ContextMenuPolicy`, `ItemDataRole`, `Key`, `WindowModality`,
  `ToolButtonStyle`, `CaseSensitivity`. Redeclaring any enum is harmless.
- Flags types registered with `Q_FLAG` (`Qt::Alignment`,
  `Qt::KeyboardModifiers`, …) convert without a declaration. Results are sets
  of single-bit keys, as with `qt/get`: `:align-center` reads back as
  `#{:align-h-center :align-v-center}`. Bits without a key stay in the set as
  one integer.
- Integers still pass through (`(identity 2)`; a bare literal is a native
  `int`, which doesn't convert to an enum). An enum value with no key reads
  back as an integer.
- Unknown keys throw `jqt::convert_error` listing the valid keys.
- Declare an enum before any `defsignal` or `with` that uses it; a
  declaration after the first use is a C++ error. Only enums registered with
  `Q_ENUM`/`Q_ENUM_NS` can be declared (checked at compile time).

**String literals bypass the conversion.** ClojureNative passes a literal to C++ as
`const char *`, so Qt's own constructors handle it: a function taking
`QColor` given the literal `"nope"` receives an invalid (black) color without
an error. Values computed at runtime always go through the checked
conversion. When the
difference matters, use a runtime value (`(str "...")`) or
`cpp/cast` to the Qt type.

`QByteArray` is deliberately not converted: arbitrary bytes are not text.
`cpp/jqt.qstr` and `cpp/jqt.str` remain for code that wants no implicit
conversion.

## Typed signal connections

`qt/on!` finds signals by name at runtime. `defsignal` and `connect!` check
them when the code compiles instead, and convert arguments by C++ type:

```clojure
(n/defsignal QComboBox currentIndexChanged)   ; top level, before use
(n/defsignal QComboBox activated [int])       ; overload: parameter types
(n/defsignal QTimer timeout)                  ; private signals work too

(n/connect! combo :QComboBox/current-index-changed #(println "index" %))
(n/connect! combo :QComboBox/current-index-changed :log #(log! %))  ; named
(n/disconnect! combo :QComboBox/current-index-changed :log)
(n/disconnect! combo :QComboBox/current-index-changed)              ; all
```

- A misspelled signal or wrong parameter list is a compile error at the
  `defsignal`.
- Signal names are kebab-case keywords namespaced by the declaring class, as
  written in `defsignal` (`QObject objectNameChanged` gives
  `:QObject/object-name-changed`, usable on any QObject).
- `(connect! id signal f)` replaces the default handler, like `qt/on!`;
  named handlers sit alongside it. Qt keeps only integers; handlers stay in
  ClojureNative, so re-evaluating `connect!` with a new function never stacks
  connections.
- Arguments use the shared conversions (`QPoint` → `{:x :y}`, `QString` →
  string). Each `defsignal` instantiates C++ for its argument types, so
  types without a conversion fail to compile at the `defsignal`.
- Private signals such as `QTimer::timeout` carry a `QPrivateSignal` tag that
  can't be named outside the class; `defsignal` drops it from the handler's
  arguments.
- Handler errors go to `qt/on-error` with `:phase :handler`; the connection
  stays. Destroying the object drops its handlers.
- Like `defnative`, `defsignal` compiles C++, so it must be a top-level form
  ahead of its first `connect!`.

## Rules

- **Never keep the pointer.** Don't return it, `cpp/box` it or close over it.
  The object can be destroyed at any later point, and only the id is checked.
  Return ClojureNative values and use ids (`cpp/jqt.id_of`) to refer to objects.
- **Don't block the GUI thread on a worker** that itself calls `with` (or any
  `qt/` function): the worker waits for the GUI thread, which times out as
  "GUI thread busy". Send results back with `qt/later!`.
- Qt objects owned by cljn-qt (`qt/make`, children) are destroyed by Qt
  parenting or `qt/destroy!`. Don't `delete` them through the pointer.
- Calls run unchecked native code. A wrong argument type fails at compile
  time; a logic error, such as an out-of-range index, does whatever Qt does.

Use reflection when it is enough (it is dynamic and checked); use `with`
for everything else.

`./run-tests` includes `native-test`.
