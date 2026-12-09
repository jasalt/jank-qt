# TODO

## defclass: pass `:on-change` to `:runtime`

`defclass` calls `dynamic/define!` without options
(`src/jank_qt/class.jank`), so changing a `:runtime` class's shape throws
instead of creating a version.

- Accept `:on-change` in the spec (`:runtime` only) and pass it as
  `{:on-change ...}` to `define!`.
- `check!` rejects it for `:generated` and `:moc` with the usual capability
  error.
- Test: redefining with `:on-change :version` returns `:Name_2`.
- Update `docs/qt-api/class.md` (Spec keys, REPL workflow).
