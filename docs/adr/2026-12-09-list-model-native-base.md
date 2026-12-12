# Native list-model base with ClojureNative virtual handlers

Date: 2026-12-09

## Context

PySide parity item 5 needs QAbstractListModel virtual overrides. Runtime
meta-object registration cannot replace C++ vtable entries. Models also
require ordered begin/end notifications, rather than ordinary properties.

## Decision

Provide a separate `cljn-qt.model` namespace and one public-API native
QAbstractListModel subclass. Forward rowCount, data, setData, flags and
roleNames to ClojureNative dispatch functions. Keep per-instance handlers in object
state, resolve vars at call time, and retain no ClojureNative references in Qt.

Register a factory named CljnListModel. Since the wrapper inherits its
base meta-object without Q_OBJECT, the kernel remembers registered factory
names for introspection. Add QListView to the built-in whitelist and
QModelIndex snapshot conversion for inherited model/view signals.

Expose scoped reset/insert/remove mutations and explicit data changes.
Reordering uses reset until persistent-index remapping is implemented.
Invalid virtual results/errors pass through the existing callback policy;
C++ returns safe defaults. Models remain GUI-thread objects.

## Consequences

No moc or Qt private development headers are required. The dynamic backend
and existing DSL remain separate. This does not introduce arbitrary runtime
inheritance, table/tree support, or general value-type bindings. Mutation
callbacks must preserve Qt's model contract; balancing begin/end on an
exception is not transactional rollback of user-owned backing data.
