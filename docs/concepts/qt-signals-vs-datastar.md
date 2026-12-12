# Qt signals vs reactive signals (Datastar, signaali, glimmer)

For readers who know web development (Datastar) and are new to Qt.

**Short version:** Qt signals and reactive signals share a name but are
different things. A **Qt signal is an event**. A **reactive signal**
(Datastar's `$foo`, [signaali](https://github.com/metosin/signaali), glimmer's
`r/atom`) **is a value** that keeps track of who reads it. In Qt, the closest
thing to a reactive signal is a **property together with its NOTIFY signal**,
and Qt 6's `QProperty` bindings or QML bindings when you want automatic
tracking.

## 1. What a Qt signal is

To a web developer, a Qt signal is a **DOM event**. It has a name and
arguments, and it belongs to one object:

```
QPushButton::clicked(bool)        ≈  button.addEventListener("click", …)
QLineEdit::textChanged(QString)   ≈  input.addEventListener("input", …)
```

- **signal**: something an object announces. It stores no value.
- **slot**: a function that receives it, like an event handler.
- **connect(sender, signal, receiver, slot)**: like `addEventListener`. You
  wire it by hand. Nothing is tracked for you.

jank-qt (this project) shows the raw model:

```clojure
(on! btn :clicked (fn [] ...))     ; connect a handler
(off! btn :clicked)                ; disconnect it
(set! label :text "x")             ; write a property (emits its NOTIFY signal)
(set-quiet! label :text "x")       ; write it under QSignalBlocker
```

## 2. What a reactive signal is

In Datastar:

```html
<div data-signals="{count: 0}">
  <span data-text="'Count: ' + $count"></span>
  <button data-on-click="$count++">+1</button>
</div>
```

`$count` holds a value. `data-text` reads it, and that read subscribes it
automatically.

In [glimmer](https://github.com/jasalt/jankyard/tree/master/glimmer)
([`glimmer/src/glimmer/ratom.jank`](https://github.com/jasalt/jankyard/blob/master/glimmer/src/glimmer/ratom.jank))
the same idea looks like this:

```clojure
(def count (r/atom 0))                            ; state   ≈ data-signals
(def label (r/reaction (str "Count: " @count)))   ; derived ≈ data-computed
;; a component deref'ing @label during render     ; effect  ≈ data-text / data-effect
```

The way it works: while a component renders, `*current-watcher*` is bound to
that component. Every `@cell` it reads registers that watcher. A later
`reset!`/`swap!` that changes the value (checked with `not=`) calls the
watchers again.

signaali offers the same three building blocks: state, derived values and
effects.

## 3. How they map

| Concept | Datastar / signaali / glimmer | Qt |
|---|---|---|
| Mutable state | `$count`, `r/atom`, signaali state | **Q_PROPERTY** (getter + setter + `NOTIFY` signal) |
| "It changed" | Internal, you never see it | The **NOTIFY signal**, e.g. `valueChanged(int)` |
| Subscribing | Automatic, by reading the value | **Manual `connect`** (C++/Widgets) |
| Derived value | `data-computed`, `reaction`, signaali derived | Nothing in Widgets. **QML bindings** (`text: "Count: " + count`) or C++ **`QProperty::setBinding`** track automatically |
| Effect | `data-effect`, a component re-render | A slot connected to the change signals |
| User input | `data-on-click` | Widget signals: `clicked`, `textChanged`, … |
| Skip if unchanged | `not=` check in ratom | By convention setters do `if (m_x == x) return;` before `emit` |
| Silent write | (rarely needed) | `QSignalBlocker` (jank-qt's `set-quiet!`) |
| Cleanup | Dispose effect, owner scope (glimmer's `watch-scope`) | Connections disconnect automatically when either QObject is destroyed |
| Scheduling | Batching, microtasks | Connection type: `Direct` (synchronous) or `Queued` (through the event loop, also used to cross threads) |

So **property + NOTIFY ≈ a signal whose subscriptions you wire by hand**. Qt
Widgets gives you the event half and leaves dependency tracking to you.

## 4. Practical differences

1. **No automatic tracking in Widgets.** If label text depends on A and B,
   you connect both `aChanged` and `bChanged` to one update slot yourself.
   QML and `QProperty` do track reads, as reactive libraries do.
2. **No glitch-freedom.** Qt emits synchronously, depth-first. In a diamond
   (A→B, A→C, B+C→D), D can run twice, once with a stale value. Reactive
   libraries usually aim to avoid this by updating in dependency order.
   glimmer's `reaction` is eager and push-based like reagent's, so it is
   closer to Qt in this respect, and the reconciler absorbs the cost.
3. **Signals pass arguments, not current state.** `textChanged(QString)`
   passes the new value as an argument. A reactive signal just says "this
   changed", and you read the value again.
4. **Feedback loops.** If code writes a property and you are also listening
   to that property's change signal, you can loop (the two-way binding
   problem behind Datastar's `data-bind`). Qt has two answers: the equality
   guard in setters and `QSignalBlocker`.
5. **Threads.** Datastar has one thread. Qt signals can cross threads through
   queued connections. Widgets must be touched only on the GUI thread (see
   [threads.md](../qt-api/threads.md)).

## 5. How the pieces fit in this workspace

[glimmer-qt](https://github.com/jasalt/jankyard/tree/master/glimmer-qt) is
Datastar's architecture with Qt in place of the DOM:

```
Qt signal (clicked)          ≈ DOM event
  → :on-click handler         ≈ data-on-click
    → swap! r/atom            ≈ $count++
      → watchers re-render    ≈ signal graph propagates
        → reconcile hiccup    ≈ Datastar morph/patch
          → setProperty(...)  ≈ el.textContent = …
```

Within that loop, Qt signals appear only at the edges:

- as **inputs**: widget events connected through the generic receiver in
  [`glimmer_qt/reflect.hpp`](https://github.com/jasalt/jankyard/blob/master/glimmer-qt/src/glimmer_qt/reflect.hpp);
- as **noise to suppress** while applying props. [`glimmer_qt/widget.jank`](https://github.com/jasalt/jankyard/blob/master/glimmer-qt/src/glimmer_qt/widget.jank)
  blocks signals such as a stack's `currentChanged` during an update so they
  don't trigger handlers.

Everything reactive lives in `glimmer.ratom`, which knows nothing about Qt.

jank-qt's kernel stays at the raw Qt level. Its declarative layer,
[`jank-qt.ui`](../qt-api/ui.md), re-renders a view when watched atoms change
but has no dependency tracking. A reactive library such as signaali could sit
on top of the kernel with a small bridge:

```clojure
;; Qt → reactive: a widget signal writes the state
(on! slider :value-changed (fn [v] (reset! value v)))
;; reactive → Qt: an effect writes the property, quietly to avoid echo
(effect (set-quiet! label :text (str "Value: " @value)))
```

## To remember

- Qt signal ≈ `addEventListener`
- Q_PROPERTY + NOTIFY ≈ a reactive signal whose subscriptions you wire by hand
- QML / `QProperty` bindings ≈ `data-computed`
- glimmer and signaali add the automatic dependency graph on top of Qt
