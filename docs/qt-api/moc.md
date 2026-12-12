# Using Qt moc directly from ClojureNative

This guide describes the retained **raw C++** API and reference demos. For the
declaration DSL, see [defqobject](defqobject.md). Both use the same moc
pipeline. For classes defined without moc, see [runtime classes](dynamic.md).

## Result

Feasible, implemented, and verified in both JIT and AOT. `cljn-qt.moc/raw`
accepts a literal C++ declaration, runs Qt's meta-object compiler during macro
expansion, and expands into `cpp/raw` containing the declaration followed by
the generated implementation. No intermediate header, generated source file,
or separate native library is required.

The raw facility remains optional. The additional `defqobject` layer registers
custom factories alongside the fixed widget kernel. The
D-Bus demo also uses `moc/raw`: its receiver declaration lives in
`examples/cljn_qt/dbus_monitor.jank`. The same macro input includes
`src/cljn_qt/dbus.hpp` after the receiver declaration for message conversion
and subscription mechanics, guarded by `#ifndef Q_MOC_RUN` so moc skips it.
The slot definition and generated meta-object must compile in the same JIT
unit: using a later `cpp/raw` include built under AOT but failed JIT symbol
materialization with an unresolved `JqtBusReceiver::receive`.
There is no receiver header, generated moc file, or moc build-script step;
Qt6DBus compiler/linker flags remain necessary.

## Run the example

```sh
./dev moc-demo          # GUI + nREPL
./run moc-demo          # standalone AOT GUI
./run-tests            # includes the AOT moc regression test
```

The example is `examples/cljn_qt/moc_demo.jank`. It defines a native QObject
with a `changed(int)` signal and an `advance()` slot. Clicking **Emit custom
signal** increments its native counter, emits the real Qt signal, and calls
the current `cljn-qt.moc-demo/changed!` var to update a label.

From its nREPL, evaluate these forms separately:

```clojure
(require '[cljn-qt.moc-demo :as demo])
(require '[cljn-qt.core :as qt])
(demo/advance!)

(alter-var-root #'demo/changed!
  (fn [_]
    (fn [value]
      (qt/set! @demo/label :text (str "Live handler: " value)))))

(demo/advance!)
```

The QObject, its signal connection, and its counter survive the handler
redefinition. You can also evaluate a new `defn changed!` from inside the
`cljn-qt.moc-demo` namespace. Do **not** reload the whole namespace to change
behavior: the native class declaration cannot be redefined in place.

## API

```clojure
(ns example
  (:require [cljn-qt.moc :as moc]))

(moc/raw "
#include <QObject>
class Example final : public QObject {
  Q_OBJECT
public slots:
  void advance() { emit changed(42); }
signals:
  void changed(int value);
};
")
```

The optional second literal string supplies moc arguments, for example:

```clojure
(moc/raw "...C++ declaration..." "-I/path/to/headers -DMY_FEATURE=1")
```

These are **moc flags only**. Compiler include paths, defines, and linker
libraries still have to be supplied to ClojureNative, and must agree with moc's view.
Keep moc options to preprocessing flags; overriding input/output handling
would break the helper's protocol. For simple declarations the example needs
no extra options. More complex conditional/included declarations need the
appropriate `-I` and `-D` flags explicitly.

## Implementation

- `src/cljn_qt/moc.jank`: literal validation and macro expansion to `cpp/raw`.
- `src/cljn_qt/moc.hpp`: a small QProcess helper that runs moc without a shell.
- Default executable: Qt's `QLibraryInfo::LibraryExecutablesPath` plus `/moc`.
- `JQT_MOC` overrides the executable path (not a shell command).
- Declaration goes to stdin; `-i` suppresses moc's generated include.
- Generated output comes from stdout; warnings go to stderr.
- Process startup has a 10-second timeout; completion has a 30-second timeout.
- Missing executable, timeout, nonzero exit, or empty generated output throws.
- Generation happens during macro expansion, including AOT compilation. The
  standalone application's normal signal-handling path does not run moc.

The macro uses a C++ process helper because relying on a JVM shell library
would not be appropriate for ClojureNative. QProcess is provided by QtCore, already
available with QtWidgets. No extra Qt module is needed.

## Verified findings

Tested with the checkout's ClojureNative and Qt 6.11.2:

1. `./build.sh moc-demo` successfully compiles the example through AOT.
2. `moc-test` receives value 1 through the generated signal, replaces the
   ClojureNative handler, then observes `Redefined: 2` through the same native object.
3. Loading the example through the running nREPL on port 41551 successfully
   invokes moc and compiles its output in the JIT. Observed `Native signal: 1`,
   then `Live: 2` after handler replacement. The temporary example window and
   native object were cleaned up without stopping the existing app.
4. Macro expansion rejects a nonliteral source with
   `moc/raw requires literal source and options strings`.
5. Input producing no meta-object code is rejected with
   `cljn-qt moc: no meta-object code generated`.
6. AOT needs explicit `(:include "cljn_qt/kernel.hpp")` in the example when
   its raw C++ refers to `jqt`: requiring the core ClojureNative namespace alone does
   not make its C++ declarations available in every compiled translation unit.

7. The migrated D-Bus demo built in AOT and loaded in a fresh JIT process.
   Through that process's nREPL, `ping!` delivered a real `org.cljnqt.Demo.Ping`
   with `["Hello from cljn-qt"]`. The AOT D-Bus integration test also reported
   `D-Bus monitor test passed`.

The test runner requires an explicit success marker because this ClojureNative build
can print an uncaught exception and nevertheless exit zero.

## Limits and design choices

- This is C++ embedded in ClojureNative, not a generator from ClojureNative function definitions.
- Native classes are fixed once loaded. Changing slot signatures, signals, or
  properties requires a fresh process. Redefine ClojureNative handlers instead.
- `raw` has no automatic fresh class names or reload machinery. The separate
  `defqobject` DSL generates classes through this same pipeline; it is not a
  custom runtime meta-object implementation.
- Native callbacks must not retain unrooted ClojureNative objects. The example resolves
  a ClojureNative var on every signal; it does not capture a ClojureNative closure in Qt's heap.
- All native object creation/use/destruction in the example runs on the GUI
  thread; the process helper itself runs at compilation/macro-expansion time.
- Use moc from the same Qt installation as the headers/libraries. An override
  pointing at a different version can produce incompatible generated code.
- Qt's moc restrictions still apply: no Q_OBJECT class templates, no signals
  or slots in nested classes, and QObject must be the first base in supported
  multiple inheritance. Types in signatures should be fully qualified.
- Build caching/invalidation follows ClojureNative's normal compilation behavior.
  Changes to external headers or moc options may require clearing
  `target/_cache`; there is no separate moc dependency scanner here.

## Sources

- [Qt: Using the Meta-Object Compiler](https://doc.qt.io/qt-6/moc.html): generated
  code must be compiled with the declaration; `-i`, preprocessing flags,
  diagnostics, and language limitations.
- Installed `moc --help`: stdin input when no header is specified, stdout output
  by default, and supported command-line options.

Recommendation: keep this small macro as an opt-in tool. It proves custom Qt
signals/slots can be authored directly in ClojureNative without build-script glue,
while leaving live application behavior in ordinary redefinable ClojureNative vars.
