# Declarative UI: tree format and reconciliation

Date: 2026-12-09

## Context

Phase 5 of the [plan](../pyside-improvement.md) adds data-driven UI. Qt
widgets are long-lived, stateful objects. A text field holds typed text, a
list holds its selection and scroll position, and a focused widget holds
focus. A React-style "rebuild and diff" layer must not throw that state away
on every render. It also needs answers for identity, `nil`, handlers,
scheduling and errors before any code depends on them.

## Decision

### Tree format (`ui/build`)

- A node is `[:Class props? & children]`. Children may be nested seqs (from
  `for`) and `nil`s, which are skipped.
- Props are `qt/set!` properties plus reserved keys: `:id`, `:key`,
  `:layout`, `:on`, `:cell` and `:stretch`.
- `:layout` is `:vbox`, `:hbox` or `:grid`, or `[kind {:spacing n :margins
  m}]`. A child's `:cell [row col]` or `[row col rows cols]` places it in a
  grid; `:stretch` applies in a box layout.
- `build` returns `{:root id :ids {id-keyword id}}`. A failed build destroys
  everything it created and rethrows.

### Identity

- Children match by `[class :key k]` when keyed. Otherwise they match by
  `[class position]`, where position counts earlier unkeyed siblings of the
  same class.
- A match keeps the Qt object: it gets property updates, and its children
  are reconciled.
- A child that has no match is created. A child that is no longer described
  is removed from its layout, hidden and `deleteLater`'d.
- Keys must be unique among siblings.
- Changing a node's class (or key) replaces it; so does changing the root's.
- Changing a node's layout kind (`:vbox` to `:grid`) throws. Give the node a
  new `:key` to replace it.

### Qt-local state

Updates compare the **new description with the previous description**, never
with Qt's current values. Only props whose described value changed are
written. State that the description doesn't mention, or that hasn't changed
since the last render, stays as the user left it. That covers typed text,
selection, scroll and focus.

The consequence: to force a value (for example, to clear a field after
submit), the description must change. Alternatively, write it imperatively
with `qt/set!`.

### Omitted vs `nil`

- An **omitted** prop is left as it is. Removing `:tool-tip` from the
  description doesn't clear the tooltip.
- A prop set to **`nil`** is reset to its Qt default (`QMetaProperty::reset`),
  as in `qt/set!`.

Clojure maps make "absent" and "nil" distinct, and Qt has no general notion
of a prop's "unset" value, so these semantics are explicit.

### Layout moves and reparenting

- Box layouts follow description order. A moved child is re-inserted at its
  index; nothing is recreated.
- Grid children are re-added only when their `:cell` changes.
- Moving a child to a different parent is a removal plus a creation. Qt
  state does not follow it.

### Handlers

- `:on` handlers are installed with `qt/on!` under the key `:cljn-qt.ui/on`.
  A render replaces them, so they never stack. Signals dropped from `:on` are
  disconnected.
- Handlers added with `qt/on!` under other keys are left alone.
- Closures may capture render-time values; the newest one is always used.

### Scheduling and coalescing

- `mount!` takes `{:watch [atoms]}`. A watched change queues one render with
  `later!`, and further changes before it runs are absorbed. Many `swap!`s in
  one event-loop turn cause one render.
- Watches from other threads are safe: the render always runs on the GUI
  thread.
- `render!` renders synchronously.

### Errors

A throwing view (or a prop write that fails during reconciliation) goes to
`qt/on-error` with `:phase :render`. Under `{:on-error :quit}` it stops the
loop. The rendered tree keeps its last good state. A failure part-way through
reconciliation can leave the tree partly updated; the next successful render
rebuilds the root (see the 2026-12-09 amendment below).

### Effects, tasks and resources

- View functions should be pure: they read state and return data.
- Effects belong in handlers, or in tasks owned by a widget
  (`task/start! … {:owner id}`). Those tasks are cancelled when reconciliation
  destroys the widget, through `qt/forget-hooks`.
- `unmount!` removes watches and destroys the tree.

### Performance

- Reconciliation runs inside one `qt/gui` call on the GUI thread. It does
  not use `qt/batch!`, which only helps callers on other threads.
- Cost is one description walk, plus one `qt/set!` per *changed* prop. B7
  measures it.

## Non-goals

- Fine-grained reactivity (signals, derived values). A later layer can drive
  `render!`.
- Component-local state and hooks. Use atoms and closures.
- Keyed moves across parents.
- Diffing against live Qt state.
- Item views (`QListView` rows): use models
  ([model guide](../qt-api/model.md)).

## Amendment: failed reconciliation (2026-12-09)

Parsing rejects duplicate sibling keys and tree-wide IDs before touching Qt.
A view or parse failure leaves the mounted tree alone. Failure during the
apply step can instead leave partial Qt effects. Rather than diff against
stale bookkeeping, the mount marks itself dirty and replaces its root on the
next successful render. Widget identity and local state are not preserved in
this recovery case. Construction failures dispose of partial new roots.
A mount inside a parent layout gets its rebuilt root appended to that
layout, so it may not keep its earlier position among siblings.

## Alternatives considered

- **Diff against live Qt values:** rejected. It would overwrite user edits on
  every render.
- **Recreate on any change:** rejected. It is simple, but it loses focus,
  selection and scroll, and it's slow.
- **Explicit `:unset` instead of `nil`:** rejected. `nil` already means
  "reset" in `qt/set!`, and one rule for both is easier to remember.

## Validation

`ui-test` checks the following:
- build ids, props, layout order, grid cells and `:on`;
- cleanup after failed builds;
- prop updates that keep typed text;
- keyed reorders that move rather than recreate objects;
- removal (out of the layout at once, deleted later);
- omitted props left as they are;
- handler replacement without stacking;
- coalesced watched renders;
- render errors reported with the tree kept.
