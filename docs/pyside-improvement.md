# Beyond PySide: a ClojureNative-native API plan

[PySide parity](pyside-parity.md) asks what Python can do that we can't. This
plan asks the reverse: which PySide habits exist only because Python can't
compile C++, and what ClojureNative's [C++ interop](https://book.jank-lang.org/cpp-interop/index.html)
allows instead.

The aim is not one API that hides whether code is reflective or native. It is
a small set of explicit layers that share one set of value, lifetime and error
rules:

| Layer | Use it for | Checked |
|-------|-----------|---------|
| Data-oriented Qt (`qt/make`, `get`, `set!`, `on!`) | The default: any whitelisted or runtime class | At runtime, with suggestions |
| Typed native (`native/with`, typed connect) | Non-slot API, hot paths | When the code compiles |
| Class definition (runtime, moc, generated) | New classes, virtual overrides | Depends on the backend |
| Tasks and declarative UI | Async work, state-driven views | Built on the layers above |

## Where the PySide model fits poorly

PySide reaches Qt through runtime reflection: string signatures, `QVariant`
boxing and metadata built at runtime. Python has no other way in. Our
PySide-style backend inherits those costs:

- **String signatures** (`d/invoke! o "step()"`, `d/emit!`, `d/super`): a typo
  fails at runtime. *Now keywords:* `(d/invoke! o :step)`; strings remain for
  overloaded native methods.
- **Private headers:** `dynamic.hpp` needs `QMetaObjectBuilder`. ClojureNative can
  compile real classes instead, and `moc/raw` already runs moc while macros
  expand, in both JIT and AOT. The runtime builder is still needed in one case:
  defining classes from runtime data, including in AOT binaries.
- **Class inheritance** (`:extends`): faithful to PySide, but specs are data,
  so `(merge base-spec {...})` covers most reuse. Metadata chaining matters
  only when Qt must see the hierarchy (`qobject_cast`, QML).

What already fits Clojure: specs as data, handlers as vars (redefining at the
REPL changes live objects), paint display lists as data, `qt/state`.

## Phase 0: contracts (ADR, no new features)

Write one ADR that later phases implement. Each section below ends with a
decision to record.

### 0.1 Value representations

Today the same Qt type comes back in different shapes:

| Qt type | `qt/get` / `set!` | Signal args, `invoke!`, model (`jqt::to_jank`) | Paint |
|---------|-------------------|------------------------------------------------|-------|
| `QPoint` | `{:x :y}` | `[x y]` | flat `[x y ...]` |
| `QSize` | `{:width :height}` | `[w h]` | – |
| `QRect` | `{:x :y :width :height}` | `[x y w h]` | – |
| `QModelIndex` | – | `[row column model-id]` | – |
| QObject | id | id | – |

**Decision:**
- Public values use maps everywhere (`{:x :y}`, `{:width :height}`,
  `{:x :y :width :height}`), matching `get`/`set!`.
- `to_jank` changes to match. This is a breaking change for signal arguments,
  so list it in the changelog.
- Paint keeps flat coordinate vectors on purpose, because display lists are
  dense hot-path data. Document that as the one exception.
- Model indexes become `{:row :column :model id}`.

### 0.2 Value categories and lifetime

| Category | Representation | Lifetime |
|----------|---------------|----------|
| Plain values | Strings, numbers, keywords, maps, vectors | Immutable copies |
| QObject references | Checked integer ids | Weak; invalid after destruction (`QPointer`) |
| Borrowed native pointers | Typed pointer inside `native/with`, paint, overrides | Only for the dynamic extent of the call; must not escape |
| Native resources (`QImage`, `QByteArray`) | Owned opaque handle | Freed by a GC finalizer or `release!` (E1). GUI-thread types (`QPixmap`, `QIcon`) excluded: finalizers run on any thread |
| Arbitrary ClojureNative values in `QVariant` | GC-rooted wrapper, opaque to Qt | Alive while Qt holds a copy (E2) |

Rules:
- Never convert `QByteArray` to a string implicitly; arbitrary bytes don't
  survive text conversion. It is a native resource with explicit `->string`
  (UTF-8, throws on invalid data) and `->bytes`.
- Large implicitly shared types (`QImage`, `QPixmap`) are not converted to
  data. They copy cheaply as native values; converting them would not.

### 0.3 Errors

Users can currently meet `jank.runtime.object_ref` (ex-info),
`std::exception`, `jank.error_ref`, and asynchronous `on-error` reports.

**Decision:**
- Every public entry point throws ex-info. Native exceptions are translated at
  the layer boundary.
- Common keys: `:id :class :prop :signal :method :phase`. `:phase` is one
  of `:convert`, `:call`, `:handler`, `:override` or `:task`.
- Handler and override exceptions never unwind through Qt. They are reported
  through `on-error` with the same keys.
- When one handler fails, the remaining handlers for that signal still run.
  This is a **change**: today `dispatch!` is a plain `doseq`, so the first
  throw skips later handlers. Overrides return a declared safe value (see
  phase 3).
- **Verified:** a throwing `convert<T>::from_object` surfaces as a catchable
  `std::exception`, so conversion failures can be translated.
- **Verified hazard:** a string *literal* bypasses ClojureNative's conversion traits.
  `(cpp/lighter "nope")` used `QColor(const char *)` and quietly produced
  `#000000`, while the same value computed at runtime threw. Phase 1 must
  either route literals through the trait, for example with
  `(cpp/cast cpp/QColor ...)`, or document the difference.

### 0.4 Execution model

All synchronous calls go through `qt/gui`, which blocks the caller and can
time out. Waiting on a worker from the GUI thread while that worker calls
`qt/gui` deadlocks until the timeout ("GUI thread busy"; hit while writing
`native-test`).

**Decision:** blocking cross-thread calls remain for the REPL and simple
code. Application code uses tasks (phase 4) and batched operations, and the
GUI thread never waits on a worker.

### 0.5 JIT / AOT / REPL capabilities

| Operation | JIT / REPL | AOT | From runtime data |
|-----------|-----------|-----|-------------------|
| Runtime metadata class (`dynamic`) | yes | yes | yes |
| `defnative` declaration | yes | yes, compiled in | no |
| moc-backed class (`defqobject`, `moc/raw`) | yes; needs the moc binary while compiling | yes; no moc at runtime | no |
| Generated virtual overrides (phase 3) | yes, with staging rules | yes, compiled in | no |
| Redefining a native class in place | no: new class name | no | – |
| Redefining a handler var | yes | only with `--runtime dynamic` (the static runtime has no `eval`) | – |

Staging rules (see [gotchas](clojurenative-gotchas.md)):
- A macro cannot both declare C++ and reference it in the same expansion.
- `cpp/raw` affects one global C++ environment.
- **Verified:** evaluating `defnative` or an identical `cpp/raw` struct twice
  in one process succeeds. Repeated evaluation through nREPL
  (`require :reload`) still needs a test.

## Phase 1: shared conversions and native resources

**Goal:** one conversion layer used by `get`/`set!`, signal arguments,
`native/with` and generated classes, implementing the 0.1 representations.

- Specialize `jank::runtime::convert<T>` in a public-header
  `src/cljn_qt/convert.hpp`, included by `kernel.hpp` so every translation
  unit sees the same specializations before first use. This is a one-definition
  and include-order rule, not just a naming concern: cljn-qt owns these
  specializations.
- Types: `QString`, `QStringList`, `QColor` (string; keyword names such as
  `:red`), `QPoint(F)`, `QSize(F)`, `QRect(F)`, `QUrl`, the date and time
  types, and enums and `QFlags<T>` as keywords and keyword sets, matching
  `convert.jank`.
- Then refactor `jqt::to_jank`/`from_jank` (`kernel.hpp`) to use the same
  traits, so the QVariant path and the typed path cannot drift.
- Implement the chosen native-resource representation (E1), starting with
  `QByteArray` and `QImage`.
- Keep the explicit escapes (`cpp/jqt.qstr`, `cpp/jqt.str`) for code that wants
  no hidden conversion.
- **Tested:** with `convert<QString>`, `(cpp/greet (str "λ"))` returned the
  ClojureNative string `"hi λ"`. The method must be called on a typed pointer:
  `(.addItem c s)` failed on an untyped `object_ref`, but works inside
  `native/with`.
- **Done when:**
  - a round-trip test covers each type through both `qt/get` and `native/with`,
    including non-ASCII text;
  - invalid runtime input throws ex-info with `:phase :convert`;
  - literal input behaves the same or the difference is documented;
  - the existing suites pass after the `to_jank` change.

## Phase 2: typed native interop

**Goal:** compile-time-checked access that is pleasant enough to use from
application code, beyond `native/with`.

- **Signals:** `(qt/connect! c :QComboBox/current-index-changed f)`.
  - **Done** as `cljn-qt.native/defsignal` plus `connect!`/`disconnect!`
    ([guide](qt-api/native.md#typed-signal-connections)). They live in
    `cljn-qt.native`, not `qt/` with `qt/off!`: each signal must be declared
    with a top-level `defsignal`, because C++ is compiled per form.
    Overloads are written `(defsignal QComboBox activated [int])`.
  - Kebab-case keywords map to C++ names, as in the rest of the API.
  - Overloaded signals take an explicit parameter list, e.g.
    `[:QComboBox/activated [:int]]`.
  - Connections use the receiver as context, are keyed like `qt/on!`, and are
    removed with `qt/off!`.
  - Exact C++ spelling stays available in the escape hatch.
  - **Tested:** a public signal from the `#cpp` member pointer fired with `[0 1]`.
  - **Tested:** private signals (`QTimer::timeout`, `objectNameChanged`) connect
    when the member pointer is taken in C++ and the functor has the exact
    public arity. A variadic functor fails because Qt passes the
    `QPrivateSignal` tag.
  - So the generator emits one functor per signal arity, with argument types
    taken from `QtPrivate::FunctionPointer<S>::Arguments` minus a trailing tag.
- **Methods and constructors:** typed calls through `native/with` for
  constructors and static methods, with phase 1 conversions applied. Returned
  QObject pointers convert back to weak ids.
  - **Done:** `convert<T *>` for QObject subclasses (ids both ways, checked);
    `native/defctor` and `native/make` for typed constructors. `cpp/new`
    can't be used for Qt-owned objects: it allocates on the GC heap.
    Static methods already work through `cpp/` with the conversions
    (`(cpp/QDir.cleanPath (str "/a/../b"))`), except parameters of view types
    such as `QAnyStringView`, which can't own converted data.
- **Enums and flags:** keyword and keyword-set conversion for enum and
  `QFlags<T>` parameters (phase 1 traits).
  - **Done:** `QFlags` of registered flags convert generically; enums need a
    full specialization each (a partial one is ambiguous with ClojureNative's integer
    conversion of all enums), so `native/defenum` declares one and common
    `Qt::` enums are predeclared.
- **Batching:** `(qt/batch! [[:set! id {...}] [:make ...] ...])` applies many
  operations in one GUI-thread call, instead of one blocking round trip per
  property.
- Keep string-based `qt/on!` for runtime classes and REPL exploration.
- **Done when:** public, private and overloaded signals connect and disconnect
  by key; one handler error is reported without breaking the connection; and
  benchmark B2 shows batching beats per-call `set!`.

## Phase 3: native classes

### 3a. Curated generated overrides

**Goal:** close [parity gap 1](pyside-parity.md#1-virtual-overrides-of-native-base-classes-largest-gap)
for a known set of virtual functions, replacing the hand-written paint and
model wrappers.

```clojure
(defwidget Canvas :QWidget
  {:paint-event       #'paint!         ; (fn [id width height])
   :mouse-press-event #'press!
   :size-hint         #'size-hint})    ; returns {:width :height}
```

A uniform trampoline is not enough. Each supported virtual function gets a
registry entry describing:
- the exact C++ signature (const, reference, `noexcept`, overload);
- how its arguments convert (borrowed pointer or phase 1 value);
- how the result converts;
- its **fallback policy** when the handler is unbound, returns `:default` or
  throws. The policy is one of: the base implementation, a safe value (`0`,
  invalid `QVariant`, `false`), or *required*. Pure virtuals such as
  `rowCount` and `data` have no base implementation.

Constraints:
- Virtual functions can run during construction, before handlers or state are
  attached. Trampolines must check for that and use the fallback.
- Public names are kebab-case; native names stay internal.
- Pointer arguments are borrowed (0.2).
- Handlers are vars and can be redefined live. The override set is fixed when
  the class compiles.
- Generated overrides without `Q_OBJECT` cannot add signals, slots or
  properties. That needs 3b.
- `QThread::run` is out of scope. Running ClojureNative on Qt-created threads has
  unverified Boehm GC behaviour (see [threads](qt-api/threads.md)) and
  conflicts with the single-owner model.

**Done when:** `paint-test` and `model-test` pass unchanged on generated
classes. A new test covers the fallback, an override that throws, a
construction-time call and a pure virtual with a missing handler.

### 3b. Unified class DSL

PySide lets one class combine a native base, virtual overrides and new
metadata. Today that takes two objects. A single spec should cover the base
class, constructors, overrides, properties, signals and slots, with an
explicit backend:

| Backend | Base | Overrides | New metadata | Needs |
|---------|------|-----------|--------------|-------|
| `:generated` | Any public class | Registry (3a) | no | Public headers |
| `:moc` | Any public class | Registry (3a) | yes | moc while compiling; generalizes `defqobject`, which now hardcodes `public QObject` |
| `:runtime` | QObject / runtime classes | `:overrides` of runtime handlers | yes | Private headers |

When a spec asks for something its backend can't do, it fails with an error
naming the backend that can. Capabilities are visible, not hidden.

**Done:** [`cljn-qt.class/defclass`](qt-api/class.md) takes one data spec and
expands to `defwidget`, `defqobject` (now with `extends`/`override`) or
`dynamic/define!`. `:generated` is limited to the bases `defwidget` supports,
not "any public class": each base needs its curated override entries.

## Phase 4: tasks and asynchronous resources

**Done:** [`cljn-qt.task`](qt-api/threads.md#cljn-qttask) (`start!`, `latest`/`run!`,
`worker`, `pmapv`), tested by `task-test`. Scope:
- background work whose results are delivered on the GUI thread;
- cooperative cancellation and progress;
- "latest result wins" resources for searches and loads;
- backpressure, so producers can't flood the event queue (bounded queue or
  coalesced delivery);
- errors with `:phase :task` (0.3);
- disposal tied to an owner object's destruction.

`task-test` covers a bounded flood and checks that a cancelled task delivers
no further `:on-done`/`:on-progress` callbacks. `:on-finished` still runs
after cancellation (also when the owner was destroyed), so it must not assume
its owner is alive.

## Phase 5: declarative UI and Clojure conveniences

Built on phases 0–4. All items are done (4: keywords in `invoke!`, `emit!`
and `super` of both `moc` and `dynamic`; 5: `defclass` accepts merged spec
expressions, see [sharing members](qt-api/class.md#sharing-members-merge-specs)).
Also done: [`cljn-qt.ui`](qt-api/ui.md)
(`build`, `mount!`) following the
[reconciliation ADR](adr/2026-12-09-declarative-ui-reconciliation.md), with
grid cells, spans, spacing and margins as data. Order:

1. **Data-driven construction, not reactive:**
   `(ui/build [:QWidget {:layout :vbox} [:QLabel {:id :l :text "x"}]])`
   returns `{:root id :ids {:l id}}`.
   This is useful on its own and fixes the tree format.
2. **Design ADR for reconciliation**, covering:
   - stable identity and `:key` reordering;
   - keeping Qt-local state (selection, scroll, focus);
   - omitted property vs `nil` (omitted means "leave as is"; `nil` means reset);
   - layout moves and reparenting;
   - swapping handlers without duplicate connections;
   - render scheduling and coalescing;
   - disposing tasks and resources;
   - pure view functions vs effects;
   - incremental updates through `qt/batch!`.
3. **`ui/mount!`** implementing that ADR.
4. **Keywords instead of signature strings:** `(d/invoke! o :step)`,
   `(d/emit! o :done)`, `(d/super ::Child :step)`. This is unambiguous because
   overloads are banned. Strings stay accepted.
5. **Composition first in docs:** spec merging as the default way to share
   members; `:extends` when Qt must see the hierarchy.
6. **Data-driven layouts:** `:layout [:grid ...]` with positions as data.

## Experiments (before the dependent phase)

| Id | Question | Blocks |
|----|----------|--------|
| E1 | Can an opaque box own a native resource (`QImage *`) and free it when GC'd? **Yes:** `GC_register_finalizer_no_order` on the box frees it (999 of 1000 dropped images freed after forced collections; the reachable one survived). Implemented as [`cljn-qt.resource`](qt-api/resource.md), with `release!` for early freeing. | 0.2, phase 1 resources |
| E2 | Can a ClojureNative value stored in a `QVariant` stay GC-rooted while only Qt holds it (models, `setProperty`)? **Yes, with a root:** a plain `object_ref` in a QVariant was collected (200 of 200 freed under forced collections), because Boehm doesn't scan Qt's heap. Storing it in a `GC_malloc_uncollectable` cell shared by QVariant copies kept all 200, and freed them once Qt dropped the variants. Implemented as `jqt::rooted_value`. | parity item 3, phase 1 |
| E3 | Does repeated `defnative`/`defwidget` evaluation through nREPL `require :reload` work? **Now yes:** `defenum`, `defsignal` and `defctor` already reloaded. `defnative` and `defwidget` failed with C++ redefinition errors; they now use include guards. Reloading `defwidget` with the same shape replaces handlers; a changed base or override set throws a clear ex-info, because C++ classes can't change in a running process. | 0.5, phase 3 |
| E4 | Can a moc-backed class derive from `QWidget` and override virtuals in the same macro expansion, in JIT and AOT? **Yes**, in both: moc accepts a `QWidget` base with `defwidget`'s override members (kept out of moc's view with `Q_MOC_RUN`). `defqobject` now takes `(extends …)` and `(override …)`. | 3b `:moc` |

## Benchmarks

Add `bench/` programs and record baselines before phase 1, so implicit
conversions can't add cost unnoticed:

| Id | Measures |
|----|----------|
| B1 | `qt/get`/`set!` per call vs `native/with` |
| B2 | 100 property writes: per-call vs `qt/batch!` |
| B3 | Signal delivery through `qt/on!` vs typed connect |
| B4 | Model `data` calls over 10k rows |
| B5 | Paint display list of 10k commands |
| B6 | `QString` and container conversion, implicit vs explicit |
| B7 | Reconciling a 1k-node tree (phase 5) |

`./run bench` runs B1–B7 (`./run bench B2 B5` for some). Baseline on the
development machine (offscreen Qt, AOT `-O2`), 2026-12-09:

| Case | Per call |
|------|----------|
| B1 `qt/get` / `qt/set!` | 20 µs / 21 µs |
| B1 `native/with` getter / setter | 0.06 µs / 0.15 µs |
| B2 100 × `qt/set!` vs `batch!`, GUI thread | 2.0 ms vs 2.2 ms |
| B2 the same from a worker thread | 107 ms vs 3.0 ms |
| B3 signal to `qt/on!` vs typed `connect!` | 0.9 µs vs 1.2 µs |
| B4 `data` for 10k rows | 55 ms |
| B5 10k polylines: ClojureNative paint vs the same in C++ | 490 ms vs 430 ms (validation 16 ms) |
| B6 2000-char string, implicit vs explicit | 4.2 µs vs 4.5 µs |
| B6 1000-string vector | 190 µs |
| B7 `mount!` 1k nodes (100 rows of 9 labels) | 50–100 ms (`build`: 35–70 ms) |
| B7 render, nothing or 2 labels changed | 5–9 ms (view fn + parse: 3–5 ms) |
| B7 render, 100 keyed rows reversed | 5–9 ms |

Readings:
- Reflective property access costs ~20 µs (name lookup and metadata), about
  100× `native/with`. Fine for UI code, not for loops.
- `batch!` only pays off across threads (35× there); on the GUI thread there
  is no round trip to save.
- Typed signals are not faster than `qt/on!`; their value is compile-time
  checking.
- Paint time is dominated by Qt's antialiased raster drawing; ClojureNative adds ~12%.
- Implicit conversion costs the same as the explicit escapes.
- A 1k-node re-render costs 5–9 ms (ranges span runs on a noisy machine),
  about half of it in building and parsing the description. Matched nodes are still visited: equal props skip writes, and
  leaves skip child reconciliation. This is not a subtree cache. That fits
  interactive updates, not per-frame animation; use paint for that.

Hot paths (paint, model `data`) keep explicit, scoped C++ computation.
Implicit conversion is for ergonomics, not for inner loops.

## Out of scope

- Generated ClojureNative wrappers for all of Qt (PySide's bindings). Phases 1–3 make
  direct interop pleasant enough.
- QML registration ([parity gap 8](pyside-parity.md)), a separate track.
- Running ClojureNative on Qt-owned threads (`QThread::run`, `QtConcurrent`) until the
  threads guide's GC check passes.

## Status

| Phase | Item | Status |
|-------|------|--------|
| 0 | Contracts ADR | done ([ADR](adr/2026-12-09-native-api-contracts.md)); error `:phase` done |
| 1 | Conversions and native resources | done: values, [resources](qt-api/resource.md) (E1), ClojureNative values in `QVariant` (E2) |
| 2 | Typed interop | done; B1–B7 baselines recorded |
| 3a | Curated overrides | done: [`defwidget`](qt-api/widget.md), paint and model migrated |
| 3b | Unified class DSL | done: [`defclass`](qt-api/class.md) over `:generated`, `:moc` and `:runtime` |
| 4 | Tasks | done: [`cljn-qt.task`](qt-api/threads.md#cljn-qttask) |
| 5 | Declarative UI and conveniences | done: [`cljn-qt.ui`](qt-api/ui.md) (`build`, `mount!`), keyword method names, spec composition |
