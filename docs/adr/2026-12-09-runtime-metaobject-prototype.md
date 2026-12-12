# ADR: Separate moc-free runtime meta-object prototype

- Date: 2026-12-09
- Status: Experimental prototype implemented
- Predecessor: [moc-backed DSL](2026-12-09-defqobject-moc-backed-qobject-dsl.md)

## Decision

Add a separate `cljn-qt.dynamic` backend using Qt's **private**
`QMetaObjectBuilder` API. A single native QObject subclass overrides
`metaObject`, `qt_metacast` and `qt_metacall`. Each runtime class owns a built
QMetaObject and method handler descriptions. Instances retain shared ownership
of their class definition. No per-class C++ is generated and no moc is run.

This borrows the runtime-meta-object approach used by language bindings such
as PySide, but is not a PySide implementation or a general Qt binding.

## Prototype scope

- `define!` accepts a class-name string and data describing signals, stored
  properties, slots and invokable methods; it returns the class keyword.
- Supported values: int, double, bool and QString.
- Signals occupy the first local method indexes (Qt requires this); slots and
  methods follow. Signals use `QMetaObject::activate`; slots/methods convert
  native arguments and resolve a ClojureNative handler var at call time.
- Stored properties live per instance as QVariants. Writes compare before
  storing and emit NOTIFY only on change; reset restores the default. NOTIFY
  signals are generated or reuse compatible declared signals.
- Typed method results are converted back into Qt's return slot.
- Handlers receive the object handle followed by arguments. Native callbacks
  use the kernel exception boundary; Qt retains no ClojureNative objects.
- Factory registration uses a native callable capturing shared class metadata,
  so `qt/make`, introspection, property and signal APIs work unchanged.
- All definition and object operations use the existing GUI-thread gateway.

## Review findings (revision 2)

The first prototype was reviewed and revised:

- `qt_metacall` returned the unadjusted index for non-invoke calls and did not
  handle property calls; it now follows moc's chaining contract for every call
  kind it understands.
- Signals and slots shared one handler vector without enforcing Qt's
  signals-first ordering; ordering is now enforced when building.
- Names shadowing inherited QObject members (`destroyed`, `objectName`) were
  accepted and silently produced ambiguous metadata; they are rejected.
- A dangling half-built definition could remain after a failure inside
  `finish`; building state is now separate from published definitions.
- Shape changes required a process restart. That stays the default, but opt-in
  **versioned classes** are now feasible and implemented (below).
- Stored properties and typed results were listed as deferred but are a small,
  well-defined extension of the same dispatch; both are now implemented.
- Test failures inside Qt setup could hang the event loop because ClojureNative's
  `catch :default` does not bind the exception; tests now stop Qt explicitly.

## Class shapes and versions

Every built class is immutable. Identical definitions return the existing
class; changed definitions throw by default. With `{:on-change :version}` a new
native class (`Name_2`, …) is built and becomes current (`class-of`). Existing
instances keep their metadata, indexes and connections, which therefore stay
valid. Applications recreate objects to adopt the new shape; automatic
instance migration and in-place mutation are explicitly rejected because Qt
caches metadata and connection indexes per object.

## Inheritance between runtime classes

A runtime class may `:extend` another runtime class. The builder's superclass
is the base's QMetaObject, so Qt sees a normal chain. The definition copies
the base's handler and property tables and appends its own. One local index,
counted from QObject, then addresses the whole runtime chain inside the single
`qt_metacall` override. Each entry records the QMetaObject that declared it, so
`QMetaObject::activate` and parameter lookup use the declaring class and its
local index. `qt_metacast` walks the chain.

Overrides replace an inherited handler and add no metadata, which matches C++
virtual overriding of an invokable. `super` resolves the next handler up from
the named class, not from the instance's class, so chains of overrides cannot
loop. Subclasses hold shared ownership of their base definition. The base's
meta-object therefore outlives every subclass, including when the base is
versioned.

## Deliberate limitations

Native base classes other than QObject, widget base classes, overloads, QML, enums,
bindable properties, arbitrary types and custom converters are not included.
Runtime classes are not QMetaType-registered, so their pointers cannot be
signal/slot argument types. Calls are synchronous through the GUI-thread
gateway; queued cross-thread invocation is not exposed.

Definitions and old versions stay registered for the process lifetime.
Classes must have globally unique native names; Q-prefixed names are reserved
by this experimental API. Dynamic class names must not collide with raw or
moc-generated declarations.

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
class registration, introspection, typed properties (defaults, NOTIFY equality
guard, quiet writes, reset, wrong-type rejection, custom NOTIFY), signals,
slots, typed method results and invalid results, live handler replacement,
error reporting, invalid and conflicting definitions, versioned shapes with
old instances intact, disconnect and parent-owned destruction. Existing raw moc
and DSL regressions remain green.

Private-header tests are opt-in: `JQT_TEST_DYNAMIC=1 ./run-tests`.

## Next decisions

Decide whether the runtime backend should become the implementation behind a
`defqobject`-style macro, with moc as the fallback for platforms without
private headers. Evaluate atom-backed or reactive properties separately.
QML and widget base classes need a different native instance per base class
and are out of scope for this prototype.
