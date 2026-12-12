#pragma once
#include <string>
#include <vector>
#include "kernel.hpp"
#include <array>
#include <limits>

namespace jqt_qobject
{
  // Only transient boxed arguments cross this boundary. Qt retains no ClojureNative refs.
  inline void dispatch(char const *ns, char const *name, QObject *self,
                       std::initializer_list<jqt::object_ref> args)
  {
    auto id = jqt::id_of(self);
    jqt::guard([&] {
      auto v = jank::runtime::__rt_ctx->find_var("cljn-qt.moc", "dispatch-slot!");
      if(!v.is_some()) throw std::runtime_error("defqobject: dispatch-slot! is not loaded");
      jqt::native_persistent_vector values;
      for(auto arg : args) values = values.push_back(arg);
      v->deref().call(jqt::make_box(ns), jqt::make_box(name), jqt::make_box(id),
                     jqt::make_box<jqt::persistent_vector>(values));
    }, name, id);
  }

  inline QVariant argument(jqt::object_ref value, QMetaType type)
  {
    return jqt::typed_variant(value, type);
  }

  // The full signature of o's only method named name, for keyword calls.
  // Throws when there is none, or when overloads make it ambiguous.
  inline std::string signature_of(long long id, char const *name)
  {
    auto const *mo = jqt::object(id)->metaObject();
    std::vector<std::string> found;
    for(int i = 0; i < mo->methodCount(); ++i)
    {
      auto const m = mo->method(i);
      if(m.name() == name) found.emplace_back(m.methodSignature().toStdString());
    }
    if(found.size() == 1) return found.front();
    if(found.empty())
      throw std::runtime_error("unknown method " + std::string(name) + " on " + mo->className());
    std::string all;
    for(auto const &f : found) all += (all.empty() ? "" : ", ") + f;
    throw std::runtime_error("method " + std::string(name) + " is overloaded (" + all
                             + "); pass the exact signature string");
  }

  // Public Qt API; direct call on the object's GUI thread. Supported
  // primitive results are converted back; void methods return nil.
  inline jqt::object_ref call(long long id, char const *signature, jqt::object_ref args,
                              bool signal_only, bool allow_result)
  {
    auto *o = jqt::object(id);
    auto const normalized = QMetaObject::normalizedSignature(signature);
    auto const index = o->metaObject()->indexOfMethod(normalized.constData());
    if(index < 0) throw std::runtime_error("defqobject: unknown method " + std::string(signature));
    auto const m = o->metaObject()->method(index);
    if(signal_only && m.methodType() != QMetaMethod::Signal)
      throw std::runtime_error("defqobject: emit! requires a signal");
    auto const result_type = m.returnMetaType();
    auto const has_result = result_type.id() != QMetaType::Void;
    if(has_result && !allow_result)
      throw std::runtime_error("defqobject: invoke! supports only void methods");
    auto const rt = result_type.id();
    if(has_result && rt != QMetaType::Int && rt != QMetaType::Double && rt != QMetaType::Bool
       && rt != QMetaType::QString && rt != QMetaType::QVariant && rt != QMetaType::QVariantList
       && rt != QMetaType::QVariantMap && !(result_type.flags() & QMetaType::PointerToQObject))
      throw std::runtime_error("defqobject: unsupported result type");
    auto const values = jank::runtime::try_object<jqt::persistent_vector>(args);
    auto const count = m.parameterCount();
    if(count > 10 || values->count() != static_cast<size_t>(count))
      throw std::runtime_error("defqobject: wrong argument count (maximum 10)");
    std::array<QVariant, 10> storage;
    std::array<QGenericArgument, 10> call;
    auto const types = m.parameterTypes();
    for(int i = 0; i < count; ++i)
    {
      storage[i] = argument(values->data[i], m.parameterMetaType(i));
      call[i] = QGenericArgument{types[i].constData(), storage[i].constData()};
    }
    QVariant result{ result_type };
    QGenericReturnArgument ret{};
    if(has_result) ret = QGenericReturnArgument{ result_type.name(), result.data() };
    if(!m.invoke(o, Qt::DirectConnection, ret,
                 call[0], call[1], call[2], call[3], call[4],
                 call[5], call[6], call[7], call[8], call[9]))
      throw std::runtime_error("defqobject: Qt method invocation failed");
    return has_result ? jqt::to_jank(result) : jank::runtime::jank_nil;
  }

  inline void invoke(long long id, char const *signature, jqt::object_ref args, bool signal_only)
  {
    call(id, signature, args, signal_only, false);
  }
}
