# ClojureNative issues found in cljn-qt

Bugs and gaps in ClojureNative itself, each with a minimal reproduction that needs no
Qt. They are candidates for upstream reports. [clojurenative-gotchas.md](clojurenative-gotchas.md)
has the workarounds used in this project.

**Status labels:**

- **not verified**: no matching issue found on the
  [ClojureNative tracker](https://github.com/clojurenative/clojurenative/issues) (searched
  2026-12-09). It may still be reported under other words.
- **reported**: links the upstream issue.

Checked with ClojureNative from `/nix/store/hm5i5irvlvxb81n32wfzn53k9n6hhgfh-jank-git`. Run a
repro with:

```sh
mkdir -p /tmp/jr && cat > /tmp/jr/i.jank   # paste the repro, then Ctrl-D
"$JANK" --module-path /tmp/jr run-main i
```

## 1. A variadic `fn` returned from `let` fails C++ compilation

**Status:** not verified. Related but different (both closed): `if` with a
closed-over local, [#1179](https://github.com/clojurenative/clojurenative/issues/1179);
`case` with an else branch, [#984](https://github.com/clojurenative/clojurenative/issues/984).

```clojure
(ns i)
(defn -main [& _]
  (println ((let [k 1] (fn [& _] k)))))
```

Expected `1`. Actual, in JIT and AOT:

```
error: no viable overloaded '='
  v11 = std::move(G__1160);
note: ... no known conversion from 'oref<jank::runtime::obj::jit_variadic_closure>'
      to 'const oref<jank::runtime::obj::jit_closure>'
```

| Variant | Result |
|---|---|
| `(let [k 1] ((fn [& _] k)))`, closure called inside the `let` | works |
| `(let [k 1] (fn [& _] k))` as the value of the `let` | fails |
| `(let [k 1] (fn [_] k))`, fixed arity | works |
| `(let [k 1] (fn [] k))` | works |

The `let`'s result variable seems to be typed as `oref<jit_closure>`, which
can't hold the `jit_variadic_closure` a `& args` fn produces.

Seen in cljn-qt as `{:on {:clicked (let [k @n] (fn [& _] …))}}` in a view
function. **Workaround:** give the closure a fixed arity, or bind the `fn` to a
local before returning it.

## 2. `catch :default` binds `nil`

**Status:** not verified.

```clojure
(ns i)
(defn -main [& _]
  (println (pr-str (try (throw (ex-info "boom" {})) (catch :default e e)))))
```

Expected the ex-info (as in ClojureScript). Actual: `nil`. Catching
`cpp/jank.runtime.object_ref` binds the value.

## 3. Vars have no `:ns` or `:name` metadata

**Status:** not verified. [PR #745](https://github.com/clojurenative/clojurenative/pull/745)
(merged) fixed `use-fixtures`, which read `(:ns (meta var))`, without adding
the keys.

```clojure
(ns i)
(def x 1)
(defn -main [& _]
  (println (pr-str (select-keys (meta #'x) [:ns :name]))))
```

Expected `{:ns #namespace[i], :name x}`. Actual: `{}`.

## 4. Macros see `(meta &form)` as `nil`

**Status:** not verified.

```clojure
(ns i)
(defmacro m [] (pr-str (meta &form)))
(defn -main [& _] (println (m)))
```

Expected `{:line 3, :column …}`. Actual: `nil`, so macro errors can't point at
the user's source line.

## 5. `class`, `flush` and `rseq` are unported

**Status:** not verified.

```clojure
(ns i)
(defn -main [& _]
  (println (try (class 1) (catch cpp/jank.runtime.object_ref e (ex-message e))))
  (println (try (flush) (catch cpp/jank.runtime.object_ref e (ex-message e))))
  (println (try (rseq [1 2]) (catch cpp/jank.runtime.object_ref e (ex-message e)))))
```

Actual: `TODO: port class`, `TODO: port flesh` and `TODO: port rseq`. The
second message also has a typo (`flesh`). `rseq` may be covered by the
umbrella issue [#635](https://github.com/clojurenative/clojurenative/issues/635)
("[clojure-test-suite] Pending port", open), which doesn't list it by name.

## Already reported

- Integer arithmetic wraps silently: `(+ 2147483647 1)` is `-2147483648`.
  [#1208](https://github.com/clojurenative/clojurenative/issues/1208) (open). See
  [threads.md](qt-api/threads.md).

## Not bugs

- `format` uses `std::format` syntax (`"{}-{}"`), not printf
  ([PR #831](https://github.com/clojurenative/clojurenative/pull/831)). A printf string such
  as `"%d"` comes back unchanged, with no error.
