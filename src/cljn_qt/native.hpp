#pragma once
#include "kernel.hpp"

// Checked handle -> typed pointer accessors for ClojureNative's cpp/ interop.
// ClojureNative cannot spell qobject_cast<T *> (no template arguments, cpp/cast
// rejects downcasts), so each class gets a plain function jqt::as::T(id).
// Public Qt headers only.
#define JQT_AS(T)                                                            \
  namespace jqt::as                                                          \
  {                                                                          \
    inline ::T *T(long long id)                                              \
    {                                                                        \
      auto *o{ qobject_cast<::T *>(::jqt::object(id)) };                     \
      if(!o) throw std::runtime_error{ "cljn-qt: object is not a " #T };     \
      return o;                                                              \
    }                                                                        \
  }

JQT_AS(QObject)
#define JQT_AS_BUILTIN(T) JQT_AS(T)
JQT_CLASSES(JQT_AS_BUILTIN)
#undef JQT_AS_BUILTIN
