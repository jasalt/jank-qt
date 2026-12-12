# Implementation plan: `cljn-qt`, a minimal and REPL-friendly Qt kernel for jank (now ClojureNative)

> **Historical.** The original implementation plan for the kernel, kept for
> reference; it predates the jank → ClojureNative rename. Several non-goals
> below (declarative UI, custom painting, event filters) have since been
> built; see the [README](README.md) for the current state.

**For:** a coding agent working in a jankyard checkout (`jasalt/jankyard`), creating a new sibling directory `cljn-qt/`.
**Scope:** step 1 of the previous design (the generic C++ kernel), plus the thin jank data API needed to use it from a REPL. Out of scope here: the reactive core, declarative `ui/mount!`, and a glimmer backend. Those later layers will build on this one.
**Sources to reuse (MIT, keep attribution):** `glimmer-qt/src/glimmer_qt/bridge.hpp`, `reflect.hpp`, `reflect.jank`, `widget.jank` (`dispatch!`, `forget!`, `qobject-cast`), `build.sh` (the Qt flags and the Nix workaround), and `test/glimmer_qt/smoke_test.jank` (as the harness pattern).

---

## 0. Goals and non-goals

**Goals**
1. Any Qt widget class in a short whitelist can be created, configured, wired and inspected from jank, using **keywords, maps, sets and functions**. App code never handles pointers or `QString`.
2. Everything works **from an nREPL session while the app runs**: each public function moves its work onto the GUI thread, waits for it, and returns the result to the calling thread.
3. **Re-evaluating code is safe.** Calling `on!` again replaces the handler rather than adding a second one. Handlers given as vars (`#'f`) pick up a redefinition. A handler that throws is reported and the app keeps running.
4. A **small, fixed C++ kernel** (about 400 lines, no code per widget class beyond the class whitelist). All behaviour lives in jank.

**Non-goals (for now):** reactive state, hiccup or declarative UI, QML, custom paint widgets, event filters (stretch goal M7), multiple `QApplication`s, macOS-specific threading.

---

## 1. Target usage (the contract)

### 1.1 REPL tour (`examples/cljn_qt/repl_tour.jank`, all inside `(comment ...)`)

```clojure
(require '[cljn-qt.core :as qt])

;; If you started with `./dev`, the app is already running. From a plain `jank repl`:
(qt/start!)                                   ; GUI thread + event loop (Linux, see S1)

;; --- build ------------------------------------------------------------------
(def win (qt/make :QWidget {:window-title "Scratch" :layout :vbox}))
(def lbl (qt/make :QLabel {:text "Hello"} win))      ; 3rd arg: parent (added to its layout)
(qt/show! win)

;; --- properties: kebab-case keywords, plain values ----------------------------
(qt/set! lbl :text "Hello from the REPL")
(qt/get lbl :text)                            ;=> "Hello from the REPL"
(qt/set! lbl {:alignment #{:align-center}     ; flags are sets
              :style-sheet "font-size: 24px"})
(qt/get lbl :alignment)                       ;=> #{:align-h-center :align-v-center}
(qt/set! win :size {:width 360 :height 200})  ; QSize as a map

;; --- discovery --------------------------------------------------------------
(qt/describe :QSlider)
;=> {:class "QSlider"
;    :props   {:minimum :int, :maximum :int, :value :int,
;              :orientation #{:horizontal :vertical}, ...}
;    :signals {:value-changed [:int], :slider-moved [:int], ...}}
(qt/set! lbl :txt "x")
;; ExceptionInfo: QLabel has no property :txt. Did you mean :text?

;; --- events: signal args arrive positionally ----------------------------------
(def btn (qt/make :QPushButton {:text "Click me"} win))
(def n (atom 0))
(qt/on! btn :clicked #(qt/set! lbl :text (str "Clicks: " (swap! n inc))))
(qt/on! btn :clicked #(qt/set! lbl :text "replaced"))   ; replaces, doesn't stack

(defn on-click [] (qt/set! lbl :text "via var"))
(qt/on! btn :clicked #'on-click)                ; redefine on-click later: takes effect at once
(qt/off! btn :clicked)

(def s (qt/make :QSlider {:orientation :horizontal :maximum 100} win))
(qt/on! s :value-changed #(qt/set! lbl :text (str "Value " %)))
(qt/set! s :value 42)                         ; fires :value-changed, as in Qt
(qt/set-quiet! s :value 0)                    ; doesn't (QSignalBlocker)

;; --- time and threads ---------------------------------------------------------
(qt/later! 1000 #(qt/set! lbl :text "a second later"))
@(future (qt/get lbl :text))                  ; works from any thread

;; --- errors don't kill the app ------------------------------------------------
(qt/on! btn :clicked #(throw (ex-info "oops" {:why :demo})))
;; click → prints: cljn-qt: handler :clicked on #7 threw: oops {:why :demo}
(reset! qt/on-error (fn [e ctx] (println "custom:" (ex-message e) ctx)))

;; --- inspect and tear down ----------------------------------------------------------
(qt/info lbl)       ;=> {:id 2, :class "QLabel", :object-name "", :parent 1, :alive? true}
(qt/tree win)       ;=> [:QWidget {:id 1} [:QLabel {:id 2 :text "..."}] [:QPushButton {:id 7 ...}] ...]
(qt/find win "count")                         ; by objectName (:object-name prop)
(qt/destroy! btn)
(qt/alive? btn)                               ;=> false (after Qt deletes it)
```

### 1.2 Minimal app (`examples/cljn_qt/counter.jank`, at most 25 lines)

```clojure
(ns cljn-qt.counter
  (:require [cljn-qt.core :as qt]))

(defn ui []
  (let [win (qt/make :QWidget {:window-title "Counter" :layout :vbox})
        lbl (qt/make :QLabel {:text "Count: 0" :object-name "count"} win)
        btn (qt/make :QPushButton {:text "+1" :object-name "inc"} win)
        n   (atom 0)]
    (qt/on! btn :clicked #(qt/set! lbl :text (str "Count: " (swap! n inc))))
    (qt/show! win)))

(defn -main [& _]
  (qt/run! ui {:nrepl? true}))   ; GUI on the main thread, nREPL on a background thread
```

---

## 2. Design decisions (keep these unless a spike disproves them)

| Topic | Decision | Why |
|---|---|---|
| Object handles | **Integer ids.** C++ keeps a `std::unordered_map<long long, QPointer<QObject>>` and stores the id on each object as the dynamic property `_jqt_id`, so a pointer can be mapped back to its id | jank fns can't pass native pointers. Integers print, sit in maps and never dangle. Removes the "unbox in the outermost `let`" AOT bug noted in the glimmer-qt README |
| Names | Properties are kebab-case keywords (`windowTitle` → `:window-title`). Signals are kebab keywords (`valueChanged` → `:value-changed`). Enum keys are kebab keywords (`Qt::AlignHCenter` → `:align-h-center`). Flags are sets of keywords. Classes are keywords (`:QLabel`) | Idiomatic data and a 1:1 mapping, using `kebab`/`pascal` from `reflect.jank` |
| Values | bool, int, double and string as-is. Enum ↔ keyword; flags ↔ set. `QSize` ↔ `{:width :height}`, `QPoint` ↔ `{:x :y}`, `QRect` ↔ `{:x :y :width :height}`, `QColor` ↔ `"#rrggbb"`. `nil` → `QMetaProperty::reset` when the property is resettable, otherwise an error | Covers most widget properties. Anything else reads as its string, or throws on write |
| Writing | `set!` behaves as Qt does: signals fire. `set-quiet!` writes under a `QSignalBlocker` | A REPL user expects Qt's own behaviour. The later reactive layer uses the quiet version |
| Signal overloads | `on!` with a keyword picks the overload with the **fewest parameters** (`:clicked` → `clicked()`). A signature string selects one exactly: `(qt/on! b "clicked(bool)" f)` | `#(...)` handlers with no args then work for `clicked` |
| Handlers | One per (id, signal), kept in a jank atom `{id {method-index f}}`. `on!` replaces and `off!` removes. Qt's connection holds only `(id, method-index)` and calls the var `cljn-qt.core/dispatch!` | Re-evaluating is safe, and the GC never has to see into Qt's heap |
| Destruction | `QObject::destroyed` calls `cljn-qt.core/forget!`, which drops that id's handlers and registry entry. `destroy!` = `deleteLater` | No leaks; matches glimmer-qt |
| Errors in callbacks | A `guard` (from `bridge.hpp`) catches all three exception kinds and calls `cljn-qt.core/callback-error!`, which calls `@qt/on-error` (default: print and continue). In `run!` with `{:on-error :quit}`, the error is rethrown after the loop exits | REPL-friendly by default and strict when asked |
| Threads | Every public jank fn goes through `(gui f)`. It runs `f` inline when already on the GUI thread or when no app exists yet (before `start!`/`run!`). Otherwise it posts the job and waits (§2.1) | Lets the REPL call Qt safely |
| Layouts | Pseudo-prop `:layout` with `:vbox`, `:hbox` or `:grid`. `(qt/make cls props parent)` adds the child to the parent's layout. `(qt/add! parent child opts)` takes `{:stretch n}` or, for a grid, `{:row r :column c}` | Enough to build windows. Other layouts can come later |

### 2.1 Synchronous calls from another thread

jank's `(deref p timeout val)` isn't implemented yet (see the glimmer README), and `Qt::BlockingQueuedConnection` has no timeout and can deadlock. Instead:

```clojure
(defn- call-on-gui [f]
  (let [p (promise)]
    (post! 0 (fn [] (deliver p (try [:ok (f)] (catch :default e [:err e])))))
    ;; poll like glimmer.ratom/deref-blocking; default timeout from *gui-timeout-ms* (5000)
    (let [[k v] (await-realized p *gui-timeout-ms*)]
      (case k :ok v :err (throw v) :timeout (throw (ex-info "cljn-qt: GUI thread busy" {...}))))))
```

- `post!` stores the job in a jank map by id; Qt queues only the id. This is the same as glimmer-qt's `later!`/`run-job!`.
- **Caveat:** `(catch :default e ...)` binds nil in jank (glimmer README). Catch `cpp/jank.runtime.object_ref`, `cpp/jank.error_ref` and `cpp/std.exception` separately, and wrap the last two in `ex-info`, so the REPL thread gets a meaningful exception.
- Calls made before the event loop starts wait on a `loop-ready` promise. It's delivered by the first job posted from `exec` (spike S3).

---

## 3. Layout

```
cljn-qt/
  README.md                      quick start, REPL tour, value table, threading notes
  LICENSE                        MIT, crediting glimmer-qt
  build.sh                       from glimmer-qt/build.sh, without GLIMMER; module path src:examples:test
  dev                            launches `jank repl` (JIT) with Qt flags and module path; or runs
                                 the AOT counter with nREPL (whichever the S1/S2 spikes support)
  run-tests                      QT_QPA_PLATFORM=offscreen ./run smoke-test
  src/cljn_qt/kernel.hpp         C++ kernel (§4)
  src/cljn_qt/core.jank          public API (§5)
  src/cljn_qt/convert.jank       naming and value conversion (kebab/pascal, enum/flags/QSize maps)
  examples/cljn_qt/counter.jank
  examples/cljn_qt/repl_tour.jank
  test/cljn_qt/smoke_test.jank
```

---

## 4. C++ kernel (`kernel.hpp`, namespace `jqt`)

All functions take and return only `long long`, `int`, `bool`, `double`, `char const*` or `object_ref`. **No pointer crosses into jank.** Everything except `post` and `on_gui_thread` must run on the GUI thread; in debug builds, check and throw.

| Function | Notes / source |
|---|---|
| `void ensure_app()` | From `bridge.hpp` `app()`: static argc/argv, `new QApplication` on first call |
| `int exec()` / `void quit()` / `bool on_gui_thread()` | `QThread::currentThread() == qApp->thread()` |
| `long long make(char const* cls, long long parent)` | Class whitelist X-macro from `reflect.hpp`, plus `QWidget`, `QMainWindow`, `QDialog`, `QTimer`. Returns 0 for an unknown class. Registers the id |
| `long long id_of(QObject*)` (internal) | Reads `_jqt_id`, assigning an id the first time an object is seen |
| `bool alive(id)`, `object_ref class_name(id)`, `long long parent(id)`, `object_ref children(id)` (vector of ids), `long long find(id, char const* object_name)` | `findChild` via the `cpp/dsl` pattern in `automation.jank`, or do it in C++ |
| `void destroy(id)` | `deleteLater()` |
| `int prop_count(id)`, `object_ref prop_name(id,i)`, `object_ref prop_kind(id,i)` | From `reflect.hpp`. Add the kinds `"size" "point" "rect" "color"`, and report read-only properties as `"read-only"` rather than `"other"` |
| `object_ref read(id, char const* prop)` | `read_prop` + `to_jank`. Returns enums and flags as **key strings** (the jank side turns them into keywords or sets). Returns size/point/rect as a small vector `[w h]` etc., which jank turns into maps |
| `bool write_bool/int/real/str(id, prop, v, bool quiet)`, `write_size(id,prop,w,h,quiet)`, `write_point`, `write_rect`, `write_color(id,prop,char const*,quiet)`, `bool reset(id, prop, quiet)` | From `reflect.hpp` `write_*`, with the `QSignalBlocker` made optional via `quiet` |
| `int method_count(id)`, `object_ref signal_info(id,i)` → `nil` or `[name signature param-type-names]` | So jank can choose an overload |
| `bool connect(id, int method_index)` | `receiver` from `reflect.hpp`, keyed by method index. Calls `cljn-qt.core/dispatch!` with `(id, method-index, args)` |
| `bool disconnect(id, int method_index)` | Optional; `off!` can also just drop the handler (the connection then does nothing) |
| `void set_layout(id, char const* kind)`, `bool layout_add(parent, child, int stretch, int row, int col)` | `QVBoxLayout`, `QHBoxLayout` or `QGridLayout` with margins kept. Return false when the parent has no layout |
| `bool post(long long job, int delay_ms)` | From `bridge.hpp` `post`, but posted to `qApp` (not a window) and calling `cljn-qt.core/run-job!`. Thread-safe with a mutex |
| `guard`, `call_var`, `str`, `qstr` | From `bridge.hpp`. `guard` calls `cljn-qt.core/callback-error!(value kind message ctx)` |
| Track `destroyed` | From `bridge.hpp` `track`, calling `cljn-qt.core/forget!` |

**Keep out of the kernel:** glimmer's box, scroll, group, form and spacer helpers, tab and stack child operations, combo items, fonts and colours as special cases. The data API either doesn't need them or gets them through properties.

---

## 5. jank API (`cljn-qt.core`)

```
;; lifecycle
(start!) (start! opts)        ; Linux/REPL: GUI thread on a future; returns when the loop runs
(run! setup-fn) (run! setup-fn {:nrepl? bool :on-error :print|:quit})   ; main-thread app
(stop!)  quit!                ; leave the loop; run! returns
(running?)

;; objects
(make cls) (make cls props) (make cls props parent)    → id
(add! parent child) (add! parent child {:stretch n | :row r :column c})
(show! id) (destroy! id) (alive? id) (info id) (tree id) (find root object-name) (children id)

;; properties
(get id k) (set! id k v) (set! id {k v ...}) (set-quiet! id k v) (set-quiet! id {..})
(props id)                     ; map of all readable props with current values
(describe cls-or-id)           ; {:class :props {k kind} :signals {k [param-types]}}, cached per class

;; signals
(on! id signal f) (off! id signal) (handlers id)   ; signal: keyword or "sig(nature)"

;; scheduling
(later! f) (later! ms f)       ; async, GUI thread
(gui f)                        ; sync helper, used by every fn above; public for advanced use
(def on-error (atom print-error))
(def ^:dynamic *gui-timeout-ms* 5000)

;; called from C++ (public, but not part of the user API)
(dispatch! id method-index args) (forget! id) (run-job! job) (callback-error! value kind msg ctx)
```

Implementation notes:
- `describe` makes a throwaway instance on the GUI thread (as `reflect/class-spec` does), reads its metadata and caches the result in `(defonce class-cache (atom {}))`. `set!` and `get` look the kind up there, so validation and "did you mean" cost one map lookup.
- "Did you mean": rank the known property keywords by shared prefix, then by edit distance, and show the top 3.
- `set!` with a map applies the writes in key order. A later layer can add a `:together`-style order for range properties (see glimmer-qt's range props); not needed now.
- `tree` reads `:object-name` plus a few common properties (`:text`, `:window-title`, `:value`) when present, and never fails on read-only properties.
- Ids print as plain numbers. `info` is the human-readable view.

---

## 6. Milestones (each ends with something runnable; commit after each)

**S. Spikes first (≤ ½ day; report results before M1)**
- **S1:** Can a plain `jank repl` session create a `QApplication` on a `future` thread and run `exec()` there, on Linux under X11 and under Wayland or offscreen? Expect Qt's "not created in the main() thread" warning. Record whether widgets show and respond.
- **S2:** Can an AOT-built binary start nREPL with `jank.nrepl.server.core/background-main` and evaluate code that loads modules? Does it need the JIT inside the binary? If S2 fails, `./dev` uses JIT mode (`jank run-main cljn-qt.counter`, with nREPL started from `-main`).
- **S3:** A cross-thread `gui` call: from a `future`, post a job, poll a promise, deliver the result. Check it under `QT_QPA_PLATFORM=offscreen` with 1,000 calls in a loop, with no crash and no GC problems.

  **Stop and report** if S1 and S2 both fail: the REPL-first goal would need a different approach (for example nREPL middleware that evaluates on the GUI thread).

**M1. Kernel skeleton plus lifecycle:** `ensure_app`, `make`, registry, `alive`, `destroy`, `exec`/`quit`, `post`, `guard`; jank `run!`, `start!`, `later!`, `gui`, `make`, `show!`. *Demo:* an empty window opened from the REPL.
**M2. Properties:** read and write for every kind, `convert.jank`, `describe`, `props`, "did you mean", `set-quiet!`. *Demo:* the property section of the tour.
**M3. Signals:** method listing, overload choice, receiver, `dispatch!`, `on!`/`off!`/`handlers`, `forget!` on `destroyed`. *Demo:* the event section of the tour.
**M4. Layouts and inspection:** `:layout`, `add!`, `children`, `find`, `info`, `tree`.
**M5. Errors and threads:** `callback-error!`, `on-error`, `run!` `:on-error :quit`, timeout errors, the `loop-ready` gate.
**M6. Examples, tests, README** (§7, §8).
**M7 (stretch):** a generic event filter, `(qt/on-event! id :mouse-press f)` with an event map `{:type :x :y :button :key :text}`, plus invoking slots by name: `(qt/call! id :clear)` for slots with no arguments.

---

## 7. Tests (`test/cljn_qt/smoke_test.jank`, offscreen, AOT)

Reuse glimmer-qt's harness (`steps!`, `check`, a backstop timer). Required checks:

1. **Round trips** for bool (`:enabled`), int (`:maximum`), real (`QDoubleSpinBox :value`), string (`:text`), enum (`:orientation`), flags (`:alignment`), size (`:minimum-size`), colour (if a widget has a colour property; otherwise skip it).
2. **Unknown property and wrong type** throw `ex-info` with `:class`, `:prop` and `:suggestions`.
3. **Signals with arguments:** `:value-changed` receives an int, `:text-changed` a string, `:clicked` (no args) works with `#(...)`. Exact signatures work.
4. **Replace and remove:** after a second `on!`, a click runs only the new handler; after `off!`, nothing runs; `(handlers id)` reflects both.
5. **Var handlers:** redefine the var (`alter-var-root`), click, and the new definition runs.
6. **`set!` vs `set-quiet!`:** the handler fires once vs zero times.
7. **Destruction:** `destroy!`, let the loop turn, then `alive?` is false, the handler map no longer has the id, and `(info id)` reports `:alive? false`.
8. **Error isolation:** a throwing handler calls the custom `on-error` with the exception, and the next step still runs. With `:on-error :quit`, `run!` rethrows.
9. **Cross-thread:** 100 `qt/get` and `qt/set!` calls from a `future` give correct results. A GUI job that sleeps longer than `*gui-timeout-ms*` makes a cross-thread call throw "GUI thread busy".
10. **Counter example:** driven by the ids from `find`, using `set!`/`on!` only (no glimmer automation).

`run-tests` must exit non-zero on any failure, as glimmer's runner does.

---

## 8. Documentation (README)

- A 30-second start: `./dev` → connect the editor → evaluate `repl_tour.jank` form by form.
- A naming and value conversion table (§2).
- **Threading rules:** all `qt/*` fns are safe from any thread. Handlers run on the GUI thread. Long work belongs in a `future` that writes back with `qt/later!`. A busy GUI thread makes REPL calls time out after `*gui-timeout-ms*`.
- **REPL rules:** re-evaluating `on!` replaces the handler; pass `#'f` for live redefinition; `defonce` the windows you build.
- **Known limits:** the class whitelist lives in C++ (adding a class means one line plus a rebuild); no `moc`, so no new signals; the `start!` mode is Linux only (S1); C++ can't be redefined at the REPL.

---

## 9. Acceptance criteria

- [ ] Spikes S1 to S3 written up in `README.md` ("Platform notes"), with the outcome of each.
- [ ] Every form in `repl_tour.jank` evaluates in order from a connected editor and gives the documented results.
- [ ] `counter.jank` is ≤ 25 lines and builds and runs with `./run counter`.
- [ ] `./run-tests` passes offscreen; the checks in §7 are present.
- [ ] `kernel.hpp` is ≤ ~450 lines with no per-class code beyond the whitelist X-macro. `core.jank` + `convert.jank` are ≤ ~500 lines.
- [ ] No jank fn takes or returns a native pointer, and no Qt-owned callback captures a jank object (only ids and indices).
- [ ] The README covers §8.

## 10. Pitfalls already known (from glimmer-qt's notes)

- `cpp/raw` can't be redefined: put C++ in `kernel.hpp`, included by namespaces with `(:include "cljn_qt/kernel.hpp")`. After editing a header, clear `target/_cache` (build.sh already does this).
- `cpp/cast` refuses int → enum and downcasts. Do these in C++, or use the `QVariant` trick (`qobject-cast` in `widget.jank`).
- `QString`'s `!=` doesn't resolve from jank; compare in C++ or after converting to jank strings.
- Jobs queued with `deleteLater()` must run before exit: after `exec` returns, call `sendPostedEvents(nullptr, QEvent::DeferredDelete)` (`destroy_window` in `bridge.hpp`).
- `(catch :default e ...)` binds nil: catch the three kinds separately (§2.1).
- Static members can't be called through an instance: use `(cpp/QCoreApplication.quit)`.
- With a Nix-built jank on a non-Nix distro, reuse `build.sh`'s patchelf and loader handling unchanged.
