#pragma once
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>
#include <QDBusConnection>

// The satellite receiver through the device's GNSS service (Titan 2: org.titan2.Gnss1 on the
// system bus, t2-gnss): its state, the satellites, the A-GPS files, the time, and the three
// methods (A-GPS now, A-GPS over mobile data, a hot/warm/cold start).
//
// Reading never switches the receiver on (only a program asking for the position does, through
// GeoClue and t2-gnssd's socket). Properties come once (GetAll: the service starts on that call
// and stays) and then by PropertiesChanged, at most once a second — no timers here. The service
// restarting (an update): GetAll again. Without the service (other devices): available false.
//
// FIELD_SIGNAL_GNSS_BUS=session: the session bus (tests).
class Gnss : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Gnss")
  Q_PROPERTY(bool available READ available NOTIFY changed)
  Q_PROPERTY(QVariantMap state READ state NOTIFY changed)
  Q_PROPERTY(bool busy READ busy NOTIFY changed)
  Q_PROPERTY(QString message READ message NOTIFY changed)
public:
  explicit Gnss(QObject *parent = nullptr);
  bool available() const { return m_available; }
  // the properties, with named fields: ReceiverState, Clients [{pid, user, name}], LastFix
  // {latitude, longitude, altitude, accuracy, time}, Constellations [{name, inView, withSignal,
  // used}], Satellites [{system, number, cn0, elevation, azimuth, used}], AgpsFiles [{name, valid,
  // from, until, fetched, url}], AgpsLastFetch {time, result, text}, LastTimeInjection {time,
  // uncertainty, synced}; the rest as they are
  QVariantMap state() const { return m_state; }
  bool busy() const { return m_busy; }
  QString message() const { return m_message; }
  // the receiver is on (searching or with a fix), and who listens (geoclue — a broker — left out)
  bool receiverOn() const;
  QStringList listeners() const;
  Q_INVOKABLE void refreshAgps();
  Q_INVOKABLE void setAgpsOverMobile(bool allow);
  // "hot", "warm" or "cold" (cold: the first fix takes minutes afterwards)
  Q_INVOKABLE void deleteAidingData(const QString &what);
  Q_INVOKABLE void clearMessage();
  // a D-Bus value (QDBusArgument: structures, arrays) as plain lists and values
  static QVariant plain(const QVariant &value);
  // one property, its structures given field names
  static QVariant named(const QString &property, const QVariant &plainValue);
Q_SIGNALS:
  void changed();
private Q_SLOTS:
  void propertiesChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);
private:
  void load();
  void call(const QString &method, const QVariantList &args);
  QDBusConnection m_bus;
  QVariantMap m_state;
  bool m_available = false, m_busy = false;
  QString m_message;
  QTimer m_again;      // the service gone: asked again a moment later (it restarts by activation)
};
