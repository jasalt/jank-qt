#pragma once
// Native resources (contracts ADR, experiment E1): a Qt value that is not
// converted to data lives in an opaque box that owns a heap copy. A Boehm
// finalizer frees the copy when the box is collected; release! frees it
// early. Only reentrant types (QImage, QByteArray) qualify: the finalizer
// can run on any thread. GUI-thread-only types (QPixmap, QIcon) don't.
// Public headers only.
#include "kernel.hpp"
#include <QByteArray>
#include <QImage>
#include <atomic>
#include <memory>
#include <gc/gc.h>
#include <jank/runtime/obj/opaque_box.hpp>

namespace jqt::res
{
  using jank::runtime::object_ref;
  using jank::runtime::obj::opaque_box;

  template <typename T> constexpr char const *name();
  template <> constexpr char const *name<QImage>() { return "cljn-qt/QImage"; }
  template <> constexpr char const *name<QByteArray>() { return "cljn-qt/QByteArray"; }

  // Count of live owned values, for tests and leak checks.
  inline std::atomic<long long> live{ 0 };

  // The box points at a holder, so release! can free the value while the
  // box (immutable after construction) stays valid.
  template <typename T>
  struct holder
  {
    std::shared_ptr<T const> value;
  };

  template <typename T>
  bool free_value(holder<T> *h)
  {
    if(!std::atomic_exchange(&h->value, std::shared_ptr<T const>{})) return false;
    --live;
    return true;
  }

  template <typename T>
  void finalize(void *, void *data)
  {
    auto *h{ static_cast<holder<T> *>(data) };
    free_value(h);
    delete h;
  }

  template <typename T>
  object_ref own(T value)
  {
    auto *h{ new holder<T>{ std::make_shared<T>(std::move(value)) } };
    ++live;
    auto box{ jank::runtime::make_box<opaque_box>(h, name<T>()) };
    GC_register_finalizer_no_order(GC_base(&*box), finalize<T>, h, nullptr, nullptr);
    return box;
  }

  template <typename T>
  holder<T> *holder_of(object_ref o)
  {
    if(o.get_type() != jank::runtime::object_type::opaque_box) return nullptr;
    auto const box{ jank::runtime::expect_object<opaque_box>(o) };
    if(box->canonical_type != name<T>()) return nullptr;
    return static_cast<holder<T> *>(box->data.data);
  }

  template <typename T>
  T get(object_ref o)
  {
    auto *h{ holder_of<T>(o) };
    if(!h) conv::fail(name<T>(), o);
    auto v{ std::atomic_load(&h->value) };
    GC_reachable_here(&*jank::runtime::expect_object<opaque_box>(o));
    if(!v) throw convert_error{ std::string{ "cljn-qt: " } + name<T>() + " was released" };
    return *v;
  }

  // release!: free now. Returns false if o was already released.
  inline bool release(object_ref o)
  {
    bool released;
    if(auto *h{ holder_of<QImage>(o) }) released = free_value(h);
    else if(auto *h{ holder_of<QByteArray>(o) }) released = free_value(h);
    else conv::fail("a cljn-qt resource", o);
    GC_reachable_here(&*jank::runtime::expect_object<opaque_box>(o));
    return released;
  }

  inline object_ref kind(object_ref o)
  {
    if(holder_of<QImage>(o)) return conv::kw("image");
    if(holder_of<QByteArray>(o)) return conv::kw("byte-array");
    return object_ref{ jank::runtime::jank_nil };
  }

  inline bool released(object_ref o)
  {
    bool empty;
    if(auto *h{ holder_of<QImage>(o) }) empty = !std::atomic_load(&h->value);
    else if(auto *h{ holder_of<QByteArray>(o) }) empty = !std::atomic_load(&h->value);
    else conv::fail("a cljn-qt resource", o);
    GC_reachable_here(&*jank::runtime::expect_object<opaque_box>(o));
    return empty;
  }

  inline long long live_count() { return live; }
  inline void collect()
  {
    for(int i{}; i < 3; ++i)
    {
      GC_gcollect();
      GC_invoke_finalizers();
    }
  }

  // QByteArray: never converted to text implicitly.
  inline object_ref from_utf8(object_ref s) { return own(conv::to_qstring(s).toUtf8()); }
  inline object_ref from_bytes(object_ref v)
  {
    QByteArray a;
    for(auto it{ jank::runtime::seq(v) }; it.is_some(); it = jank::runtime::next(it))
    {
      auto const b{ jank::runtime::first(it) };
      if(!conv::is_int(b)) conv::fail("a byte (0-255)", b);
      auto const n{ jank::runtime::to_int(b) };
      if(n < 0 || n > 255) conv::fail("a byte (0-255)", b);
      a.append(static_cast<char>(n));
    }
    return own(std::move(a));
  }
  inline object_ref utf8(object_ref o)
  {
    auto const &a{ get<QByteArray>(o) };
    QStringDecoder decode{ QStringDecoder::Utf8 };
    QString const s{ decode(a) };
    if(decode.hasError()) throw convert_error{ "cljn-qt: byte array is not valid UTF-8" };
    return conv::string(s);
  }
  inline object_ref bytes(object_ref o)
  {
    auto const &a{ get<QByteArray>(o) };
    auto v{ jank::runtime::make_box<jank::runtime::obj::persistent_vector>() };
    object_ref out{ v };
    for(auto const c : a) out = jank::runtime::conj(out, jank::runtime::make_box(static_cast<unsigned char>(c)));
    return out;
  }
  inline long long byte_count(object_ref o) { return get<QByteArray>(o).size(); }

  // QImage
  inline object_ref image(int w, int h, object_ref fill)
  {
    if(w <= 0 || h <= 0) throw convert_error{ "cljn-qt: image size must be positive" };
    QImage i{ w, h, QImage::Format_ARGB32 };
    i.fill(fill.is_nil() ? QColor{ Qt::transparent } : conv::to_qcolor(fill));
    return own(std::move(i));
  }
  inline object_ref load_image(object_ref path)
  {
    QImage i{ conv::to_qstring(path) };
    if(i.isNull()) throw convert_error{ "cljn-qt: could not load image " + conv::to_qstring(path).toStdString() };
    return own(std::move(i));
  }
  inline bool save_image(object_ref o, object_ref path)
  {
    return get<QImage>(o).save(conv::to_qstring(path));
  }
  inline object_ref image_size(object_ref o) { return conv::size(get<QImage>(o).size()); }
  inline object_ref pixel(object_ref o, int x, int y)
  {
    auto const &i{ get<QImage>(o) };
    if(!i.valid(x, y)) throw convert_error{ "cljn-qt: pixel outside the image" };
    return conv::color(i.pixelColor(x, y));
  }
}

// Typed interop: QImage and QByteArray parameters take resources and results
// become new owned resources (copies are cheap: both are implicitly shared).
namespace jank::runtime
{
  template <>
  struct convert<QImage>
  {
    static object_ref into_object(QImage const &v) { return jqt::res::own(v); }
    static QImage from_object(object_ref o) { return jqt::res::get<QImage>(o); }
  };

  template <>
  struct convert<QByteArray>
  {
    static object_ref into_object(QByteArray const &v) { return jqt::res::own(v); }
    static QByteArray from_object(object_ref o) { return jqt::res::get<QByteArray>(o); }
  };
}
