#pragma once
#include "kernel.hpp"
#include <QPainter>
#include <QPaintEvent>
#include <cmath>
#include <utility>

// Public-API QWidget whose paintEvent calls jank. Only what jank cannot do
// lives here: the vtable override, the painter's lifetime, and a few drawing
// primitives. Command validation and interpretation are in paint.jank.
namespace jqt_paint
{
  using jank::runtime::object_ref;

  // Non-null only while a canvas paintEvent runs (GUI thread). No painter
  // pointer is ever handed to jank; primitives reach it through here.
  inline QPainter *current{};

  inline QPainter &painter()
  {
    if(!current) throw std::runtime_error{ "paint: drawing outside paintEvent" };
    return *current;
  }

  inline bool valid_color(object_ref c)
  {
    return c.get_type() == jank::runtime::object_type::persistent_string
      && QColor::isValidColorName(jqt::qstr(jank::runtime::to_string(c).c_str()));
  }

  inline QColor color(object_ref c)
  {
    if(!valid_color(c)) throw std::runtime_error{ "paint: invalid color" };
    return QColor{ jqt::qstr(jank::runtime::to_string(c).c_str()) };
  }

  inline double coordinate(object_ref v)
  {
    if(!jank::runtime::is_number(v)) throw std::runtime_error{ "paint: expected number" };
    auto const n{ v.to_real() };
    if(!std::isfinite(n)) throw std::runtime_error{ "paint: non-finite number" };
    return n;
  }

  inline void fill(object_ref c)
  {
    auto &p{ painter() };
    p.fillRect(p.window(), color(c));
  }

  // xy is a flat sequence [x0 y0 x1 y1 ...]. One point draws a dot.
  inline void polyline(object_ref c, double width, object_ref xy)
  {
    auto &p{ painter() };
    if(!std::isfinite(width) || width <= 0) throw std::runtime_error{ "paint: width must be positive" };
    QPolygonF points;
    for(auto it{ jank::runtime::seq(xy) }; it.is_some();)
    {
      auto const x{ coordinate(jank::runtime::first(it)) };
      it = jank::runtime::next(it);
      if(!it.is_some()) throw std::runtime_error{ "paint: odd coordinate count" };
      points << QPointF{ x, coordinate(jank::runtime::first(it)) };
      it = jank::runtime::next(it);
    }
    p.setPen(QPen{ color(c), width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin });
    if(points.size() == 1) p.drawPoint(points.front());
    else if(points.size() > 1) p.drawPolyline(points);
  }

  class canvas : public QWidget
  {
  protected:
    void paintEvent(QPaintEvent *) override
    {
      QPainter p{ this };
      p.setRenderHint(QPainter::Antialiasing);
      p.fillRect(rect(), Qt::white); // what a failed paint shows
      struct restore { QPainter *previous; ~restore() { current = previous; } } r{ std::exchange(current, &p) };
      auto const id{ jqt::id_of(this) };
      jqt::guard([&] {
        auto const v{ jank::runtime::__rt_ctx->find_var("jank-qt.paint", "paint!") };
        if(!v.is_some()) throw std::runtime_error{ "paint: jank-qt.paint/paint! missing" };
        v->deref().call(jqt::make_box(id), jqt::make_box(width()), jqt::make_box(height()));
      }, "paint", id, "override");
    }
  };

  inline bool registered = jqt::register_class("JankPaintWidget", [] { return new canvas; });

  inline void update(long long id)
  {
    auto *w{ dynamic_cast<canvas *>(jqt::object(id)) };
    if(!w) throw std::runtime_error{ "paint: not a JankPaintWidget" };
    w->update();
  }
}
