#pragma once
#include "kernel.hpp"
#include <QDBusConnection>
#include <QDBusError>
#include <QDateTime>
// Included after the moc/raw receiver declaration in dbus_monitor.jank.

inline void JqtBusReceiver::receive(QDBusMessage const &message)
{
  jqt::guard([&] {
    jqt::native_persistent_vector args;
    for(auto const &arg : message.arguments()) args = args.push_back(jqt::to_jank(arg));
    auto callback{ jank::runtime::__rt_ctx->find_var("cljn-qt.dbus-monitor", "receive!") };
    if(!callback.is_some()) throw std::runtime_error("D-Bus monitor callback is not loaded");
    callback->deref().call(jqt::make_box<jqt::persistent_vector>(jqt::native_persistent_vector{
      jqt::str(QDateTime::currentDateTime().toString(Qt::ISODateWithMs)),
      jqt::str(message.service()), jqt::str(message.path()),
      jqt::str(message.interface()), jqt::str(message.member()),
      jqt::make_box<jqt::persistent_vector>(args)
    }));
  }, "D-Bus signal");
}

namespace jqt_bus
{
  inline JqtBusReceiver *receiver{};
  inline QStringList interfaces;
  inline void stop()
  {
    if(!receiver) return;
    for(auto const &interface : interfaces)
      QDBusConnection::sessionBus().disconnect({}, {}, interface, {}, receiver,
                                              SLOT(receive(QDBusMessage)));
    interfaces.clear();
    receiver->deleteLater();
    receiver = nullptr;
  }
  inline void start(char const *names)
  {
    auto requested{ QString::fromUtf8(names).split(' ', Qt::SkipEmptyParts) };
    requested.removeDuplicates();
    if(requested.isEmpty()) throw std::runtime_error("Specify at least one D-Bus interface");
    if(receiver && interfaces == requested) return;
    stop();
    auto bus{ QDBusConnection::sessionBus() };
    if(!bus.isConnected()) throw std::runtime_error("D-Bus session connection failed: " + bus.lastError().message().toStdString());
    auto *r{ new JqtBusReceiver };
    for(auto const &interface : requested)
      if(!bus.connect({}, {}, interface, {}, r, SLOT(receive(QDBusMessage))))
      {
        delete r;
        throw std::runtime_error("D-Bus subscription failed for " + interface.toStdString()
                                 + ": " + bus.lastError().message().toStdString());
      }
    receiver = r;
    interfaces = requested;
  }
  inline bool ping()
  {
    auto message{ QDBusMessage::createSignal("/org/cljnqt/Demo", "org.cljnqt.Demo", "Ping") };
    message << QString("Hello from cljn-qt");
    return QDBusConnection::sessionBus().send(message);
  }
}
