#pragma once
#include "qobject.hpp"
#include <QtCore/private/qmetaobjectbuilder_p.h>
#include <memory>

// Experimental Qt-private-API backend. No moc or per-class C++ generation.
namespace jqt_dynamic
{
  struct definition
  {
    QMetaObjectBuilder builder;
    QMetaObject *meta{};
    std::vector<std::pair<std::string, std::string>> handlers;
    int signals_count{};
    ~definition() { free(meta); }
  };
  inline std::unordered_map<std::string, std::shared_ptr<definition>> definitions;

  class instance final : public QObject
  {
    std::shared_ptr<definition> def;
  public:
    explicit instance(std::shared_ptr<definition> d) : def(std::move(d)) {}
    QMetaObject const *metaObject() const override { return def->meta; }
    void *qt_metacast(char const *name) override
    {
      if(!std::strcmp(name, def->meta->className())) return this;
      return QObject::qt_metacast(name);
    }
    int qt_metacall(QMetaObject::Call call, int index, void **args) override
    {
      index = QObject::qt_metacall(call, index, args);
      if(index < 0) return index;
      if(call == QMetaObject::InvokeMetaMethod)
      {
        auto count = static_cast<int>(def->handlers.size());
        if(index < count)
        {
          if(index < def->signals_count)
            QMetaObject::activate(this, def->meta, index, args);
          else
          {
            auto const &handler = def->handlers[index];
            auto method = def->meta->method(def->meta->methodOffset() + index);
            auto id = jqt::id_of(this);
            jqt::guard([&] {
              jqt::native_persistent_vector values;
              for(int i = 0; i < method.parameterCount(); ++i)
                values = values.push_back(jqt::to_jank(QVariant(method.parameterMetaType(i), args[i + 1])));
              auto dispatch = jank::runtime::__rt_ctx->find_var("jank-qt.dynamic", "dispatch-slot!");
              if(!dispatch.is_some()) throw std::runtime_error("dynamic: missing dispatcher");
              dispatch->deref().call(jqt::make_box(handler.first.c_str()),
                                    jqt::make_box(handler.second.c_str()), jqt::make_box(id),
                                    jqt::make_box<jqt::persistent_vector>(values));
            }, handler.second.c_str(), id);
          }
        }
        index -= count;
      }
      return index;
    }
  };

  inline void begin(char const *name)
  {
    if(definitions.count(name) || jqt::custom_classes.count(name))
      throw std::runtime_error("dynamic: class already exists; restart for shape changes");
    auto d = std::make_shared<definition>();
    d->builder.setClassName(name);
    d->builder.setSuperClass(&QObject::staticMetaObject);
    definitions.emplace(name, d);
  }
  inline void add(char const *name, char const *signature, char const *ns,
                  char const *handler, bool signal)
  {
    auto &d = *definitions.at(name);
    if(d.meta) throw std::runtime_error("dynamic: class already finalized");
    auto m = signal ? d.builder.addSignal(signature) : d.builder.addSlot(signature);
    m.setReturnType("void");
    m.setAccess(QMetaMethod::Public);
    d.handlers.emplace_back(ns, handler);
    if(signal) ++d.signals_count;
  }
  inline void finish(char const *name)
  {
    auto d = definitions.at(name);
    d->meta = d->builder.toMetaObject();
    if(!d->meta) throw std::runtime_error("dynamic: meta-object construction failed");
    jqt::register_class(name, [d]() -> QObject * { return new instance(d); });
  }
  inline void abort(char const *name) { definitions.erase(name); }
}
