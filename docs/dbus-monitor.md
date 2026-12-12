# D-Bus signal workbench

`./dev dbus-monitor` (standalone: `./run dbus-monitor`) is a QtDBus
session-bus signal viewer with nREPL, filtering, pause/clear controls and a
**Send demo signal** button. It needs Qt6DBus and Qt's `moc` (provided by Qt
base in devenv). The bridge is separate from the Widgets kernel. Its receiver
is declared with [`moc/raw`](qt-api/moc.md) directly in
`examples/cljn_qt/dbus_monitor.jank`; no generated header or separate moc
build step is needed.

With `./dev dbus-monitor` (JIT; the AOT binary from `./run` has no nREPL),
connect to the printed nREPL port and evaluate forms individually:

```clojure
(require '[cljn-qt.dbus-monitor :as monitor])
(monitor/ping!)
(take-last 3 @monitor/events)
(monitor/filter-changed! "org.freedesktop")
;; Change presentation without losing collected signals or rebuilding widgets:
(alter-var-root #'monitor/format-event
  (fn [_] (fn [{:keys [interface member args]}]
            (str interface "." member " " (pr-str args)))))
(monitor/render!)
(monitor/stop!)   ; unsubscribe, keeping the UI/history
(monitor/start!)  ; idempotent subscription
;; QtDBus requires an interface or member, not an all-wildcard subscription:
(swap! monitor/interfaces conj "org.mpris.MediaPlayer2.Player")
(monitor/start!)  ; replaces subscriptions with the updated interface list
```

Redefine `format-event`, `filter-changed!` or `receive!` in the
`cljn-qt.dbus-monitor` namespace for live development.

## Behaviour and limits

- History is capped at 300 events; pause drops incoming signals. Filtering
  searches formatted text.
- It subscribes to **broadcast signals on selected interfaces**, not private
  method calls/replies, and does not use privileged `BecomeMonitor`.
- Default interfaces: `org.freedesktop.DBus`, `org.freedesktop.DBus.Properties`,
  `org.freedesktop.Notifications` and `org.cljnqt.Demo`. QtDBus rejects an
  all-wildcard subscription; add interfaces through `monitor/interfaces` and
  call `start!` again. The status line shows subscription state or startup
  errors.
- Scalar arguments are converted through the kernel; unsupported compound
  D-Bus values may appear as nil.
- Rendering replaces the text pane per signal, so this is a low/moderate-rate
  interactive demo, not a high-throughput protocol analyzer.

## Integration test

```sh
./build.sh dbus-test
QT_QPA_PLATFORM=offscreen dbus-run-session -- ./target/dbus-test
```

Require the output `D-Bus monitor test passed` (ClojureNative can exit zero after an
uncaught exception). Host sandbox/SELinux policy may prevent bus access. It is
not part of `./run-tests`.
