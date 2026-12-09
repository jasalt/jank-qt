#pragma once
#include "kernel.hpp"
#include <array>
#include <limits>

namespace jqt_qobject
{
  // Only transient boxed arguments cross this boundary. Qt retains no jank refs.
  inline void dispatch(char const *ns, char const *name, QObject *self,
                       std::initializer_list<jqt::object_ref> args)
  {
    auto id = jqt::id_of(self);
    jqt::guard([&] {
      auto v = jank::runtime::__rt_ctx->find_var("jank-qt.moc", "dispatch-slot!");
      if(!v.is_some()) throw std::runtime_error("defqobject: dispatch-slot! is not loaded");
      jqt::native_persistent_vector values;
      for(auto arg : args) values = values.push_back(arg);
      v->deref().call(jqt::make_box(ns), jqt::make_box(name), jqt::make_box(id),
                     jqt::make_box<jqt::persistent_vector>(values));
    }, name, id);
  }

  inline QVariant argument(jqt::object_ref value, QMetaType type)
  {
    using namespace jank::runtime;
    switch(type.id())
    {
      case QMetaType::Bool:
        if(is_boolean(value)) return QVariant{truthy(value)};
        break;
      case QMetaType::Int:
        if(is_integer(value))
        {
          auto n = to_int(value);
          if(n >= std::numeric_limits<int>::min() && n <= std::numeric_limits<int>::max())
            return QVariant{static_cast<int>(n)};
        }
        break;
      case QMetaType::Double:
        if(is_number(value)) return QVariant{value.to_real()};
        break;
      case QMetaType::QString:
        if(value.get_type() == object_type::persistent_string)
          return QVariant{jqt::qstr(to_string(value).c_str())};
        break;
    }
    throw std::runtime_error("defqobject: invalid argument for " + std::string(type.name()));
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
    if(has_result && result_type.id() != QMetaType::Int && result_type.id() != QMetaType::Double
       && result_type.id() != QMetaType::Bool && result_type.id() != QMetaType::QString)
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
