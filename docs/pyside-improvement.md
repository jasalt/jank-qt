# Beyond PySide: a jank-native plan

[PySide parity](pyside-parity.md) asks what Python can do that we can't. This
plan asks the reverse: which PySide habits exist only because Python can't
compile C++, and what jank's [C++ interop](https://book.jank-lang.org/cpp-interop/index.html)
does better.

## Where the PySide model fits poorly

PySide reaches Qt through runtime reflection (string signatures, `QVariant`
boxing, metadata built at runtime) because that is Python's only way in. Our
PySide-style backend inherits those costs:

- **String signatures** (`d/invoke! o "step()"`, `d/emit!`, `d/super`):
  typos fail at runtime.
- **Private headers:** `dynamic.hpp` needs `QMetaObjectBuilder`. jank can
  compile a real C++ class, even at the REPL. The runtime builder is still
  needed for one case: AOT binaries, which have no compiler at runtime, defining
  classes from runtime data.
- **Class inheritance** (`:extends`): faithful to PySide, but in Clojure specs
  are data and `(merge base-spec {...})` covers most reuse. Metadata chaining
  matters only when Qt must see the hierarchy (`qobject_cast`, QML).

What already fits Clojure: specs as data, handlers as vars (redefining at the
REPL changes live objects), paint display lists as data, `qt/state`.

## Phase 1: Qt value types convert implicitly

**Goal:** a jank value can be passed straight to a C++ method that takes a Qt
value type, and the result comes back as a jank value, with no
`cpp/jqt.qstr`/`cpp/jqt.str`.

- Specialize `jank::runtime::convert<T>` (public headers, new
  `src/jank_qt/convert.hpp`, included by `native.hpp`):

  | Qt | jank |
  |----|------|
  | `QString` | string |
  | `QStringList` | vector of strings |
  | `QByteArray` | string (UTF-8) |
  | `QColor` | `"#rrggbb"`/`"#aarrggbb"` string; also accepts keywords like `:red` |
  | `QPoint`/`QPointF` | `[x y]` |
  | `QSize`/`QSizeF` | `[w h]` |
  | `QRect`/`QRectF` | `{:x :y :width :height}` |
  | `QVariant` | the existing `convert.jank` mapping |

- Replace hand-written `qstr`/`str` calls in `native` and `paint`
  where the type is known.
- **Tested:** with `convert<QString>`, `(cpp/greet (str "λ"))` returned a jank
  string `"hi λ"`. The method must be called on a typed pointer: `(.addItem c s)`
  failed on an untyped `object_ref`, but works inside `native/with`.
- **Risk:** jank applies these conversions globally, so two libraries
  specializing the same type would collide. Document that jank-qt owns these.
- **Done when:** `native-test` uses no `qstr`/`str`, and a round-trip test
  covers each type, including a non-ASCII string and invalid input (which
  must throw ex-info).

## Phase 2: compile-time-checked signal connections

**Goal:** `(qt/connect! c QComboBox/currentIndexChanged (fn [i] ...))` checks
that the signal exists and converts its arguments by C++ type when the code
compiles. PySide can't check either at compile time.

- Template `jqt::connect(obj, member-ptr, f)` with a functor that converts
  each argument through phase 1's traits, connected with the receiver context
  so it's cleaned up when the object dies. Errors go through `jqt::guard`.
- A macro builds `#cpp (:&member T signal)` and the `native/with` cast.
- **Tested:** `#cpp (:&member QComboBox currentIndexChanged)` resolved,
  Qt deduced the signal type, and the handler received `[0 1]`.
- **Blocker:** private signals (`QTimer::timeout`, `objectNameChanged`) carry a
  `QPrivateSignal` tag, and jank's generated cast names it, which fails to
  compile. Try deducing the member pointer inside C++ (pass the class and
  signal name to a macro emitting `&T::signal`), or drop the tag in the
  functor's arity.
- Keep string-based `qt/on!` for dynamic classes and the REPL.
- **Done when:** public and private signals connect, one handler error is
  reported without breaking the connection, and disconnect works by key like
  `qt/off!`.

## Phase 3: generated native subclasses for virtual overrides

**Goal:** close [parity gap 1](pyside-parity.md#1-virtual-overrides-of-native-base-classes-largest-gap)
in general, replacing the hand-written paint and model wrappers with one
macro.

```clojure
(defwidget Canvas QWidget
  {:paintEvent    #'paint!        ; (fn [self painter event])
   :mousePressEvent #'press!
   :sizeHint      #'size-hint})   ; returns [w h] via phase 1
```

- The macro emits `struct Canvas : QWidget { void paintEvent(QPaintEvent *) override; ... }`
  through `cpp/raw`. Each override calls its var through `jqt::guard`, and
  falls back to the base implementation when the var is unbound or the
  handler returns `:default`.
- Pointer arguments (`QPainter *`, events) are valid only during the call,
  under the same lifetime rule as `paint` and `native/with`.
- Register a factory like `defqobject` does, so `qt/make :Canvas` works.
- Handlers are vars, so redefining one at the REPL changes live widgets. The
  override set is fixed when the class compiles; changing it needs a new
  class name, as `defqobject` already requires.
- Public headers only, works in AOT binaries, no moc.
- Then re-implement `paint` and `model` on top of it, and check that their
  existing tests pass unchanged.
- **Done when:** `paint-test` and `model-test` pass on generated classes, and
  a new test covers the base-class fallback, an override that throws, and
  `QThread::run`.

## Phase 4: Clojure-idiomatic surface

Independent items, in order of value:

1. **Declarative UI.** A hiccup-like tree kept in sync with an atom:
   `(qt/mount! root (fn [state] [:QWidget {:layout :vbox} [:QLabel {:text (:title state)}]]))`.
   Diff by position and `:key`, then apply with `qt/set!`, `make` and
   `destroy!`. This fills the README's "reactive-state, declarative-mount"
   gap, and should come with an ADR.
2. **Keywords instead of signature strings:** `(d/invoke! o :step)`,
   `(d/emit! o :done)`, `(d/super ::Child :step)`. This is unambiguous
   because overloads are banned. Keep accepting strings for compatibility.
3. **Composition first in docs:** present spec merging as the default way to
   share members, and `:extends` for when Qt must see the hierarchy.
4. **Data-driven layouts:** `:layout [:grid ...]` with row and column
   positions as data.

## Out of scope

- Generating per-class jank wrappers for all of Qt (PySide's bindings).
  Phases 1–3 make direct interop pleasant enough that this isn't needed.
- QML registration ([parity gap 8](pyside-parity.md)), which is a separate
  track.

## Status

| Phase | Item | Status |
|-------|------|--------|
| 1 | Qt value-type conversions | `QString` tested |
| 2 | Signal connections checked at compile time | public signals tested; private signals blocked |
| 3 | Generated native subclasses | planned |
| 4 | Declarative UI, keyword signatures, composition docs, layouts | planned |
