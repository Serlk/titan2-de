#pragma once
#include <QObject>
#include <QVariantMap>
#include <functional>
#include <memory>

// Bluetooth through BluezQt (KDE Frameworks' BlueZ library, the one Plasma Mobile uses): the
// adapters and devices for Settings and the panel, the actions on them, and the pairing agent.
//
// The agent answers only what the person can see: a pairing this shell started (its prompt:
// a PIN, a passkey, a code to confirm), and a device this phone is already paired with asking
// to connect a profile by itself (a notification: once, always — Trusted —, or no). Anything
// else is refused.
//
// Built without BluezQt (KF6BluezQt not found), Bluetooth is "unavailable" and nothing here
// touches the bus.
class Bluetooth : public QObject {
  Q_OBJECT
public:
  explicit Bluetooth(QObject *parent = nullptr);
  ~Bluetooth() override;
  static bool supported();
  // {available, adapters: [{path, name, powered, discovering, discoverable}],
  //  devices: [{path, name, address, paired, connected, trusted, adapter, icon, battery}], status}
  QVariantMap data() const;
  // our own pairing's question: {kind: pin|passkey|confirm|authorize|display, device, value}; {} none
  QVariantMap prompt() const;
  // a paired device asking to connect: {device, uuid, name, kind}; {} none
  QVariantMap service() const;
  // the phone's own session: the default agent (registered again whenever bluetoothd restarts)
  void becomeDefaultAgent();
  bool defaultAgent() const;
  using Done = std::function<void(bool ok, const QString &error)>;
  // bluetoothPower / bluetoothVisible / bluetoothScan (an adapter's path), bluetoothPair /
  // bluetoothConnect / bluetoothDisconnect / bluetoothForget / bluetoothTrust (a device's)
  void perform(const QString &action, const QString &id, bool enabled, Done done);
  void answer(bool accept, const QString &value = {});
  void answerService(bool allow, bool always = false);
  // how long a search runs (30 s; shorter in tests)
  void setDiscoveryTime(int ms);
Q_SIGNALS:
  void changed();
  void serviceRequested();
private:
  struct Private;
  std::unique_ptr<Private> d;
};
