# Native resources

`cljn-qt.resource` holds Qt values that are not converted to ClojureNative data:
images and byte arrays. A *handle* owns a copy of the value. The value is
freed when the handle is garbage-collected, or earlier with `release!`.
Handles are plain values: they have no id, are not QObjects and don't need
the GUI thread.

```clojure
(require '[cljn-qt.resource :as r])

(def img (r/image 64 64 "#336699"))   ; ARGB, filled
(r/image-size img)                    ; => {:width 64 :height 64}
(r/pixel img 0 0)                     ; => "#336699"
(r/save-image! img "out.png")         ; format from the extension
(r/load-image "in.png")               ; throws if unreadable

(def b (r/byte-array "héllo"))        ; UTF-8, or a sequence of 0-255
(r/utf8 b)                            ; => "héllo"; throws on invalid UTF-8
(r/bytes b)                           ; => [104 195 169 108 108 111]
(r/release! b)                        ; free now; later use throws
```

## Typed interop

In `cpp/` calls and `native/with` bodies, `QImage` and `QByteArray`
parameters take handles, and results become new handles. Both types are
implicitly shared in Qt, so passing them copies no pixels or bytes.

```clojure
(cpp/raw "inline QImage gray(QImage const &i) {
            return i.convertToFormat(QImage::Format_Grayscale8); }")
(r/image-size (cpp/gray img))
```

Byte arrays never convert to strings implicitly: arbitrary bytes don't
survive text conversion. Use `utf8` or `bytes`.

## Lifetime

- A finalizer frees the value some time after the last reference goes away.
  Images can be large, so release them with `release!` when finished in a
  loop. `live-count` reports how many values are still owned.
- Concurrent reads take an implicitly shared Qt value snapshot. Releasing the
  handle does not invalidate a read or typed conversion already in progress.
  Exactly one `release!` returns true; later calls return false. Any later use
  throws `jqt::convert_error` ("… was released").
- The finalizer may run on any thread. That is why only reentrant types are
  resources. `QPixmap`, `QIcon` and `QCursor` belong to the GUI thread and are
  not supported.

## Limits

- Through `QVariant` (`qt/set!` on a `QVariant` property, model data), a
  handle travels as an opaque ClojureNative value: ClojureNative gets it back, but Qt sees no
  `QImage`. Use typed interop when Qt itself must read the image.
- No painting onto an image from ClojureNative yet. Draw in C++ through typed interop
  (`QPainter p(&image)` in a `cpp/raw` function).
