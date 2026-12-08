#pragma once
#include <QObject>
#include <QDBusMessage>

// Only this optional demo bridge needs moc; the widget kernel remains moc-free.
class JqtBusReceiver final : public QObject
{
  Q_OBJECT
public slots:
  void receive(QDBusMessage const &message);
};
