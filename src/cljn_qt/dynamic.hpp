#pragma once
#include "qobject.hpp"
#include <QtCore/private/qmetaobjectbuilder_p.h>
#include <memory>

// Experimental Qt-private-API backend. No moc or per-class C++ generation.
// A class definition is immutable once finished; instances share it. New
// versions are separate definitions, so existing instances never see indexes
// or metadata change underneath them.
//
// Inheritance: a definition copies its base's method and property tables and
// appends its own, so a local index (relative to QObject) addresses the whole
// runtime chain. Each entry remembers the class that declared it, for
// QMetaObject::activate and parameter metadata. Overrides replace a handler in
// the copied table without adding metadata.
namespace jqt_dynamic
{
  struct method_def
  {
    std::string ns, handler; // empty handler: signal
    QMetaType result;
    QMetaObject const *owner{}; // declaring class; set by finish for own entries
    int local{}; // index within owner's own methods
  };
  struct property_def
  {
    QMetaType type;
    QVariant initial;
    int notify; // owner-local signal index
    QMetaObject const *owner{};
  };
  struct definition
  {
    std::shared_ptr<definition const> base; // keeps the base meta-object alive
    QMetaObject *meta{};
    std::size_t inherited_methods{}, inherited_props{};
    std::vector<method_def> methods; // indexed by local method index
    std::vector<property_def> props; // indexed by local property index
    ~definition() { free(meta); } // toMetaObject allocates one malloc block
  };
  inline std::unordered_map<std::string, std::unique_ptr<QMetaObjectBuilder>> building;
  inline std::unordered_map<std::string, std::shared_ptr<definition>> pending, definitions;

  inline void copy_into(QMetaType type, void *target, void const *source)
  {
    type.destruct(target);
    type.construct(target, source);
  }

  class instance final : public QObject
  {
    std::shared_ptr<definition const> def;
    std::vector<QVariant> values;
    // QObject* properties don't own their target; when it is destroyed the
    // property becomes null and NOTIFY fires, so reads never see a dangling pointer.
    std::vector<QMetaObject::Connection> watches;

    void watch(int index)
    {
      QObject::disconnect(watches[index]);
      watches[index] = {};
      auto const &p = def->props[index];
      if(!(p.type.flags() & QMetaType::PointerToQObject)) return;
      auto *target = *static_cast<QObject *const *>(values[index].constData());
      if(!target || target == this) return; // self-reference cleared in destructor
      watches[index] = QObject::connect(target, &QObject::destroyed, this, [this, index] {
        QObject *none{};
        write(index, &none);
      });
    }

    void call(int index, void **args)
    {
      auto const &m = def->methods[index];
      if(m.handler.empty())
      {
        QMetaObject::activate(this, m.owner, m.local, args);
        return;
      }
      auto const method = m.owner->method(m.owner->methodOffset() + m.local);
      auto const id = jqt::id_of(this);
      jqt::guard([&] {
        jqt::native_persistent_vector params;
        for(int i = 0; i < method.parameterCount(); ++i)
          params = params.push_back(jqt::to_jank(QVariant(method.parameterMetaType(i), args[i + 1])));
        auto dispatch = jank::runtime::__rt_ctx->find_var("cljn-qt.dynamic", "dispatch-slot!");
        if(!dispatch.is_some()) throw std::runtime_error("dynamic: dispatcher not loaded");
        auto result = dispatch->deref().call(jqt::make_box(m.ns.c_str()), jqt::make_box(m.handler.c_str()),
                                             jqt::make_box(id), jqt::make_box<jqt::persistent_vector>(params));
        // Qt passes null when the caller ignores the result.
        if(m.result.id() != QMetaType::Void && args[0])
        {
          auto const v = jqt_qobject::argument(result, m.result);
          copy_into(m.result, args[0], v.constData());
        }
      }, m.handler.c_str(), id);
    }

    void write(int index, void const *value)
    {
      auto const &p = def->props[index];
      QVariant next(p.type, value);
      if(values[index] == next) return;
      values[index] = next;
      watch(index);
      void *args[]{ nullptr, values[index].data() };
      QMetaObject::activate(this, p.owner, p.notify, args);
    }

  public:
    explicit instance(std::shared_ptr<definition const> d) : def(std::move(d))
    {
      for(auto const &p : def->props) values.push_back(p.initial);
      watches.resize(values.size());
    }
    ~instance() override
    {
      for(auto &c : watches) QObject::disconnect(c);
    }
    QMetaObject const *metaObject() const override { return def->meta; }
    void *qt_metacast(char const *name) override
    {
      for(auto const *m = def->meta; name && m != &QObject::staticMetaObject; m = m->superClass())
        if(!std::strcmp(name, m->className())) return this;
      return QObject::qt_metacast(name);
    }
    // Follows moc's chaining contract: handle local indexes, subtract our count.
    int qt_metacall(QMetaObject::Call c, int index, void **args) override
    {
      index = QObject::qt_metacall(c, index, args);
      if(index < 0) return index;
      auto const methods = static_cast<int>(def->methods.size());
      auto const props = static_cast<int>(def->props.size());
      switch(c)
      {
        case QMetaObject::InvokeMetaMethod:
          if(index < methods) call(index, args);
          return index - methods;
        case QMetaObject::RegisterMethodArgumentMetaType:
          return index - methods; // builtin types only; metadata already typed
        case QMetaObject::ReadProperty:
          if(index < props) copy_into(def->props[index].type, args[0], values[index].constData());
          return index - props;
        case QMetaObject::WriteProperty:
          if(index < props) write(index, args[0]);
          return index - props;
        case QMetaObject::ResetProperty:
          if(index < props) write(index, def->props[index].initial.constData());
          return index - props;
        case QMetaObject::RegisterPropertyMetaType:
        case QMetaObject::BindableProperty: // not bindable
          return index - props;
        default:
          return index;
      }
    }
  };

  inline QMetaObject const &super_of(char const *cls)
  {
    auto const &base = pending.at(cls)->base;
    return base ? *base->meta : QObject::staticMetaObject;
  }

  // Names must not shadow anything inherited: QObject or runtime base classes.
  inline void reserved(char const *cls, QByteArray const &name, bool property)
  {
    auto const &base = super_of(cls);
    if(property ? base.indexOfProperty(name.constData()) >= 0 : [&] {
         for(int i = 0; i < base.methodCount(); ++i)
           if(base.method(i).name() == name) return true;
         return false;
       }())
      throw std::runtime_error("dynamic: " + name.toStdString() + " conflicts with an inherited member");
  }

  inline QMetaMethodBuilder check(QMetaMethodBuilder m)
  {
    if(m.index() < 0) throw std::runtime_error("dynamic: invalid method");
    return m;
  }

  // super_name: native name of a finished runtime class, or "" for QObject.
  inline void begin(char const *name, char const *super_name)
  {
    if(building.count(name) || definitions.count(name) || jqt::custom_classes.count(name))
      throw std::runtime_error("dynamic: class " + std::string(name) + " already exists");
    auto d = std::make_shared<definition>();
    if(*super_name)
    {
      auto const it = definitions.find(super_name);
      if(it == definitions.end()) throw std::runtime_error("dynamic: unknown base class " + std::string(super_name));
      d->base = it->second;
      d->methods = it->second->methods;
      d->props = it->second->props;
      d->inherited_methods = d->methods.size();
      d->inherited_props = d->props.size();
    }
    auto b = std::make_unique<QMetaObjectBuilder>();
    b->setClassName(name);
    b->setSuperClass(d->base ? d->base->meta : &QObject::staticMetaObject);
    building.emplace(name, std::move(b));
    pending.emplace(name, std::move(d));
  }

  // Signals must precede other methods: Qt assumes signals are the first methods.
  inline int add_signal(char const *cls, char const *signature)
  {
    auto &d = *pending.at(cls);
    for(auto i = d.inherited_methods; i < d.methods.size(); ++i)
      if(!d.methods[i].handler.empty()) throw std::runtime_error("dynamic: signals must precede methods");
    auto const sig = QMetaObject::normalizedSignature(signature);
    reserved(cls, sig.left(sig.indexOf('(')), false);
    auto m = check(building.at(cls)->addSignal(sig));
    d.methods.push_back({ {}, {}, {}, nullptr, m.index() });
    return m.index();
  }

  inline void add_method(char const *cls, char const *signature, char const *result,
                         char const *ns, char const *handler, bool slot)
  {
    auto &b = *building.at(cls);
    auto const sig = QMetaObject::normalizedSignature(signature);
    reserved(cls, sig.left(sig.indexOf('(')), false);
    auto m = check(slot ? b.addSlot(sig) : b.addMethod(sig));
    m.setReturnType(result);
    m.setAccess(QMetaMethod::Public);
    auto const type = QMetaType::fromName(result);
    if(!type.isValid()) throw std::runtime_error("dynamic: unknown result type");
    pending.at(cls)->methods.push_back({ ns, handler, type, nullptr, m.index() });
  }

  // Replace an inherited slot/method handler (PySide-style override). The
  // signature must already exist in a runtime base; no metadata is added.
  inline void override_method(char const *cls, char const *signature, char const *ns, char const *handler)
  {
    auto &d = *pending.at(cls);
    auto const &base = super_of(cls);
    auto const index = base.indexOfMethod(QMetaObject::normalizedSignature(signature).constData())
      - QObject::staticMetaObject.methodCount();
    if(index < 0 || index >= static_cast<int>(d.inherited_methods) || d.methods[index].handler.empty())
      throw std::runtime_error("dynamic: no inherited slot or method " + std::string(signature));
    d.methods[index].ns = ns;
    d.methods[index].handler = handler;
  }

  inline void add_property(char const *cls, char const *name, char const *type_name,
                           int notify, QVariant initial)
  {
    reserved(cls, name, true);
    auto const type = QMetaType::fromName(type_name);
    if(!type.isValid() || (initial.metaType() != type && !initial.convert(type)))
      throw std::runtime_error("dynamic: invalid property default");
    auto p = building.at(cls)->addProperty(name, type_name, type, notify);
    p.setResettable(true);
    p.setStdCppSet(false);
    pending.at(cls)->props.push_back({ type, initial, notify, nullptr });
  }
  inline void prop_int(char const *c, char const *n, int s, long long v) { add_property(c, n, "int", s, QVariant(static_cast<int>(v))); }
  inline void prop_double(char const *c, char const *n, int s, double v) { add_property(c, n, "double", s, QVariant(v)); }
  inline void prop_bool(char const *c, char const *n, int s, bool v) { add_property(c, n, "bool", s, QVariant(v)); }
  inline void prop_string(char const *c, char const *n, int s, char const *v) { add_property(c, n, "QString", s, QVariant(jqt::qstr(v))); }
  inline void prop_value(char const *c, char const *n, char const *type_name, int s, jqt::object_ref v)
  {
    auto const type = QMetaType::fromName(type_name);
    if(!type.isValid()) throw std::runtime_error("dynamic: unknown property type");
    // typed_variant yields exactly `type`; for QVariant it wraps the value.
    add_property(c, n, type_name, s, jqt::typed_variant(v, type));
  }

  inline void finish(char const *name)
  {
    auto d = pending.at(name);
    d->meta = building.at(name)->toMetaObject();
    if(!d->meta) throw std::runtime_error("dynamic: meta-object construction failed");
    for(auto i = d->inherited_methods; i < d->methods.size(); ++i) d->methods[i].owner = d->meta;
    for(auto i = d->inherited_props; i < d->props.size(); ++i) d->props[i].owner = d->meta;
    building.erase(name);
    pending.erase(name);
    definitions.emplace(name, d);
    jqt::register_class(name, [d]() -> QObject * { return new instance(d); });
  }
  inline void abort(char const *name)
  {
    building.erase(name);
    pending.erase(name);
  }
  inline bool inherits(long long id, char const *cls) { return jqt::object(id)->inherits(cls); }
  inline bool exists(char const *name)
  {
    return building.count(name) || definitions.count(name) || jqt::custom_classes.count(name);
  }
}
