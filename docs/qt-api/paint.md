# Paint widgets

`cljn-qt.paint` provides a native QWidget whose `paintEvent` invokes a ClojureNative
handler. It needs only public Qt headers, not moc or the dynamic backend.

```clojure
(defn draw [id width height]
  [[:background "#ffffff"]
   [:polyline "#2459a6" 3 [[10 10] [100 80] [200 20]]]])
(def canvas (paint/make #'draw {:minimum-size {:width 360 :height 220}} window))
(paint/update! canvas)
```

The handler returns a vector of commands. `:background` sets the background
(default white; last background command wins). `:polyline` draws a rounded,
antialiased stroke using a Qt color string, positive finite width and a
sequence of `[x y]` numeric pairs. A single point draws a dot; an empty line
is harmless. All commands are validated before any painting starts; an
invalid one throws `ex-info` whose data has `:index` and `:command`.
`paint/validate` runs the same check outside a paint event.

Validation and interpretation are ClojureNative (`cljn-qt.paint`). The widget class
is generated with [`defwidget`](widget.md); its paintEvent only owns the QPainter for the duration of drawing and exposes
it to drawing primitives that throw outside a paint; no native painter
pointer or ClojureNative object is retained across events. The callback lives
in object state (`:paint-handler`, reserved) and is cleared on destruction.
Pass a var to support live redefinition. After changing drawing data or
redefining a handler, call `update!`; Qt schedules and coalesces repaints.
Resize/exposure also paints normally. Do not mutate UI or block in handlers.
Errors use the existing Qt callback policy; no exception crosses Qt's event
boundary. A failed paint shows the widget white.

`./run-tests` includes `paint-test`, which renders the widget to an image and
checks pixels, validation errors, live redefinition and cleanup.

`pyside-style-demo` uses this widget with existing mouse event hooks: blue
saved strokes, orange in-progress strokes, undo, and Escape cancellation.

This is an initial paint base, **not** unrestricted QPainter bindings.
Text, images, transforms, arbitrary paths, clipping APIs and additional
widget virtual overrides remain future work. Painting commands are data;
the handler does not receive a live QPainter.
