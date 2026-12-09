# Native paint widget with scoped painter lifetime

Date: 2026-12-09

## Context

Parity item 6 requires QWidget::paintEvent vtable dispatch. Event filters
and runtime meta-object metadata cannot safely replace this virtual method.
A QPainter must not escape its paint event or be stored in jank state.

## Decision

Add a fixed public-API QWidget subclass in jank-qt.paint. Its paintEvent
creates a stack QPainter, publishes it to a few C++ drawing primitives
(fill, polyline) for the duration of the event, and calls jank. The
per-instance handler, held in object state, returns a display list,
initially backgrounds and polylines. jank validates the complete list,
with ex-info data naming the offending command, then interprets it by
calling the primitives. Primitives throw outside a paint event. No native
pointers or jank references survive the callback. Errors use the kernel
guard; update! requests asynchronous, coalesced repaints.

C++ is limited to what jank cannot express: the vtable override and the
painter's lifetime. New commands are a jank case plus, at most, a small
primitive.

## Consequences

The sketch demo can draw strokes without moc or private Qt APIs for the
paint widget (its runtime model still needs the dynamic backend headers).
Vars remain live, ownership follows ordinary QWidget parentage, and painter
lifetime is explicit. A failed paint shows a white widget. This is intentionally narrower than PySide's full
QPainter API. Future commands can extend the data protocol without exposing
unsafe painter lifetimes. Runtime class inheritance remains out of scope.
