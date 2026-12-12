#pragma once

/* cljn-qt's fixed Qt kernel. Adapted from glimmer-qt (MIT), see LICENSE.
 * Qt-owned callbacks contain only integer ids; ClojureNative values stay in ClojureNative atoms. */
#include <QApplication>
#include <QBoxLayout>
#include <QCalendarWidget>
#include <QCheckBox>
#include <QColor>
#include <QCloseEvent>
#include <QComboBox>
#include <QKeyEvent>
#include <QMetaEnum>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QWheelEvent>
#include <QCommandLinkButton>
#include <QDateTimeEdit>
#include <QDialog>
#include <QDial>
#include <QDoubleSpinBox>
#include <QFontComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QKeySequenceEdit>
#include <QLCDNumber>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMainWindow>
#include <QMetaMethod>
#include <QModelIndex>
#include <QMetaProperty>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTextEdit>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <cstring>
#include <exception>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <unordered_map>
#include <vector>

#include "convert.hpp"
#include <gc/gc.h>
#include <memory>

namespace jqt
{
  /* A ClojureNative value held only by Qt, inside a QVariant (experiment E2). The GC
   * doesn't scan Qt's heap, so the reference lives in an uncollectable cell:
   * the value stays reachable while any QVariant copy exists and becomes
   * collectable when the last copy goes away. */
  struct rooted_value
  {
    struct cell
    {
      jank::runtime::object_ref value;
    };
    std::shared_ptr<cell> c;

    rooted_value() = default;
    explicit rooted_value(jank::runtime::object_ref v)
      : c{ new(GC_malloc_uncollectable(sizeof(cell))) cell{ v }, [](cell *p) {
            p->~cell();
            GC_free(p);
          } }
    {
    }
    jank::runtime::object_ref get() const
    {
      return c ? c->value : jank::runtime::object_ref{ jank::runtime::jank_nil };
    }
    friend bool operator==(rooted_value const &a, rooted_value const &b)
    {
      return a.c == b.c || jank::runtime::equal(a.get(), b.get());
    }
  };
}
Q_DECLARE_METATYPE(jqt::rooted_value)

namespace jqt
{
  using jank::runtime::object_ref;
  using jank::runtime::make_box;
  using jank::runtime::jank_nil;
  using jank::runtime::obj::persistent_vector;
  using jank::runtime::detail::native_persistent_vector;

#define JQT_CLASSES(X)                                                           \
  X(QCalendarWidget) X(QCheckBox) X(QComboBox) X(QCommandLinkButton) X(QDateEdit) \
  X(QDateTimeEdit) X(QDial) X(QDoubleSpinBox) X(QFontComboBox) X(QFrame)        \
  X(QGroupBox) X(QKeySequenceEdit) X(QLCDNumber) X(QLabel) X(QLineEdit)         \
  X(QListView) X(QListWidget) X(QPlainTextEdit) X(QProgressBar) X(QPushButton)              \
  X(QRadioButton) X(QScrollArea) X(QScrollBar) X(QSlider) X(QSpinBox)          \
  X(QSplitter) X(QStackedWidget) X(QTabWidget) X(QTextEdit) X(QTimeEdit)       \
  X(QToolButton) X(QWidget) X(QMainWindow) X(QDialog) X(QTimer)

  inline int argc{ 1 };
  inline char arg0[]{ "cljn-qt" };
  inline char *argv[]{ arg0, nullptr };
  inline std::unordered_map<long long, QPointer<QObject>> objects;
  // Optional generated QObject classes, registered by cljn-qt.moc/defqobject.
  using object_factory = std::function<QObject *()>;
  inline std::unordered_map<std::string, object_factory> custom_classes;
  inline bool register_class(char const *name, object_factory factory)
  {
    custom_classes[name] = factory;
    return true;
  }
  inline long long next_id{ 1 };
  inline std::exception_ptr pending_exception;

  inline void ensure_app()
  {
    if(!qApp) new QApplication{ argc, argv };
  }
  inline int exec() { ensure_app(); return QApplication::exec(); }
  inline void quit() { if(qApp) QCoreApplication::quit(); }
  inline bool app_exists() { return qApp != nullptr; }
  inline bool on_gui_thread() { return qApp && QThread::currentThread() == qApp->thread(); }
  inline object_ref str(QString const &s) { return conv::string(s); }
  inline QString qstr(char const *s) { return QString::fromUtf8(s); }

  template <typename... Args>
  object_ref call_var(char const *name, Args const... args)
  {
    auto const v{ jank::runtime::__rt_ctx->find_var("cljn-qt.core", name) };
    if(!v.is_some()) throw std::runtime_error{ std::string{ "cljn-qt: no var " } + name };
    return v->deref().call(args...);
  }

  inline bool report_error(object_ref value, char const *kind, std::string const &what,
                           char const *ctx, long long id, char const *phase)
  {
    try
    {
      return jank::runtime::truthy(call_var("callback-error!", value, make_box(kind),
                                           make_box(what.c_str()), make_box(ctx), make_box(id),
                                           make_box(phase)));
    }
    catch(...) { std::cerr << "cljn-qt: on-error threw: " << what << std::endl; }
    return false;
  }

  // Run a Qt-invoked callback; exceptions never unwind into Qt. phase is
  // "handler" (signal/event/slot handlers), "override" (virtual functions)
  // or "call" (jobs, cleanup); see the contracts ADR.
  template <typename F>
  void guard(F &&f, char const *ctx, long long id = 0, char const *phase = "handler")
  {
    try { f(); }
    catch(...)
    {
      auto thrown{ std::current_exception() };
      object_ref value{ jank_nil };
      char const *kind{ "unknown" };
      std::string what{ "unknown exception" };
      try { throw; }
      catch(object_ref const &e) { value = e; kind = "value"; what = jank::runtime::to_code_string(e); }
      catch(jank::error_ref const &e) { kind = "error"; what = e->message; }
      catch(convert_error const &e) { kind = "convert"; what = e.what(); }
      catch(std::exception const &e) { kind = "exception"; what = e.what(); }
      catch(...) {}
      if(report_error(value, kind, what, ctx, id, phase)) return;
      if(!pending_exception) pending_exception = thrown;
      if(qApp) qApp->exit(1);
    }
  }

  // run!'s setup fn: unlike callbacks, a failure is never just reported.
  // Nothing useful is left running, so stop the loop and let run! rethrow,
  // whatever the :on-error mode.
  inline void run_setup(object_ref const f)
  {
    try { f.call(); }
    catch(...)
    {
      if(!pending_exception) pending_exception = std::current_exception();
      if(qApp) qApp->exit(1);
    }
  }

  inline void rethrow_pending()
  {
    auto e{ pending_exception };
    pending_exception = nullptr;
    if(e) std::rethrow_exception(e);
  }

  inline long long id_of(QObject *o)
  {
    auto v{ o->property("_jqt_id") };
    if(v.isValid()) return v.toLongLong();
    auto const id{ next_id++ };
    o->setProperty("_jqt_id", QVariant::fromValue<long long>(id));
    objects[id] = o;
    QObject::connect(o, &QObject::destroyed, [id] {
      objects.erase(id);
      guard([id] { call_var("forget!", make_box(id)); }, "destroyed", 0, "call");
    });
    return id;
  }
  // {:row :column :model id}, or nil for an invalid index.
  inline object_ref model_index(QModelIndex const &i)
  {
    if(!i.isValid()) return jank_nil;
    return conv::map({ { "row", make_box(i.row()) }, { "column", make_box(i.column()) },
                       { "model", make_box(id_of(const_cast<QAbstractItemModel *>(i.model()))) } });
  }
  inline QObject *object(long long id)
  {
    auto const it{ objects.find(id) };
    auto *o{ it == objects.end() ? nullptr : it->second.data() };
    if(!o) throw std::runtime_error{ "cljn-qt: dead or unknown object id " + std::to_string(id) };
    return o;
  }
  inline QWidget *widget(long long id)
  {
    auto *w{ qobject_cast<QWidget *>(object(id)) };
    if(!w) throw std::runtime_error{ "cljn-qt: object is not a widget" };
    return w;
  }
  // True for the classes qt/make creates natively (JQT_CLASSES) and QObject.
  inline bool builtin_class(char const *name)
  {
#define JQT_IS(T) if(!std::strcmp(name, #T)) return true;
    JQT_CLASSES(JQT_IS)
#undef JQT_IS
    return !std::strcmp(name, "QObject");
  }
  inline long long make(char const *name, long long parent)
  {
    ensure_app();
    auto *p{ parent ? object(parent) : nullptr };
    QObject *o{};
#define JQT_CREATE(T) if(!o && !std::strcmp(name, #T)) o = new T;
    JQT_CLASSES(JQT_CREATE)
#undef JQT_CREATE
    if(!o)
      if(auto it = custom_classes.find(name); it != custom_classes.end())
      {
        o = it->second();
        // Native wrappers without Q_OBJECT inherit their base metaObject's
        // className; retain the registered name for class-spec/make/on!.
        if(o) o->setProperty("_jqt_class", name);
      }
    if(!o) return 0;
    if(parent)
    {
      if(auto *w{ qobject_cast<QWidget *>(o) })
      {
        auto *pw{ qobject_cast<QWidget *>(p) };
        if(!pw) { delete o; throw std::runtime_error{ "cljn-qt: widget parent is not a widget" }; }
        w->setParent(pw);
      }
      else o->setParent(p);
    }
    return id_of(o);
  }
  inline bool alive(long long id)
  {
    auto const it{ objects.find(id) };
    return it != objects.end() && !it->second.isNull();
  }
  inline object_ref class_name(long long id)
  {
    auto *o{ object(id) };
    auto const registered{ o->property("_jqt_class") };
    return registered.isValid() ? str(registered.toString()) : make_box(o->metaObject()->className());
  }
  inline long long parent(long long id) { auto *p{ object(id)->parent() }; return p ? id_of(p) : 0; }
  inline object_ref children(long long id)
  {
    native_persistent_vector v;
    for(auto *o : object(id)->children())
      if(o->property("_jqt_id").isValid() && o->objectName() != "_jqt_receiver")
        v = v.push_back(make_box(id_of(o)));
    return make_box<persistent_vector>(v);
  }
  inline long long find(long long id, char const *name)
  {
    auto *o{ object(id)->findChild<QObject *>(qstr(name), Qt::FindChildrenRecursively) };
    return o ? id_of(o) : 0;
  }
  inline void destroy(long long id) { object(id)->deleteLater(); }
  inline void show(long long id) { widget(id)->show(); }

  inline int prop_count(long long id) { return object(id)->metaObject()->propertyCount(); }
  inline object_ref prop_info(long long id, int i)
  {
    auto const p{ object(id)->metaObject()->property(i) };
    char const *kind{ "other" };
    if(p.isFlagType()) kind = "flags";
    else if(p.isEnumType()) kind = "enum";
    else switch(p.typeId())
    {
      case QMetaType::Bool: kind = "bool"; break;
      case QMetaType::Int: case QMetaType::UInt: case QMetaType::Short:
      case QMetaType::UShort: case QMetaType::LongLong: case QMetaType::ULongLong:
        kind = "int"; break;
      case QMetaType::Double: case QMetaType::Float: kind = "real"; break;
      case QMetaType::QString: kind = "string"; break;
      case QMetaType::QSize: case QMetaType::QSizeF: kind = "size"; break;
      case QMetaType::QPoint: case QMetaType::QPointF: kind = "point"; break;
      case QMetaType::QRect: case QMetaType::QRectF: kind = "rect"; break;
      case QMetaType::QStringList: kind = "list"; break;
      case QMetaType::QUrl: kind = "url"; break;
      case QMetaType::QColor: kind = "color"; break;
      case QMetaType::QDate: case QMetaType::QTime: case QMetaType::QDateTime: kind = "text"; break;
      case QMetaType::QVariant: kind = "variant"; break;
      case QMetaType::QVariantList: kind = "list"; break;
      case QMetaType::QVariantMap: kind = "map"; break;
      default:
        if(p.metaType().flags() & QMetaType::PointerToQObject) kind = "object";
        break;
    }
    return make_box<persistent_vector>(native_persistent_vector{
      make_box(p.name()), make_box(kind), make_box(p.isWritable())
    });
  }
  inline object_ref to_jank(QVariant const &v)
  {
    switch(v.typeId())
    {
      case QMetaType::Bool: return make_box(v.toBool());
      case QMetaType::Int: case QMetaType::UInt: case QMetaType::Short: case QMetaType::UShort:
      case QMetaType::Long: case QMetaType::LongLong: case QMetaType::ULong: case QMetaType::ULongLong:
        return make_box(v.toLongLong());
      case QMetaType::Double: case QMetaType::Float: return make_box(v.toDouble());
      case QMetaType::QString: return str(v.toString());
      case QMetaType::QModelIndex: return model_index(v.toModelIndex());
      case QMetaType::QSize: return conv::size(v.toSize());
      case QMetaType::QSizeF: return conv::size(v.toSizeF());
      case QMetaType::QPoint: return conv::point(v.toPoint());
      case QMetaType::QPointF: return conv::point(v.toPointF());
      case QMetaType::QRect: return conv::rect(v.toRect());
      case QMetaType::QRectF: return conv::rect(v.toRectF());
      case QMetaType::QColor: return conv::color(v.value<QColor>());
      case QMetaType::QUrl: return conv::url(v.toUrl());
      case QMetaType::QStringList: return conv::strings(v.toStringList());
      case QMetaType::QVariantList:
      {
        native_persistent_vector out;
        for(auto const &x : v.toList()) out = out.push_back(to_jank(x));
        return make_box<persistent_vector>(out);
      }
      case QMetaType::QVariantMap:
      {
        object_ref m{ jank::runtime::obj::persistent_hash_map::empty() };
        auto const map{ v.toMap() };
        for(auto it{ map.begin() }; it != map.end(); ++it)
          m = jank::runtime::assoc(m, str(it.key()), to_jank(it.value()));
        return m;
      }
      case QMetaType::QObjectStar:
      {
        auto *o{ v.value<QObject *>() };
        return o ? make_box(id_of(o)) : jank_nil;
      }
      case QMetaType::QVariant: return to_jank(v.value<QVariant>()); // nested variant
      case QMetaType::Nullptr: case QMetaType::UnknownType: return jank_nil;
      default:
        if(v.metaType() == QMetaType::fromType<rooted_value>()) return v.value<rooted_value>().get();
        if(v.metaType().flags() & QMetaType::PointerToQObject)
        {
          auto *o{ *static_cast<QObject *const *>(v.constData()) };
          return o ? make_box(id_of(o)) : jank_nil;
        }
        if(v.isNull() && !v.canConvert<QString>()) return jank_nil;
        return v.canConvert<QString>() ? str(v.toString()) : jank_nil;
    }
  }

  // Generic ClojureNative -> QVariant: nil, booleans, integers, reals, strings,
  // keywords (as names), vectors/lists/sets -> QVariantList,
  // maps -> QVariantMap (keys stringified; keywords without ':').
  // Anything else (functions, atoms, records, resources) is kept as the
  // ClojureNative value itself (rooted_value), opaque to Qt; to_jank returns it.
  inline QVariant to_variant(object_ref value, int depth = 0)
  {
    using namespace jank::runtime;
    if(depth > 64) throw std::runtime_error{ "cljn-qt: value nested too deeply" };
    if(value.is_nil()) return {};
    auto const key_name = [](object_ref k) {
      if(k.get_type() == object_type::keyword)
      {
        auto const s{ to_string(k) };
        return qstr(s.c_str() + 1);
      }
      return qstr(to_string(k).c_str());
    };
    switch(value.get_type())
    {
      case object_type::boolean: return QVariant{ truthy(value) };
      case object_type::integer: case object_type::small_integer:
        return QVariant::fromValue<long long>(to_int(value));
      case object_type::real: case object_type::small_real: return QVariant{ value.to_real() };
      case object_type::persistent_string: return QVariant{ qstr(to_string(value).c_str()) };
      case object_type::keyword: return QVariant{ key_name(value) };
      default: break;
    }
    if(is_map(value))
    {
      QVariantMap m;
      for(auto it{ seq(value) }; it.is_some(); it = next(it))
      {
        auto const e{ first(it) };
        m.insert(key_name(nth(e, make_box(0))), to_variant(nth(e, make_box(1)), depth + 1));
      }
      return m;
    }
    if(is_sequential(value) || is_set(value))
    {
      QVariantList l;
      for(auto it{ seq(value) }; it.is_some(); it = next(it)) l.push_back(to_variant(first(it), depth + 1));
      return l;
    }
    return QVariant::fromValue(rooted_value{ value });
  }

  // A QVariant whose metaType() is exactly `type`. For type QVariant the
  // result wraps the converted value, so constData() points at a QVariant.
  inline QVariant typed_variant(object_ref value, QMetaType type)
  {
    using namespace jank::runtime;
    auto const bad = [&] {
      return std::runtime_error{ std::string{ "cljn-qt: invalid value for " } + type.name() + ": "
                                 + to_code_string(value).c_str() };
    };
    switch(type.id())
    {
      case QMetaType::Bool:
        if(value.get_type() == object_type::boolean) return QVariant{ truthy(value) };
        throw bad();
      case QMetaType::Int:
        if(value.get_type() == object_type::integer || value.get_type() == object_type::small_integer)
        {
          auto const n{ to_int(value) };
          if(n >= std::numeric_limits<int>::min() && n <= std::numeric_limits<int>::max())
            return QVariant{ static_cast<int>(n) };
        }
        throw bad();
      case QMetaType::Double:
        if(is_number(value)) return QVariant{ value.to_real() };
        throw bad();
      case QMetaType::QString:
        if(value.get_type() == object_type::persistent_string) return QVariant{ qstr(to_string(value).c_str()) };
        throw bad();
      case QMetaType::QVariant:
      {
        auto const inner{ to_variant(value) };
        return QVariant{ type, &inner };
      }
      case QMetaType::QVariantList:
        if(!value.is_nil() && !is_map(value) && (is_sequential(value) || is_set(value)))
          return QVariant{ to_variant(value).toList() };
        throw bad();
      case QMetaType::QVariantMap:
        if(is_map(value)) return QVariant{ to_variant(value).toMap() };
        throw bad();
      default: break;
    }
    if(type.flags() & QMetaType::PointerToQObject)
    {
      QObject *o{};
      if(value.get_type() == object_type::integer || value.get_type() == object_type::small_integer)
        o = object(to_int(value));
      else if(!value.is_nil()) throw bad();
      if(o && type.metaObject() && !o->metaObject()->inherits(type.metaObject())) throw bad();
      return QVariant{ type, &o };
    }
    throw std::runtime_error{ std::string{ "cljn-qt: unsupported Qt type " } + type.name() };
  }

  inline object_ref read(long long id, char const *name)
  {
    auto *o{ object(id) };
    auto const p{ o->metaObject()->property(o->metaObject()->indexOfProperty(name)) };
    auto const v{ p.read(o) };
    if(p.isEnumType())
    {
      auto const e{ p.enumerator() };
      return make_box((e.isFlag() ? e.valueToKeys(v.toInt()) : QByteArray{ e.valueToKey(v.toInt()) }).constData());
    }
    return to_jank(v);
  }
  inline bool write_prop(long long id, char const *name, QVariant const &v, bool quiet)
  {
    auto *o{ object(id) };
    auto const i{ o->metaObject()->indexOfProperty(name) };
    if(i < 0) return false;
    auto const prop{ o->metaObject()->property(i) };
    // An equal value is not written: setters such as QLineEdit::setText reset
    // the cursor and undo history even when nothing changes, which breaks
    // controlled inputs that write typed text back.
    if(prop.isReadable() && prop.read(o) == v) return true;
    std::optional<QSignalBlocker> blocker;
    if(quiet) blocker.emplace(o);
    return prop.write(o, v);
  }
  // Typed Qt value properties (geometry, QStringList, QUrl) through the shared
  // converters. Returns false on a bad value, like the other writers.
  inline bool write_converted(long long id, char const *name, object_ref value, bool quiet)
  {
    auto *o{ object(id) };
    auto const i{ o->metaObject()->indexOfProperty(name) };
    if(i < 0) return false;
    QVariant v;
    try
    {
      switch(o->metaObject()->property(i).typeId())
      {
        case QMetaType::QSize: v = conv::to_qsize(value); break;
        case QMetaType::QSizeF: v = conv::to_qsizef(value); break;
        case QMetaType::QPoint: v = conv::to_qpoint(value); break;
        case QMetaType::QPointF: v = conv::to_qpointf(value); break;
        case QMetaType::QRect: v = conv::to_qrect(value); break;
        case QMetaType::QRectF: v = conv::to_qrectf(value); break;
        case QMetaType::QStringList: v = conv::to_qstringlist(value); break;
        case QMetaType::QUrl: v = conv::to_qurl(value); break;
        default: return false;
      }
    }
    catch(convert_error const &) { return false; }
    return write_prop(id, name, v, quiet);
  }
  // Generic write for variant/list/map/object properties. A QVariant
  // property receives the value itself, not a variant-wrapped variant.
  inline bool write_value(long long id, char const *name, object_ref value, bool quiet)
  {
    auto *o{ object(id) };
    auto const i{ o->metaObject()->indexOfProperty(name) };
    if(i < 0) return false;
    auto const type{ o->metaObject()->property(i).metaType() };
    if(type.id() == QMetaType::QStringList) return write_converted(id, name, value, quiet);
    return write_prop(id, name, type.id() == QMetaType::QVariant ? to_variant(value) : typed_variant(value, type), quiet);
  }
  inline bool write_bool(long long id, char const *p, bool v, bool q) { return write_prop(id, p, v, q); }
  inline bool write_real(long long id, char const *p, double v, bool q) { return write_prop(id, p, v, q); }
  inline bool write_int(long long id, char const *p, long long v, bool q) { return write_prop(id, p, QVariant::fromValue(v), q); }
  inline bool write_str(long long id, char const *p, char const *v, bool q) { return write_prop(id, p, qstr(v), q); }
  inline bool write_color(long long id, char const *p, object_ref v, bool q)
  {
    try { return write_prop(id, p, conv::to_qcolor(v), q); }
    catch(convert_error const &) { return false; }
  }
  inline bool reset(long long id, char const *p, bool quiet)
  {
    auto *o{ object(id) }; auto const prop{ o->metaObject()->property(o->metaObject()->indexOfProperty(p)) };
    if(!prop.isResettable()) return false;
    std::optional<QSignalBlocker> blocker; if(quiet) blocker.emplace(o);
    return prop.reset(o);
  }

  inline int method_count(long long id) { return object(id)->metaObject()->methodCount(); }
  inline object_ref signal_info(long long id, int i)
  {
    auto const m{ object(id)->metaObject()->method(i) };
    if(m.methodType() != QMetaMethod::Signal) return jank_nil;
    native_persistent_vector params;
    for(auto const &p : m.parameterTypes()) params = params.push_back(make_box(p.constData()));
    return make_box<persistent_vector>(native_persistent_vector{ make_box(m.name().constData()), make_box(m.methodSignature().constData()), make_box<persistent_vector>(params) });
  }

  class receiver final : public QObject
  {
  public:
    receiver(QObject *owner, long long id) : QObject(owner), id(id)
    { setObjectName("_jqt_receiver"); }
    bool add(QMetaMethod m)
    {
      for(auto const &w : wired) if(w.methodIndex() == m.methodIndex()) return true;
      auto slot{ QObject::staticMetaObject.methodCount() + static_cast<int>(wired.size()) };
      if(!QMetaObject::connect(parent(), m.methodIndex(), this, slot, Qt::DirectConnection)) return false;
      wired.push_back(m);
      return true;
    }
    int qt_metacall(QMetaObject::Call call, int slot, void **args) override
    {
      slot = QObject::qt_metacall(call, slot, args);
      if(slot < 0 || call != QMetaObject::InvokeMetaMethod) return slot;
      if(slot < static_cast<int>(wired.size())) fire(wired[slot], args);
      return -1;
    }
  private:
    void fire(QMetaMethod const &m, void **args)
    {
      auto const name{ m.name() };
      guard([&] {
        native_persistent_vector values;
        for(int i{}; i < m.parameterCount(); ++i)
          values = values.push_back(to_jank(QVariant{ m.parameterMetaType(i), args[i + 1] }));
        call_var("dispatch!", make_box(id), make_box(m.methodIndex()),
                 make_box<persistent_vector>(values), make_box(name.constData()));
      }, name.constData(), id);
    }
    long long id;
    std::vector<QMetaMethod> wired;
  };
  inline bool connect(long long id, int method)
  {
    auto *o{ object(id) };
    receiver *r{};
    for(auto *child : o->children())
      if((r = dynamic_cast<receiver *>(child))) break;
    if(!r) r = new receiver{ o, id };
    return r->add(o->metaObject()->method(method));
  }

  inline void set_layout(long long id, char const *kind)
  {
    auto *w{ widget(id) };
    if(w->layout()) return;
    if(!std::strcmp(kind, "vbox")) new QVBoxLayout{ w };
    else if(!std::strcmp(kind, "hbox")) new QHBoxLayout{ w };
    else if(!std::strcmp(kind, "grid")) new QGridLayout{ w };
    else throw std::runtime_error{ "cljn-qt: unknown layout" };
  }
  inline bool layout_add(long long parent, long long child, int stretch, int row, int col)
  {
    auto *p{ qobject_cast<QWidget *>(object(parent)) };
    auto *w{ qobject_cast<QWidget *>(object(child)) };
    auto *l{ p ? p->layout() : nullptr };
    if(!l || !w) return false;
    if(auto *g{ qobject_cast<QGridLayout *>(l) }) g->addWidget(w, row, col);
    else if(auto *b{ qobject_cast<QBoxLayout *>(l) }) b->addWidget(w, stretch);
    else return false;
    return true;
  }

  // Declarative trees (cljn-qt.ui).
  inline void reparent(long long id, long long parent)
  {
    auto *o{ object(id) };
    auto *p{ object(parent) };
    if(auto *w{ qobject_cast<QWidget *>(o) })
    {
      auto *pw{ qobject_cast<QWidget *>(p) };
      if(!pw) throw std::runtime_error{ "cljn-qt: widget parent is not a widget" };
      w->setParent(pw);
    }
    else o->setParent(p);
  }
  inline bool has_layout(long long id)
  {
    auto *w{ qobject_cast<QWidget *>(object(id)) };
    return w && w->layout();
  }
  inline bool grid_add(long long parent, long long child, int row, int col, int rows, int cols)
  {
    auto *p{ qobject_cast<QWidget *>(object(parent)) };
    auto *w{ qobject_cast<QWidget *>(object(child)) };
    auto *g{ p ? qobject_cast<QGridLayout *>(p->layout()) : nullptr };
    if(!g || !w) return false;
    g->removeWidget(w); // moving within the grid
    g->addWidget(w, row, col, rows, cols);
    return true;
  }
  // Index of child in parent's box layout, or -1.
  inline int layout_index(long long parent, long long child)
  {
    auto *p{ qobject_cast<QWidget *>(object(parent)) };
    auto *w{ qobject_cast<QWidget *>(object(child)) };
    auto *l{ p ? p->layout() : nullptr };
    return l && w ? l->indexOf(w) : -1;
  }
  inline void layout_stretch(long long parent, long long child, int stretch)
  {
    if(auto *p = qobject_cast<QWidget *>(object(parent)))
      if(auto *b = qobject_cast<QBoxLayout *>(p->layout()))
        b->setStretchFactor(widget(child), stretch);
  }
  // Move child to position index of parent's box layout.
  inline bool layout_insert(long long parent, long long child, int index, int stretch)
  {
    auto *p{ qobject_cast<QWidget *>(object(parent)) };
    auto *w{ qobject_cast<QWidget *>(object(child)) };
    auto *b{ p ? qobject_cast<QBoxLayout *>(p->layout()) : nullptr };
    if(!b || !w) return false;
    b->removeWidget(w);
    b->insertWidget(index, w, stretch);
    return true;
  }
  // Take child out of parent's layout and hide it, ahead of deleteLater.
  inline void layout_remove(long long parent, long long child)
  {
    auto *p{ qobject_cast<QWidget *>(object(parent)) };
    auto *w{ qobject_cast<QWidget *>(object(child)) };
    if(!w) return;
    if(p && p->layout()) p->layout()->removeWidget(w);
    w->hide();
  }
  inline void layout_config(long long id, int spacing, int left, int top, int right, int bottom)
  {
    auto *w{ qobject_cast<QWidget *>(object(id)) };
    auto *l{ w ? w->layout() : nullptr };
    if(!l) throw std::runtime_error{ "cljn-qt: object has no layout" };
    if(spacing >= 0) l->setSpacing(spacing);
    if(left >= 0) l->setContentsMargins(left, top, right, bottom);
  }

  inline bool post(long long job, int delay)
  {
    if(!qApp) return false;
    return QMetaObject::invokeMethod(qApp, [job, delay] {
      auto run{ [job] { guard([job] { call_var("run-job!", make_box(job)); }, "job", 0, "call"); } };
      if(delay > 0) QTimer::singleShot(delay, qApp, run); else run();
    }, Qt::QueuedConnection);
  }
  inline void drain_deletes() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }

  // Event hooks: one filter object per watched object. Qt-owned state is only
  // the watched id and the set of event types; handlers stay in ClojureNative atoms.
  inline object_ref event_data(QEvent *e)
  {
    auto const mouse_button = [](Qt::MouseButton b) -> char const * {
      switch(b)
      {
        case Qt::LeftButton: return "left";
        case Qt::RightButton: return "right";
        case Qt::MiddleButton: return "middle";
        case Qt::NoButton: return "none";
        default: return "other";
      }
    };
    auto const modifiers = [&](Qt::KeyboardModifiers m) {
      native_persistent_vector v;
      if(m & Qt::ShiftModifier) v = v.push_back(make_box("shift"));
      if(m & Qt::ControlModifier) v = v.push_back(make_box("control"));
      if(m & Qt::AltModifier) v = v.push_back(make_box("alt"));
      if(m & Qt::MetaModifier) v = v.push_back(make_box("meta"));
      return make_box<persistent_vector>(v);
    };
    native_persistent_vector kv;
    // Flat [name value ...]; ClojureNative turns names into keywords.
    auto put = [&](char const *k, object_ref v) { kv = kv.push_back(make_box(k)).push_back(v); };
    switch(e->type())
    {
      case QEvent::MouseButtonPress: case QEvent::MouseButtonRelease:
      case QEvent::MouseButtonDblClick: case QEvent::MouseMove:
      {
        auto *m = static_cast<QMouseEvent *>(e);
        put("x", make_box(m->position().x()));
        put("y", make_box(m->position().y()));
        put("button", make_box(mouse_button(m->button())));
        put("modifiers", modifiers(m->modifiers()));
        break;
      }
      case QEvent::Wheel:
      {
        auto *w = static_cast<QWheelEvent *>(e);
        put("x", make_box(w->position().x()));
        put("y", make_box(w->position().y()));
        put("delta-x", make_box(w->angleDelta().x()));
        put("delta-y", make_box(w->angleDelta().y()));
        put("modifiers", modifiers(w->modifiers()));
        break;
      }
      case QEvent::KeyPress: case QEvent::KeyRelease:
      {
        auto *k = static_cast<QKeyEvent *>(e);
        auto const key = QMetaEnum::fromType<Qt::Key>().valueToKey(k->key());
        put("key", key ? make_box(key) : make_box(static_cast<long long>(k->key())));
        put("text", str(k->text()));
        put("auto-repeat", make_box(k->isAutoRepeat()));
        put("modifiers", modifiers(k->modifiers()));
        break;
      }
      case QEvent::Resize:
      {
        auto *r = static_cast<QResizeEvent *>(e);
        put("width", make_box(r->size().width()));
        put("height", make_box(r->size().height()));
        put("old-width", make_box(r->oldSize().width()));
        put("old-height", make_box(r->oldSize().height()));
        break;
      }
      default: break;
    }
    return make_box<persistent_vector>(kv);
  }

  class event_hook final : public QObject
  {
  public:
    event_hook(QObject *watched, long long id) : QObject(watched), id(id)
    { setObjectName("_jqt_event_hook"); watched->installEventFilter(this); }
    std::vector<int> types; // QEvent::Type values with handlers
  protected:
    bool eventFilter(QObject *watched, QEvent *e) override
    {
      if(watched != parent()) return false;
      auto const t = static_cast<int>(e->type());
      if(std::find(types.begin(), types.end(), t) == types.end()) return false;
      bool consumed = false;
      guard([&] {
        consumed = jank::runtime::truthy(call_var("dispatch-event!", make_box(id),
                                                 make_box(t), event_data(e)));
      }, "event", id);
      return consumed;
    }
  private:
    long long id;
  };
  inline event_hook *hook(long long id, bool create)
  {
    auto *o{ object(id) };
    for(auto *child : o->children())
      if(auto *h = dynamic_cast<event_hook *>(child)) return h;
    return create ? new event_hook{ o, id } : nullptr;
  }
  inline int event_type(char const *name)
  {
    bool ok{};
    auto const v = QMetaEnum::fromType<QEvent::Type>().keyToValue(name, &ok);
    return ok ? v : -1;
  }
  inline object_ref event_type_name(int t)
  {
    auto const n = QMetaEnum::fromType<QEvent::Type>().valueToKey(t);
    return n ? make_box(n) : jank_nil;
  }
  inline void watch_event(long long id, int t, bool on)
  {
    auto *h = hook(id, on);
    if(!h) return;
    auto it = std::find(h->types.begin(), h->types.end(), t);
    if(on && it == h->types.end()) h->types.push_back(t);
    if(!on && it != h->types.end()) h->types.erase(it);
  }
}

/* QObject pointers in typed interop are ids (ADR: weak references). A result
 * becomes the object's id (nil for null). An argument takes an id or nil and
 * is checked with qobject_cast, so a wrong class or dead id throws
 * jqt::convert_error instead of passing a bad pointer. Ownership is not
 * transferred either way: Qt's parent rules apply, and an unparented object
 * returned from C++ lives until qt/destroy!. */
namespace jank::runtime
{
  template <typename T>
  requires(std::derived_from<T, QObject>)
  struct convert<T *>
  {
    static object_ref into_object(T *const p)
    {
      return p ? make_box(jqt::id_of(const_cast<std::remove_const_t<T> *>(p))) : object_ref{ jank_nil };
    }
    static T *from_object(object_ref const o)
    {
      if(o.is_nil()) return nullptr;
      if(!jqt::conv::is_int(o)) jqt::conv::fail("an object id or nil", o);
      auto const id{ to_int(o) };
      auto const it{ jqt::objects.find(id) };
      auto *obj{ it == jqt::objects.end() ? nullptr : it->second.data() };
      if(!obj) throw jqt::convert_error{ "cljn-qt: dead or unknown object id " + std::to_string(id) };
      auto *p{ qobject_cast<T *>(obj) };
      if(!p)
        throw jqt::convert_error{ std::string{ "cljn-qt: object " } + std::to_string(id) + " is a "
                                  + obj->metaObject()->className() + ", expected "
                                  + T::staticMetaObject.className() };
      return p;
    }
  };
}
