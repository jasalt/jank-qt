#pragma once

/* jank-qt's fixed Qt kernel. Adapted from glimmer-qt (MIT), see LICENSE.
 * Qt-owned callbacks contain only integer ids; jank values stay in jank atoms. */
#include <QApplication>
#include <QBoxLayout>
#include <QCalendarWidget>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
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
#include <QListWidget>
#include <QMainWindow>
#include <QMetaMethod>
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
#include <algorithm>
#include <cstring>
#include <exception>
#include <iostream>
#include <mutex>
#include <optional>
#include <set>
#include <unordered_map>
#include <vector>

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
  X(QListWidget) X(QPlainTextEdit) X(QProgressBar) X(QPushButton)              \
  X(QRadioButton) X(QScrollArea) X(QScrollBar) X(QSlider) X(QSpinBox)          \
  X(QSplitter) X(QStackedWidget) X(QTabWidget) X(QTextEdit) X(QTimeEdit)       \
  X(QToolButton) X(QWidget) X(QMainWindow) X(QDialog) X(QTimer)

  inline int argc{ 1 };
  inline char arg0[]{ "jank-qt" };
  inline char *argv[]{ arg0, nullptr };
  inline std::unordered_map<long long, QPointer<QObject>> objects;
  inline long long next_id{ 1 };
  inline std::exception_ptr pending_exception;
  inline object_ref pending_value{ jank_nil };

  inline void ensure_app()
  {
    if(!qApp) new QApplication{ argc, argv };
  }
  inline int exec() { ensure_app(); return QApplication::exec(); }
  inline void quit() { if(qApp) QCoreApplication::quit(); }
  inline bool on_gui_thread() { return qApp && QThread::currentThread() == qApp->thread(); }
  inline object_ref str(QString const &s) { return make_box(s.toUtf8().constData()); }
  inline QString qstr(char const *s) { return QString::fromUtf8(s); }

  template <typename... Args>
  object_ref call_var(char const *name, Args const... args)
  {
    auto const v{ jank::runtime::__rt_ctx->find_var("jank-qt.core", name) };
    if(!v.is_some()) throw std::runtime_error{ std::string{ "jank-qt: no var " } + name };
    return v->deref().call(args...);
  }

  inline bool report_error(object_ref value, char const *kind, std::string const &what,
                           char const *ctx)
  {
    try
    {
      return jank::runtime::truthy(call_var("callback-error!", value, make_box(kind),
                                           make_box(what.c_str()), make_box(ctx)));
    }
    catch(...) { std::cerr << "jank-qt: on-error threw: " << what << std::endl; }
    return false;
  }

  template <typename F>
  void guard(F &&f, char const *ctx = "callback")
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
      catch(std::exception const &e) { kind = "exception"; what = e.what(); }
      catch(...) {}
      if(report_error(value, kind, what, ctx)) return;
      if(!pending_exception) { pending_exception = thrown; pending_value = value; }
      if(qApp) qApp->exit(1);
    }
  }

  inline void rethrow_pending()
  {
    auto e{ pending_exception };
    pending_exception = nullptr;
    pending_value = jank_nil;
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
      guard([id] { call_var("forget!", make_box(id)); }, "destroyed");
    });
    return id;
  }
  inline QObject *object(long long id)
  {
    auto const it{ objects.find(id) };
    auto *o{ it == objects.end() ? nullptr : it->second.data() };
    if(!o) throw std::runtime_error{ "jank-qt: dead or unknown object id " + std::to_string(id) };
    return o;
  }
  inline QWidget *widget(long long id)
  {
    auto *w{ qobject_cast<QWidget *>(object(id)) };
    if(!w) throw std::runtime_error{ "jank-qt: object is not a widget" };
    return w;
  }
  inline long long make(char const *name, long long parent)
  {
    ensure_app();
    QObject *o{};
#define JQT_CREATE(T) if(!o && !std::strcmp(name, #T)) o = new T;
    JQT_CLASSES(JQT_CREATE)
#undef JQT_CREATE
    if(!o) return 0;
    if(parent)
    {
      auto *p{ object(parent) };
      if(auto *w{ qobject_cast<QWidget *>(o) }) w->setParent(qobject_cast<QWidget *>(p));
      else o->setParent(p);
    }
    return id_of(o);
  }
  inline bool alive(long long id)
  {
    auto const it{ objects.find(id) };
    return it != objects.end() && !it->second.isNull();
  }
  inline object_ref class_name(long long id) { return make_box(object(id)->metaObject()->className()); }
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
  inline object_ref prop_name(long long id, int i)
  { return make_box(object(id)->metaObject()->property(i).name()); }
  inline object_ref prop_kind(long long id, int i)
  {
    auto const p{ object(id)->metaObject()->property(i) };
    char const *kind{ "other" };
    if(!p.isWritable()) kind = "read-only";
    else if(p.isFlagType()) kind = "flags";
    else if(p.isEnumType()) kind = "enum";
    else switch(p.typeId())
    {
      case QMetaType::Bool: kind = "bool"; break;
      case QMetaType::Int: case QMetaType::UInt: case QMetaType::Short:
      case QMetaType::UShort: case QMetaType::LongLong: case QMetaType::ULongLong:
        kind = "int"; break;
      case QMetaType::Double: case QMetaType::Float: kind = "real"; break;
      case QMetaType::QString: kind = "string"; break;
      case QMetaType::QSize: kind = "size"; break;
      case QMetaType::QPoint: kind = "point"; break;
      case QMetaType::QRect: kind = "rect"; break;
      case QMetaType::QColor: kind = "color"; break;
      case QMetaType::QDate: case QMetaType::QTime: case QMetaType::QDateTime:
      case QMetaType::QUrl: kind = "text"; break;
      default: break;
    }
    return make_box(kind);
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
    switch(v.typeId())
    {
      case QMetaType::Bool: return make_box(v.toBool());
      case QMetaType::Int: case QMetaType::UInt: case QMetaType::Short: case QMetaType::UShort:
      case QMetaType::Long: case QMetaType::LongLong: case QMetaType::ULong: case QMetaType::ULongLong:
        return make_box(v.toLongLong());
      case QMetaType::Double: case QMetaType::Float: return make_box(v.toDouble());
      case QMetaType::QString: return str(v.toString());
      case QMetaType::QSize: return make_box<persistent_vector>(native_persistent_vector{ make_box(v.toSize().width()), make_box(v.toSize().height()) });
      case QMetaType::QPoint: return make_box<persistent_vector>(native_persistent_vector{ make_box(v.toPoint().x()), make_box(v.toPoint().y()) });
      case QMetaType::QRect: { auto r{ v.toRect() }; return make_box<persistent_vector>(native_persistent_vector{ make_box(r.x()), make_box(r.y()), make_box(r.width()), make_box(r.height()) }); }
      case QMetaType::QColor: return str(v.value<QColor>().name(QColor::HexRgb));
      default: return v.canConvert<QString>() ? str(v.toString()) : jank_nil;
    }
  }
  inline bool write_prop(long long id, char const *name, QVariant const &v, bool quiet)
  {
    auto *o{ object(id) };
    auto const i{ o->metaObject()->indexOfProperty(name) };
    if(i < 0) return false;
    std::optional<QSignalBlocker> blocker;
    if(quiet) blocker.emplace(o);
    return o->metaObject()->property(i).write(o, v);
  }
#define JQT_WRITE(N, T) inline bool N(long long id, char const *p, T v, bool q) { return write_prop(id, p, QVariant{ v }, q); }
  JQT_WRITE(write_bool, bool)
  JQT_WRITE(write_real, double)
#undef JQT_WRITE
  inline bool write_int(long long id, char const *p, long long v, bool q) { return write_prop(id, p, QVariant::fromValue(v), q); }
  inline bool write_str(long long id, char const *p, char const *v, bool q) { return write_prop(id, p, qstr(v), q); }
  inline bool write_size(long long id, char const *p, int w, int h, bool q) { return write_prop(id, p, QSize(w, h), q); }
  inline bool write_point(long long id, char const *p, int x, int y, bool q) { return write_prop(id, p, QPoint(x, y), q); }
  inline bool write_rect(long long id, char const *p, int x, int y, int w, int h, bool q) { return write_prop(id, p, QRect(x, y, w, h), q); }
  inline bool write_color(long long id, char const *p, char const *v, bool q) { auto c{ QColor::fromString(qstr(v)) }; return c.isValid() && write_prop(id, p, c, q); }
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
      if(connected.count(m.methodIndex())) return true;
      auto slot{ QObject::staticMetaObject.methodCount() + static_cast<int>(wired.size()) };
      wired.push_back(m);
      if(!QMetaObject::connect(parent(), m.methodIndex(), this, slot, Qt::DirectConnection)) return false;
      connected.insert(m.methodIndex());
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
      guard([&] {
        native_persistent_vector values;
        for(int i{}; i < m.parameterCount(); ++i)
        {
          QVariant v{ m.parameterMetaType(i), args[i + 1] };
          switch(v.typeId())
          {
            case QMetaType::Bool: values = values.push_back(make_box(v.toBool())); break;
            case QMetaType::Int: case QMetaType::UInt: values = values.push_back(make_box(v.toInt())); break;
            case QMetaType::Double: case QMetaType::Float: values = values.push_back(make_box(v.toDouble())); break;
            default: values = values.push_back(str(v.toString()));
          }
        }
        call_var("dispatch!", make_box(id),
                 make_box(parent()->metaObject()->indexOfMethod(m.methodSignature().constData())),
                 make_box<persistent_vector>(values));
      }, "signal");
    }
    long long id;
    std::vector<QMetaMethod> wired;
    std::set<int> connected;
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
    else throw std::runtime_error{ "jank-qt: unknown layout" };
  }
  inline bool layout_add(long long parent, long long child, int stretch, int row, int col)
  {
    auto *l{ widget(parent)->layout() };
    auto *w{ widget(child) };
    if(!l) return false;
    if(auto *g{ qobject_cast<QGridLayout *>(l) }) g->addWidget(w, row, col);
    else if(auto *b{ qobject_cast<QBoxLayout *>(l) }) b->addWidget(w, stretch);
    else return false;
    return true;
  }

  inline std::mutex post_mutex;
  inline bool post(long long job, int delay)
  {
    std::lock_guard lock{ post_mutex };
    if(!qApp) return false;
    return QMetaObject::invokeMethod(qApp, [job, delay] {
      auto run{ [job] { guard([job] { call_var("run-job!", make_box(job)); }, "job"); } };
      if(delay > 0) QTimer::singleShot(delay, qApp, run); else run();
    }, Qt::QueuedConnection);
  }
  inline void drain_deletes() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }
}
