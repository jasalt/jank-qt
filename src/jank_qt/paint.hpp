#pragma once
#include "kernel.hpp"
#include <QPainter>
#include <QPaintEvent>
#include <cmath>

namespace jqt_paint
{
  // Validate the entire display list before drawing. No painter escapes the
  // event, and Qt never retains a jank object or a callback closure.
  inline double number(QVariant const &v)
  {
    if(v.typeId() != QMetaType::LongLong && v.typeId() != QMetaType::Double)
      throw std::runtime_error("paint: expected number");
    double n = v.toDouble();
    if(!std::isfinite(n)) throw std::runtime_error("paint: non-finite coordinate");
    return n;
  }
  struct stroke { QColor color; double width; QPolygonF points; };
  inline QColor color(QVariant const &v)
  {
    if(v.typeId() != QMetaType::QString) throw std::runtime_error("paint: expected color string");
    QColor c(v.toString());
    if(!c.isValid()) throw std::runtime_error("paint: invalid color");
    return c;
  }
  class canvas : public QWidget
  {
  protected:
    void paintEvent(QPaintEvent *) override
    {
      auto id = jqt::id_of(this);
      jqt::guard([&] {
        auto var = jank::runtime::__rt_ctx->find_var("jank-qt.paint", "dispatch!");
        if(!var.is_some()) throw std::runtime_error("paint: dispatcher missing");
        auto value = var->deref().call(jqt::make_box(id), jqt::make_box(width()), jqt::make_box(height()));
        auto commands = jqt::typed_variant(value, QMetaType::fromType<QVariantList>()).toList();
        QColor background(Qt::white);
        std::vector<stroke> strokes;
        for(auto const &v : commands)
        {
          auto cmd = v.toList();
          if(cmd.size() == 2 && cmd[0].toString() == "background") background = color(cmd[1]);
          else if(cmd.size() == 4 && cmd[0].toString() == "polyline")
          {
            stroke s{color(cmd[1]), number(cmd[2]), {}};
            if(s.width <= 0) throw std::runtime_error("paint: width must be positive");
            if(cmd[3].typeId() != QMetaType::QVariantList) throw std::runtime_error("paint: expected points");
            for(auto const &p : cmd[3].toList())
            {
              auto xy = p.toList();
              if(xy.size() != 2) throw std::runtime_error("paint: expected [x y]");
              s.points << QPointF(number(xy[0]), number(xy[1]));
            }
            strokes.push_back(std::move(s));
          }
          else throw std::runtime_error("paint: unknown or malformed command");
        }
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillRect(rect(), background);
        for(auto const &s : strokes)
        {
          painter.setPen(QPen(s.color, s.width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
          if(s.points.size() == 1) painter.drawPoint(s.points.front());
          else painter.drawPolyline(s.points);
        }
      }, "paint", id);
    }
  };
  inline bool registered = jqt::register_class("JankPaintWidget", [] { return new canvas; });
  inline void update(long long id)
  {
    auto *w = dynamic_cast<canvas *>(jqt::object(id));
    if(!w) throw std::runtime_error("paint: not a JankPaintWidget");
    w->update();
  }
}
