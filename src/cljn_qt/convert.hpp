#pragma once

/* ClojureNative <-> Qt value conversions (ADR 2026-12-09-native-api-contracts).
 *
 * jqt::conv::* are the shared building blocks used by the reflective API
 * (jqt::to_jank) and by jank::runtime::convert<T> specializations, which make
 * ClojureNative's cpp/ interop convert Qt value types implicitly. Public headers only.
 *
 * convert<T> specializations are global to the process. cljn-qt owns those
 * for the types below; include this header (via kernel.hpp) before any code
 * that converts them, so every translation unit sees the same definitions. */
#include <QColor>
#include <QMetaEnum>
#include <QModelIndex>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QRectF>
#include <QSize>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <cctype>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace jqt
{
  // A value could not be converted. Translated to ex-info {:phase :convert}.
  struct convert_error : std::runtime_error
  {
    using std::runtime_error::runtime_error;
  };

  namespace conv
  {
    using jank::runtime::object_ref;
    using jank::runtime::make_box;
    using jank::runtime::object_type;

    [[noreturn]] inline void fail(char const *type, object_ref v)
    {
      throw convert_error{ std::string{ "cljn-qt: expected " } + type + ", got "
                           + jank::runtime::to_code_string(v).c_str() };
    }

    inline object_ref kw(char const *name)
    {
      return jank::runtime::__rt_ctx->intern_keyword(name).expect_ok();
    }

    inline object_ref map(std::initializer_list<std::pair<char const *, object_ref>> kvs)
    {
      object_ref m{ jank::runtime::obj::persistent_array_map::empty() };
      for(auto const &[k, v] : kvs) m = jank::runtime::assoc(m, kw(k), v);
      return m;
    }

    inline bool is_int(object_ref v)
    {
      return v.get_type() == object_type::integer || v.get_type() == object_type::small_integer;
    }

    // A required finite number under keyword k of map m.
    inline double number(object_ref m, char const *k, char const *type)
    {
      auto const v{ jank::runtime::get(m, kw(k)) };
      if(!jank::runtime::is_number(v)) fail(type, m);
      auto const n{ v.to_real() };
      if(!std::isfinite(n)) fail(type, m);
      return n;
    }

    inline int integer(object_ref m, char const *k, char const *type)
    {
      auto const v{ jank::runtime::get(m, kw(k)) };
      if(!is_int(v)) fail(type, m);
      auto const n{ jank::runtime::to_int(v) };
      if(n < std::numeric_limits<int>::min() || n > std::numeric_limits<int>::max()) fail(type, m);
      return static_cast<int>(n);
    }

    inline void require_map(object_ref v, char const *type)
    {
      if(v.is_nil() || !jank::runtime::is_map(v)) fail(type, v);
    }

    inline object_ref string(QString const &s) { return make_box(s.toUtf8().constData()); }
    inline QString to_qstring(object_ref v)
    {
      if(v.get_type() != object_type::persistent_string) fail("a string", v);
      return QString::fromUtf8(jank::runtime::to_string(v).c_str());
    }

    inline object_ref strings(QStringList const &l)
    {
      jank::runtime::detail::native_persistent_vector out;
      for(auto const &s : l) out = out.push_back(string(s));
      return make_box<jank::runtime::obj::persistent_vector>(out);
    }
    inline QStringList to_qstringlist(object_ref v)
    {
      if(v.is_nil() || jank::runtime::is_map(v) || !jank::runtime::is_sequential(v))
        fail("a sequence of strings", v);
      QStringList out;
      for(auto it{ jank::runtime::seq(v) }; it.is_some(); it = jank::runtime::next(it))
        out.push_back(to_qstring(jank::runtime::first(it)));
      return out;
    }

    inline object_ref point(QPoint p) { return map({ { "x", make_box(p.x()) }, { "y", make_box(p.y()) } }); }
    inline object_ref point(QPointF p) { return map({ { "x", make_box(p.x()) }, { "y", make_box(p.y()) } }); }
    inline QPoint to_qpoint(object_ref v)
    {
      require_map(v, "{:x int :y int}");
      return { integer(v, "x", "{:x int :y int}"), integer(v, "y", "{:x int :y int}") };
    }
    inline QPointF to_qpointf(object_ref v)
    {
      require_map(v, "{:x number :y number}");
      return { number(v, "x", "{:x number :y number}"), number(v, "y", "{:x number :y number}") };
    }

    inline object_ref size(QSize s) { return map({ { "width", make_box(s.width()) }, { "height", make_box(s.height()) } }); }
    inline object_ref size(QSizeF s) { return map({ { "width", make_box(s.width()) }, { "height", make_box(s.height()) } }); }
    inline QSize to_qsize(object_ref v)
    {
      char const *t{ "{:width int :height int}" };
      require_map(v, t);
      return { integer(v, "width", t), integer(v, "height", t) };
    }
    inline QSizeF to_qsizef(object_ref v)
    {
      char const *t{ "{:width number :height number}" };
      require_map(v, t);
      return { number(v, "width", t), number(v, "height", t) };
    }

    inline object_ref rect(QRect r)
    {
      return map({ { "x", make_box(r.x()) }, { "y", make_box(r.y()) },
                   { "width", make_box(r.width()) }, { "height", make_box(r.height()) } });
    }
    inline object_ref rect(QRectF r)
    {
      return map({ { "x", make_box(r.x()) }, { "y", make_box(r.y()) },
                   { "width", make_box(r.width()) }, { "height", make_box(r.height()) } });
    }
    inline QRect to_qrect(object_ref v)
    {
      char const *t{ "{:x :y :width :height} ints" };
      require_map(v, t);
      return { integer(v, "x", t), integer(v, "y", t), integer(v, "width", t), integer(v, "height", t) };
    }
    inline QRectF to_qrectf(object_ref v)
    {
      char const *t{ "{:x :y :width :height} numbers" };
      require_map(v, t);
      return { number(v, "x", t), number(v, "y", t), number(v, "width", t), number(v, "height", t) };
    }

    inline object_ref color(QColor const &c)
    {
      return string(c.name(c.alpha() == 255 ? QColor::HexRgb : QColor::HexArgb));
    }
    // A Qt color string ("#rgb", "#aarrggbb", "red") or keyword (:red,
    // :dark-blue -> "darkblue").
    inline QColor to_qcolor(object_ref v)
    {
      QString name;
      if(v.get_type() == object_type::persistent_string) name = to_qstring(v);
      else if(v.get_type() == object_type::keyword)
      {
        auto const s{ jank::runtime::to_string(v) };
        name = QString::fromUtf8(s.c_str() + 1).remove('-');
      }
      else fail("a color string or keyword", v);
      if(!QColor::isValidColorName(name)) fail("a valid color", v);
      return QColor::fromString(name);
    }

    inline object_ref url(QUrl const &u) { return string(u.toString()); }
    inline QUrl to_qurl(object_ref v) { return QUrl{ to_qstring(v) }; }

    // Qt enum keys as kebab-case keywords, the reflective API's naming:
    // AlignHCenter <-> :align-h-center.
    inline std::string kebab(char const *key)
    {
      std::string out;
      for(auto const *c{ key }; *c; ++c)
      {
        if(std::isupper(static_cast<unsigned char>(*c)))
        {
          if(!out.empty()) out += '-';
          out += static_cast<char>(std::tolower(static_cast<unsigned char>(*c)));
        }
        else out += *c;
      }
      return out;
    }
    inline std::string pascal(std::string const &name)
    {
      std::string out;
      bool upper{ true };
      for(auto const c : name)
      {
        if(c == '-') upper = true;
        else
        {
          out += upper ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
          upper = false;
        }
      }
      return out;
    }

    inline std::string valid_keys(QMetaEnum const &e)
    {
      std::string out;
      for(int i{}; i < e.keyCount(); ++i) out += (i ? " :" : ":") + kebab(e.key(i));
      return out;
    }

    // One enum value: a keyword (or an integer, the explicit escape).
    inline int enum_value(QMetaEnum const &e, object_ref v)
    {
      if(is_int(v)) return static_cast<int>(jank::runtime::to_int(v));
      if(v.get_type() != object_type::keyword) fail("an enum keyword or integer", v);
      auto const s{ jank::runtime::to_string(v) };
      bool ok{};
      auto const n{ e.keyToValue(pascal(s.c_str() + 1).c_str(), &ok) };
      if(!ok)
        throw convert_error{ std::string{ "cljn-qt: unknown " } + e.scope() + "::" + e.enumName() + " key "
                             + s.c_str() + "; expected one of " + valid_keys(e) };
      return n;
    }
    inline object_ref enum_key(QMetaEnum const &e, int n)
    {
      if(auto const *key{ e.valueToKey(n) }) return kw(kebab(key).c_str());
      return make_box(n); // a value with no key stays an integer
    }

    // Flags: a keyword, a collection of keywords, or an integer mask. Read
    // back as a set of single-bit keys (aliases resolved to the first key),
    // plus the integer of any bits without a key.
    inline int flags_value(QMetaEnum const &e, object_ref v)
    {
      if(is_int(v) || v.get_type() == object_type::keyword) return enum_value(e, v);
      if(!jank::runtime::is_seqable(v) || v.get_type() == object_type::persistent_string
         || jank::runtime::is_map(v))
        fail("a flag keyword, collection of keywords or integer", v);
      int out{};
      for(auto it{ jank::runtime::seq(v) }; it.is_some(); it = jank::runtime::next(it))
        out |= enum_value(e, jank::runtime::first(it));
      return out;
    }
    inline object_ref flags_keys(QMetaEnum const &e, int n)
    {
      object_ref out{ jank::runtime::obj::persistent_hash_set::empty() };
      int covered{};
      for(int i{}; i < e.keyCount(); ++i)
      {
        auto const k{ e.value(i) };
        if(k == 0 || (k & (k - 1)) != 0 || (covered & k) || (n & k) != k) continue;
        covered |= k;
        out = jank::runtime::conj(out, kw(kebab(e.key(i)).c_str()));
      }
      if(auto const rest{ n & ~covered }) out = jank::runtime::conj(out, make_box(rest));
      return out;
    }
  }
}

namespace jank::runtime
{
#define JQT_CONVERT(T, INTO, FROM)                                    \
  template <>                                                         \
  struct convert<T>                                                   \
  {                                                                   \
    static object_ref into_object(T const &v) { return INTO(v); }     \
    static T from_object(object_ref const o) { return FROM(o); }      \
  };
  JQT_CONVERT(QString, jqt::conv::string, jqt::conv::to_qstring)
  JQT_CONVERT(QStringList, jqt::conv::strings, jqt::conv::to_qstringlist)
  JQT_CONVERT(QPoint, jqt::conv::point, jqt::conv::to_qpoint)
  JQT_CONVERT(QPointF, jqt::conv::point, jqt::conv::to_qpointf)
  JQT_CONVERT(QSize, jqt::conv::size, jqt::conv::to_qsize)
  JQT_CONVERT(QSizeF, jqt::conv::size, jqt::conv::to_qsizef)
  JQT_CONVERT(QRect, jqt::conv::rect, jqt::conv::to_qrect)
  JQT_CONVERT(QRectF, jqt::conv::rect, jqt::conv::to_qrectf)
  JQT_CONVERT(QColor, jqt::conv::color, jqt::conv::to_qcolor)
  JQT_CONVERT(QUrl, jqt::conv::url, jqt::conv::to_qurl)
#undef JQT_CONVERT

  // Flags of a Q_FLAG/Q_FLAG_NS registered enum. Unregistered flags have no
  // conversion; pass (cpp/cast ...) values through `native/with` instead.
  template <typename E>
  requires(static_cast<bool>(QtPrivate::IsQEnumHelper<QFlags<E>>::Value))
  struct convert<QFlags<E>>
  {
    static object_ref into_object(QFlags<E> const v)
    {
      return jqt::conv::flags_keys(QMetaEnum::fromType<QFlags<E>>(), v.toInt());
    }
    static QFlags<E> from_object(object_ref const o)
    {
      return QFlags<E>::fromInt(jqt::conv::flags_value(QMetaEnum::fromType<QFlags<E>>(), o));
    }
  };
}

/* Keyword conversion for one Q_ENUM/Q_ENUM_NS enum. Must be a full
 * specialization: a generic one is ambiguous with ClojureNative's own (integer)
 * conversion for every enum. Declare before the first use of the enum in
 * interop code, including defsignal: a later specialization is an error.
 * cljn-qt.native/defenum wraps it with an include guard. */
#define JQT_ENUM(T)                                                                     \
  template <>                                                                           \
  struct jank::runtime::convert<T>                                                      \
  {                                                                                     \
    static_assert(static_cast<bool>(QtPrivate::IsQEnumHelper<T>::Value), #T " is not a registered Qt enum"); \
    static object_ref into_object(T const v)                                            \
    {                                                                                   \
      return jqt::conv::enum_key(QMetaEnum::fromType<T>(), static_cast<int>(v));        \
    }                                                                                   \
    static T from_object(object_ref const o)                                            \
    {                                                                                   \
      return static_cast<T>(jqt::conv::enum_value(QMetaEnum::fromType<T>(), o));         \
    }                                                                                   \
  };

// Common enums from the Qt namespace (QtCore only). Each defines the guard
// cljn-qt.native/defenum checks, so redeclaring one is harmless.
#define JQT_ENUM_Qt__Orientation
JQT_ENUM(Qt::Orientation)
#define JQT_ENUM_Qt__CheckState
JQT_ENUM(Qt::CheckState)
#define JQT_ENUM_Qt__SortOrder
JQT_ENUM(Qt::SortOrder)
#define JQT_ENUM_Qt__ScrollBarPolicy
JQT_ENUM(Qt::ScrollBarPolicy)
#define JQT_ENUM_Qt__FocusPolicy
JQT_ENUM(Qt::FocusPolicy)
#define JQT_ENUM_Qt__CursorShape
JQT_ENUM(Qt::CursorShape)
#define JQT_ENUM_Qt__TextFormat
JQT_ENUM(Qt::TextFormat)
#define JQT_ENUM_Qt__ContextMenuPolicy
JQT_ENUM(Qt::ContextMenuPolicy)
#define JQT_ENUM_Qt__ItemDataRole
JQT_ENUM(Qt::ItemDataRole)
#define JQT_ENUM_Qt__Key
JQT_ENUM(Qt::Key)
#define JQT_ENUM_Qt__WindowModality
JQT_ENUM(Qt::WindowModality)
#define JQT_ENUM_Qt__ToolButtonStyle
JQT_ENUM(Qt::ToolButtonStyle)
#define JQT_ENUM_Qt__CaseSensitivity
JQT_ENUM(Qt::CaseSensitivity)
