#pragma once
#include <QObject>
#include <QVariantMap>

class PwMonitor;

// The Bluetooth music codec of each connected headset (BT-CODECS-for-DE.md): which one plays
// (with its sample rate, bit rate and class: standard / hd / hires), which ones the headset
// offers, and the choice — "auto" or one codec, which WirePlumber remembers per headset.
//
// The codecs are PipeWire's own: the card's A2DP profiles (a2dp-sink is the best one,
// a2dp-sink-<codec> the others), chosen as Plasma's or pavucontrol's audio settings do, so a
// choice made here holds in another desktop too. The system's t2-bt-codec, when it is there,
// adds what PipeWire does not tell: the negotiated rate and bit rate, the class, LDAC's quality,
// and the system's own "auto" (SBC-XQ when a headset has nothing better than SBC).
//
// Events, no polling: read when the page opens, after a choice, and while someone watches on
// PipeWire's changes (a profile, a node). A device in a call or recording through its
// microphone (HFP) shows that instead of a codec; its choice waits.
//
// devices: address → {name, codec, label, rate, bitrate, bitrateMin (kbit/s), klass, profile,
//   music (A2DP now), calls (HFP connected), errors, ldac (auto|hq|sq|mq), codecs: [{codec,
//   label, active, best}]}
class BtAudio : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::BtAudio")
  Q_PROPERTY(QVariantMap devices READ devices NOTIFY changed)
  Q_PROPERTY(bool detailed READ detailed NOTIFY changed)      // t2-bt-codec is there
  Q_PROPERTY(QString pending READ pending NOTIFY changed)     // the address being switched
public:
  explicit BtAudio(QObject *parent = nullptr, bool live = true);
  ~BtAudio() override;
  QVariantMap devices() const { return m_devices; }
  bool detailed() const { return m_detailed; }
  QString pending() const { return m_pending; }
  Q_INVOKABLE void watch(bool on);
  Q_INVOKABLE void refresh();
  Q_INVOKABLE void setCodec(const QString &address, const QString &codec);   // "auto" or a codec
  Q_INVOKABLE void setLdac(const QString &address, const QString &quality);  // auto|hq|sq|mq

  // pure, for tests
  static QVariantMap fromPipeWire(const QByteArray &pwDump);
  static QVariantMap withDetails(QVariantMap devices, const QByteArray &toolJson);
  static QString codecOf(const QString &profileName, const QString &description);
  static QString label(const QString &codec);
Q_SIGNALS:
  void changed();
private:
  void again(int ms);
  bool m_live, m_detailed = false;
  QVariantMap m_devices;
  QByteArray m_dump;
  QString m_pending, m_tool;
  PwMonitor *m_pw = nullptr;
  int m_watchers = 0;
  bool m_reading = false, m_readAgain = false;
};
