# jank gotchas

Behaviour of the jank version used by this project that differs from Clojure
and has caused real bugs here. Each entry has a reproduction; re-check it when
upgrading jank (`/nix/store/hm5i5irvlvxb81n32wfzn53k9n6hhgfh-jank-git`).

## `catch :default` does not bind the exception

`catch :default` catches everything, but the binding is always `nil`:

```clojure
(try (throw (ex-info "boom" {:a 1}))
     (catch :default e e))
;; => nil   (Clojure/ClojureScript: the ex-info)
```

The same holds for native C++ exceptions. So handler code that uses the
binding fails *inside* the catch:

```clojure
(catch :default e
  (println (ex-message e))   ; throws: expected exception_info, got nil
  (qt/stop!))                ; never reached
```

In jank-qt this made a failing test hang: the error escaped the handler before
`qt/stop!`, so the Qt event loop kept running.

**Do:** catch by type when you need the value. jank values (including
`ex-info`) and C++ exceptions are separate kinds, so handle both:

```clojure
(try (f)
     (catch cpp/jank.runtime.object_ref e   ; ex-info and other thrown jank values
       (report (or (ex-message e) (pr-str e))))
     (catch cpp/std.exception e             ; C++ exceptions, e.g. from Qt helpers
       (report (cpp/.what e))))
```

`cpp/jank.runtime.object_ref` does **not** catch C++ exceptions. jank runtime
errors are a third kind (`cpp/jank.error_ref`, no message accessor), as handled
in `src/jank_qt/core.jank`'s `call-on-gui`.

`catch :default _` is fine when the exception is ignored, e.g. a `rejects?`
test helper that only returns `true`/`false`.

Reproduction:

```sh
# in a shell where $JANK points at the jank binary
cat > /tmp/gotcha.jank <<'EOF'
(println (pr-str (try (throw (ex-info "boom" {})) (catch :default e e))))
(println (try (throw (ex-info "boom" {})) (catch cpp/jank.runtime.object_ref e (ex-message e))))
EOF
"$JANK" run /tmp/gotcha.jank   # prints: nil, then boom
```
