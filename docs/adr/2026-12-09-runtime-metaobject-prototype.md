# ADR: Separate moc-free runtime meta-object prototype

- Date: 2026-12-09
- Status: Experimental prototype implemented
- Predecessor: [moc-backed DSL](2026-12-09-defqobject-moc-backed-qobject-dsl.md)

## Decision

Add a separate `jank-qt.dynamic` backend using Qt's **private**
`QMetaObjectBuilder` API. A single native QObject subclass overrides
`metaObject`, `qt_metacast` and `qt_metacall`. Each runtime class owns a built
QMetaObject and method handler descriptions. Instances retain shared ownership
of their class definition. No per-class C++ is generated and no moc is run.

This borrows the runtime-meta-object approach used by language bindings such
as PySide, but is not a PySide implementation or a general Qt binding.

## Prototype scope

- Runtime `define!` accepts a class-name string and data describing typed
  signals and void slots.
- Supported arguments: int, double, bool and QString.
- Signals occupy the first local method indexes; slots follow. Signal calls
  use `QMetaObject::activate`; slots convert native arguments and resolve a
  fully-qualified jank handler symbol at call time.
- Slots receive the object handle followed by arguments. Native callbacks use
  the kernel exception boundary; Qt retains no jank objects.
- Factory registration uses a native callable capturing shared class metadata,
  supplementing the fixed widget whitelist. Existing `qt/make`, introspection,
  signal connection and ownership APIs work unchanged.
- Exact-signature invocation reuses the primitive invocation helper introduced
  for the moc DSL, but **does not require the moc jank namespace**.
- Class shapes are immutable. Identical definitions are no-ops; changed shapes
  require a restart. No live mutation of indexes or existing connections.
- All definition and object operations use the existing GUI-thread gateway.

## Deliberate limitations

Stored properties, invokables, inheritance, overloads, QML, arbitrary types,
queued cross-thread method invocation and class replacement are not included.
Inherited QObject properties still work. Application state in the demo is a
jank atom, not a generated property. Runtime construction does not by itself
provide dependency tracking or safe shape hot reload.

Definitions and their metadata stay registered for the process lifetime.
Classes must have globally unique native names; Q-prefixed names are reserved
by this experimental API. Dynamic class names must not collide with raw or
moc-generated declarations. Failed construction is rolled back before factory
publication.

## Private API cost

This backend includes `QtCore/private/qmetaobjectbuilder_p.h` and links Qt's
private-version symbols. Build headers and libraries must be from the same Qt
installation/version. `build.sh` and `dev` add versioned private include paths
only for `dynamic-demo` and `dynamic-test`. A normal build does not acquire a
private-header dependency. Unsupported Qt revisions may require adaptation;
no ABI stability promise is made.

## Examples remain separate

- `moc-demo`, `dbus-monitor`: retained raw C++ + moc examples.
- `qobject-demo`, `qobject-events`: typed DSL + moc examples.
- `dynamic-demo`: runtime metadata, no moc and no per-class native declaration.

No existing example is replaced. This permits direct comparison of ergonomics,
compile requirements and lifecycle behavior.

## Validation

Verified on Qt 6.11.2 in both JIT and AOT with `JQT_MOC=/nonexistent/moc`:
class registration, reflective signal discovery, typed emission and slot calls,
live handler replacement, invalid/changed definition rejection, disconnect and
parent-owned destruction. Existing raw moc and DSL regressions remain green.

Private-header tests are opt-in: `JQT_TEST_DYNAMIC=1 ./run-tests`.

## Next decisions

Evaluate dynamic property dispatch and notification separately, using the
moc-backed property implementation as a behavioral baseline. Before class
shape changes, design versioned definitions, cache keys, instance migration
policy and connection validity. Do not equate dynamic metadata with safe
in-place class mutation.
