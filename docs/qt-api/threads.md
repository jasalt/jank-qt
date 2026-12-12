# Threads, concurrency and parallelism

## Summary

cljn-qt uses a **single-owner model**. The GUI thread owns every Qt object,
every handler and all UI state (including atoms watched by `ui/mount!`). Other threads
compute plain immutable values and hand results back with `later!` or `gui`.

This follows Qt's rules and fits what ClojureNative supports today. The kernel needs no
new threading machinery for it. [`cljn-qt.task`](#cljn-qttask) packages the
pattern: background work whose callbacks run on the GUI thread.

References:

- [Multi-threading in Qt](https://doc.qt.io/qt-6/threads.html)
- [Threads and QObjects](https://doc.qt.io/qt-6/threads-qobject.html)
- [Multithreading technologies in Qt](https://doc.qt.io/qt-6/threads-technologies.html)
- [Qt Concurrent](https://doc.qt.io/qt-6/qtconcurrent-index.html)

## Qt's rules

- `QWidget` and its subclasses are not reentrant. Use them only from the GUI
  (main application) thread. `QCoreApplication::exec()` must run there too.
- A `QObject` lives in the thread that created it, and its events are
  dispatched by that thread's event loop. QObjects are not thread-safe.
- A child must be created in its parent's thread. Delete an object from
  another thread with `deleteLater()`, never directly.
- `QObject::connect()` and signal emission are thread-safe. Across threads,
  the default `AutoConnection` behaves as a queued connection, delivered by
  the receiver's event loop.

## What cljn-qt does today

- Every public operation may be called from any thread. Off the GUI thread,
  the call is queued with `jqt::post` and the caller waits for the result, up
  to `*gui-timeout-ms*` (default 5000 ms). On timeout the caller gets
  `"cljn-qt: GUI thread busy"`.
- `(gui f)` runs `f` on the GUI thread and returns its result.
  `(later! f)` and `(later! delay-ms f)` queue `f` without waiting.
- Signal handlers and `later!` jobs run synchronously on the GUI thread.
  Their errors go to `@on-error`.
- Native callbacks hold only integer ids and look up ClojureNative functions in
  `live-handlers` or `pending`. They never capture ClojureNative closures.
- Integer handles are only meaningful through the kernel. The kernel checks
  thread ownership for you, so a handle may be passed between threads.
  Qt object pointers must never leave the GUI thread.

Lifecycle rules (see [core](core.md#lifecycle-and-nrepl) for details):

| Situation | `gui` behaviour |
|---|---|
| On the GUI thread | Runs inline |
| Event loop started | Queues and waits |
| No application exists | Runs inline |
| Application exists but loop stopped | Throws `"cljn-qt: GUI event loop is stopped"` |

## ClojureNative concurrency status

Measured on 2026-12-08 against the live `dev dbus-monitor` nREPL (JIT):

| Feature | Result |
|---|---|
| `future` (8 in parallel) and `@future` | Works |
| `(qt/gui f)` from inside a `future` | Works |
| `promise` / `deliver`, `atom` / `swap!` | Work |
| `(deref ref timeout-ms timeout-val)` | Stub: returns `nil` even for a finished future or delivered promise |
| `future-cancel` | No effect; `future-cancelled?` stays `false` |
| `agent`, `send`, `send-off` | Throw `"TODO: port agent"` |
| `pmap`, `pcalls`, `pvalues` | Throw `"TODO: port pmap"` |
| Integer arithmetic | Wraps silently: `(+ 2147483647 1)` returns `-2147483648` ([ClojureNative#1208](https://github.com/clojurenative/clojurenative/issues/1208)) |

Consequences:

- Cancellation must be cooperative, using a flag the task checks.
- Never use timed `deref`. cljn-qt's internal `await` polls `realized?`
  instead.
- Build parallel maps from plain `future`s.
- Check numeric results of parallel work for overflow. This is upstream
  [ClojureNative#1208](https://github.com/clojurenative/clojurenative/issues/1208) (open). Values
  that fit in 32 bits are stored as `small_integer` (`i32`), and `+`/`*` on
  two of them compute in `i32`. Larger literals are 64-bit and wrap at the
  64-bit limit instead of throwing. `+'` promotes correctly:
  `(+' 2147483647 1)` returns `2147483648`. Also reproduced with a plain
  `jank run-main` script without Qt, so it is not cljn-qt specific.

## Rules for application code

1. **Only the GUI thread touches Qt objects and UI state.** The kernel
   enforces this for Qt objects. Workers send results back with `later!`.
2. **Never block the GUI thread on a worker.** Do not `@future` or
   `@promise` inside a handler or `later!` job. If a worker is waiting in
   `gui` at the same time, both sides stall until `gui` times out. Use
   callbacks instead.
3. **Only plain immutable values cross threads.** Integer handles may cross
   (see above), but prefer sending data and letting GUI-thread code resolve
   handles.
4. **Cancellation is cooperative.** Check an atom or flag between units of
   work.
5. **No locks in user code.** Workers share immutable inputs and report
   through `later!`. Atoms are enough for shared progress counters.
6. **Asynchronous Qt I/O needs no thread.** D-Bus, `QProcess`, timers and
   sockets already deliver results on the GUI event loop.

Pattern available today:

```clojure
(future
  (try
    (let [result (expensive-work input)]
      (qt/later! #(qt/set! label :text (str result))))
    (catch cpp/jank.runtime.object_ref e
      (qt/later! #(qt/set! label :text (str "failed: " (ex-message e)))))))
```

## Qt threading technologies

| Qt technology | Use from cljn-qt |
|---|---|
| Queued signal/slot delivery, `postEvent` | Already used, through `jqt::post` |
| `QThread` with a worker `QObject` (`moveToThread`) | Not needed. A `future` loop plus `later!` gives the same result |
| `QThreadPool` / `QRunnable` | C++ only (see below) |
| `QtConcurrent::run`, `mapped`, `filteredReduced` | C++ only (see below) |
| `QFuture`, `QPromise`, `QFutureWatcher` | Model for the API names: progress, results, cancel, finished |
| `QThread::idealThreadCount()` | Useful for sizing parallel maps |

### Why QtConcurrent is C++-only for now

`Qt6Concurrent` is installed and suitable for pure C++ work, such as image
scaling or parsing inside native helpers. Running **ClojureNative functions** on Qt
pool threads is not recommended yet:

- **Garbage collector (unverified).** ClojureNative uses the Boehm GC. ClojureNative's own
  `future` keeps its function and bindings on the GC-managed future object
  because `std::thread` storage is not scanned. Whether Qt-created threads
  are registered with the collector has not been tested. If they are not,
  ClojureNative values used there could be collected while still in use.
- **Conversion cost.** ClojureNative values would be copied into Qt containers and
  back.

Before allowing this, test it in a **throwaway process**: run ClojureNative code on
`QThreadPool::globalInstance()` threads while forcing heavy allocation and
GC. Never run this test in a live application.

## `cljn-qt.task`

`(require '[cljn-qt.task :as task])`. Plain ClojureNative on top of `future` and
`later!`; no kernel changes.

### `start!`: background work, results on the GUI thread

```clojure
(def t
  (task/start!
    (fn [{:keys [cancelled? progress!]}]
      (loop [i 0 acc []]
        (cond (cancelled?) ::cancelled
              (= i n)      acc
              :else        (do (progress! i n)
                               (recur (inc i) (conj acc (work i)))))))
    {:on-progress (fn [i n] (qt/set! bar {:value (quot (* 100 i) n)}))
     :on-done     (fn [v]   (show-result! v))
     :on-error    (fn [e]   (show-error! (ex-message e)))
     :on-finished (fn [_] (when (qt/alive? spinner) (qt/set! spinner {:visible false})))
     :owner       window}))   ; cancelled when window is destroyed

(task/cancel! t)   ; => true if it was running
(task/status t)    ; :running :done :failed :cancelled
```

- The work function runs in a `future`. Every callback runs on the GUI
  thread.
- Progress is coalesced: at most one progress delivery is queued, and it
  carries the latest arguments. A tight loop calling `progress!` can't flood
  the event queue.
- Cancellation, supersession, and owner disposal suppress pending GUI deliveries,
  even if the worker has already finished. `:on-finished` is the exception:
  it receives `:cancelled` if cancellation stopped a running task, otherwise
  the worker's terminal status. It must not assume its owner is alive.
- An error without `:on-error` goes to `qt/on-error` with `:phase :task`.
  Under `{:on-error :quit}` it stops `run!`. A throwing callback is reported
  the same way.
- With `:owner`, destroying that object cancels the task. A dead owner is
  rejected when the task starts.

### `latest`: newest result wins

```clojure
(defonce search (task/latest))

(defn on-query [q]
  (task/run! search #(find-matches q) {:on-done show-matches!}))
```

Each `run!` cancels the slot's previous task, so `:on-done` only ever sees the
result of the newest query. That includes a previous task that already
finished but whose `:on-done` is still queued: it is dropped, and its status
stays `:done`.

`run!` swaps the slot on the GUI thread. Call it from GUI code; from a worker
thread it blocks until the event loop runs it, and it throws once the loop
has stopped.

### `worker`: long-running producer

```clojure
(def w
  (task/worker
    (fn [{:keys [emit! cancelled?]}]
      (while (not (cancelled?))
        (emit! (poll-sensor))))
    {:on-event #(swap! state update :samples into %)   ; a vector per delivery
     :max-buffered 10000}))

(task/cancel! w)
```

This is the cljn-qt version of Qt's "worker QObject in its own QThread"
pattern, without per-thread event loops. Values emitted since the last
delivery arrive as one vector, in order, and only one delivery is queued at a
time. When `:max-buffered` values are waiting, `emit!` blocks until the GUI
thread catches up, so a fast producer slows down instead of growing memory.

### `pmapv`: parallel map

```clojure
(task/pmapv f coll)            ; inside a task; throws on the GUI thread
(task/pmapv f coll {:chunks 8})
```

Splits `coll` into `QThread::idealThreadCount()` chunks (or `:chunks`), maps
each chunk in a `future`, and returns the results in order.

### Reactive integration

A future reactive layer (Signaali-style signal → derived → effect) keeps its
graph on the GUI thread:

- A `swap!` on a reactive atom from another thread is forwarded with `later!`.
- Many changes in one event-loop turn cause one re-render.
- `r/resource` wraps `task/latest`: a new run cancels the previous one, so
  late results from older runs never arrive.

```clojure
(let [{:keys [status value]} @(r/resource #(search @query))]
  (case status
    :loading [:QLabel {:text "Searching..."}]
    :error   [:QLabel {:text "Search failed"}]
    [result-list value]))
```

## Future work

- **ClojureNative improvements:** timed `deref`, working `future-cancel`, agents,
  `pmap`, and overflow-safe integer arithmetic
  ([ClojureNative#1208](https://github.com/clojurenative/clojurenative/issues/1208)).
- **GC check:** a throwaway-process test for ClojureNative code on `QThreadPool`
  threads.
- **Native workers:** if needed, a `moc/raw` worker that emits Qt signals from
  a C++ `QThread::run()` loop (signal emission is thread-safe). Its data would
  be delivered to ClojureNative through queued connections and `dispatch!`.
