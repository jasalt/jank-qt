#pragma once
#include "native.hpp"
#include <map>
#include <memory>
#include <type_traits>

/* Compile-time-checked signal connections (plan phase 2).
 *
 * JQT_SIGNAL(T, signal) takes &T::signal in C++, so the compiler checks that
 * the signal exists, deduces its parameters, and converts each argument with
 * jank::runtime::convert<T> (convert.hpp). It registers a connector under
 * "T/signal", which cljn-qt.native/connect! looks up at runtime; ClojureNative cannot
 * declare and call C++ in one macro expansion (see docs/clojurenative-gotchas.md).
 *
 * Private signals (QTimer::timeout, QObject::objectNameChanged) carry a
 * trailing QPrivateSignal tag that can't be named outside the class. The
 * handler's arity drops it. Public headers only. */
namespace jqt::typed
{
  template <typename T>
  void take(T);
  template <typename T>
  concept brace_init = requires { take<T>({}); };
  // QPrivateSignal is an empty struct with an explicit default constructor.
  template <typename T>
  constexpr bool private_tag_v = std::is_empty_v<T> && !brace_init<T>;

  template <typename... A>
  struct public_args
  {
    using type = QtPrivate::List<A...>;
  };
  template <typename X>
  struct public_args<X>
  {
    using type = std::conditional_t<private_tag_v<std::decay_t<X>>, QtPrivate::List<>, QtPrivate::List<X>>;
  };
  template <typename X, typename Y, typename... R>
  struct public_args<X, Y, R...>
  {
    template <typename L>
    struct prepend;
    template <typename... L>
    struct prepend<QtPrivate::List<L...>>
    {
      using type = QtPrivate::List<X, L...>;
    };
    using type = typename prepend<typename public_args<Y, R...>::type>::type;
  };
  template <typename L>
  struct args_of;
  template <typename... A>
  struct args_of<QtPrivate::List<A...>>
  {
    using type = typename public_args<A...>::type;
  };

  // Calls cljn-qt.native/dispatch! with the connection key and converted
  // arguments. Holds only integers: the handler stays in a ClojureNative atom.
  template <typename L>
  struct handler;
  template <typename... A>
  struct handler<QtPrivate::List<A...>>
  {
    long long id;
    long long key;
    char const *name;
    void operator()(std::decay_t<A> const &...a) const
    {
      jqt::guard([&] {
        auto const v{ jank::runtime::__rt_ctx->find_var("cljn-qt.native", "dispatch!") };
        if(!v.is_some()) throw std::runtime_error{ "cljn-qt: cljn-qt.native is not loaded" };
        jqt::native_persistent_vector values;
        (void)std::initializer_list<int>{
          (values = values.push_back(jank::runtime::convert<std::decay_t<A>>::into_object(a)), 0)...
        };
        v->deref().call(jqt::make_box(id), jqt::make_box(key),
                        jqt::make_box<jqt::persistent_vector>(values));
      }, name, id);
    }
  };

  using connector = QMetaObject::Connection (*)(long long id, long long key);
  struct entry
  {
    connector connect;
    int arity;
  };
  inline std::map<std::string, entry> &registry()
  {
    static std::map<std::string, entry> r;
    return r;
  }
  inline std::map<long long, QMetaObject::Connection> &connections()
  {
    static std::map<long long, QMetaObject::Connection> c;
    return c;
  }

  template <typename T, typename S>
  QMetaObject::Connection connect(long long id, long long key, S sig, char const *name)
  {
    using args = typename args_of<typename QtPrivate::FunctionPointer<S>::Arguments>::type;
    auto *o{ qobject_cast<T *>(jqt::object(id)) };
    if(!o) throw std::runtime_error{ std::string{ "cljn-qt: object is not a " } + T::staticMetaObject.className() };
    return QObject::connect(o, sig, o, handler<args>{ id, key, name });
  }

  template <typename L>
  struct count;
  template <typename... A>
  struct count<QtPrivate::List<A...>>
  {
    static constexpr int value = sizeof...(A);
  };
  template <typename S>
  constexpr int arity()
  {
    return count<typename args_of<typename QtPrivate::FunctionPointer<S>::Arguments>::type>::value;
  }

  inline bool register_signal(char const *name, connector c, int arity)
  {
    registry()[name] = { c, arity };
    return true;
  }

  // -1 when name isn't declared.
  inline int signal_arity(char const *name)
  {
    auto const it{ registry().find(name) };
    return it == registry().end() ? -1 : it->second.arity;
  }

  inline void connect_named(char const *name, long long id, long long key)
  {
    auto const it{ registry().find(name) };
    if(it == registry().end()) throw std::runtime_error{ std::string{ "cljn-qt: undeclared typed signal " } + name };
    auto c{ it->second.connect(id, key) };
    if(!c) throw std::runtime_error{ std::string{ "cljn-qt: could not connect " } + name };
    connections()[key] = c;
  }

  inline void disconnect(long long key)
  {
    auto const it{ connections().find(key) };
    if(it == connections().end()) return;
    QObject::disconnect(it->second);
    connections().erase(it);
  }
}

// Register a connector for &T::NAME (or PTR) under KEY. ID must be unique per
// process: registrations are inline variables, and AOT links modules together.
// cljn-qt.native/defsignal generates all of these.
#define JQT_SIGNAL_REGISTER(ID, T, NAME, KEY, PTR)                         \
  namespace jqt::typed::declared                                           \
  {                                                                        \
    inline bool const ID = ::jqt::typed::register_signal(                  \
      KEY,                                                                 \
      +[](long long id, long long key) {                                   \
        return ::jqt::typed::connect<::T>(id, key, PTR, #NAME);            \
      },                                                                   \
      ::jqt::typed::arity<decltype(PTR)>());                               \
  }
#define JQT_SIGNAL(T, NAME) JQT_SIGNAL_REGISTER(T##__##NAME, T, NAME, #T "/" #NAME, &::T::NAME)
