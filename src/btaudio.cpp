#include "btaudio.h"
#include "pwmonitor.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>

namespace {
QJsonObject props(const QJsonObject &o) { return o["info"].toObject()["props"].toObject(); }
QJsonObject params(const QJsonObject &o) { return o["info"].toObject()["params"].toObject(); }
const QMap<QString, QString> Labels{
    {"sbc", "SBC"}, {"sbc_xq", "SBC-XQ"}, {"aac", "AAC"}, {"aac_eld", "AAC-ELD"}, {"aptx", "aptX"},
    {"aptx_hd", "aptX HD"}, {"aptx_ll", "aptX LL"}, {"aptx_ll_duplex", "aptX LL"}, {"faststream", "FastStream"},
    {"faststream_duplex", "FastStream"}, {"ldac", "LDAC"}, {"lhdc_v5", "LHDC v5"}, {"opus_g", "Opus"},
    {"opus_05", "Opus 05"}, {"lc3", "LC3"}, {"lc3plus_hr", "LC3plus HR"}};
} // namespace

BtAudio::BtAudio(QObject *parent, bool live) : QObject(parent), m_live(live) {
  if (!live) return;
  m_tool = QStandardPaths::findExecutable("t2-bt-codec");
  m_detailed = !m_tool.isEmpty();
  m_pw = new PwMonitor(this);
  connect(m_pw, &PwMonitor::changed, this, &BtAudio::refresh);
}
BtAudio::~BtAudio() = default;

QString BtAudio::label(const QString &codec) { return Labels.value(codec, codec.toUpper()); }

// "a2dp-sink-aac" → aac; the best one ("a2dp-sink") says its codec in the description only:
// "High Fidelity Playback (A2DP Sink, codec LDAC)"
QString BtAudio::codecOf(const QString &profileName, const QString &description) {
  if (profileName.startsWith("a2dp-sink-")) return profileName.mid(10);
  static const QRegularExpression codec("codec ([A-Za-z0-9_ -]+)\\)");
  const auto m = codec.match(description);
  if (!m.hasMatch()) return {};
  auto name = m.captured(1).trimmed().toLower().replace(' ', '_').replace('-', '_');
  return name == "sbc_xq" || Labels.contains(name) ? name : name;
}

QVariantMap BtAudio::fromPipeWire(const QByteArray &pwDump) {
  const auto all = QJsonDocument::fromJson(pwDump).array();
  QVariantMap out;
  for (const auto &v : all) {
    const auto o = v.toObject();
    if (o["type"].toString() != "PipeWire:Interface:Device" || props(o)["device.api"].toString() != "bluez5") continue;
    const auto address = props(o)["api.bluez5.address"].toString().toUpper();
    if (address.isEmpty()) continue;
    const auto current = params(o)["Profile"].toArray().first().toObject();
    const auto currentName = current["name"].toString();
    QVariantList codecs;
    bool calls = false;
    QString codec;
    for (const auto &p : params(o)["EnumProfile"].toArray()) {
      const auto profile = p.toObject();
      const auto name = profile["name"].toString();
      if (name.startsWith("headset-head-unit")) calls = true;
      if (!name.startsWith("a2dp-sink") || profile["available"].toString() == "no") continue;
      const auto c = codecOf(name, profile["description"].toString());
      if (c.isEmpty()) continue;
      const bool active = profile["index"].toInt() == current["index"].toInt(-1);
      if (active) codec = c;
      codecs << QVariantMap{{"codec", c}, {"label", label(c)}, {"active", active}, {"best", name == "a2dp-sink"}};
    }
    // the output node says the codec that really plays
    for (const auto &n : all) {
      const auto node = n.toObject();
      const auto p = props(node);
      if (node["type"].toString() == "PipeWire:Interface:Node" && p["device.id"].toInt(-2) == o["id"].toInt() &&
          p["media.class"].toString() == "Audio/Sink" && !p["api.bluez5.codec"].toString().isEmpty() && currentName.startsWith("a2dp"))
        codec = p["api.bluez5.codec"].toString();
    }
    const auto name = props(o)["device.description"].toString();
    out[address] = QVariantMap{{"name", name.isEmpty() ? props(o)["device.alias"].toString() : name},
                               {"device", o["id"].toInt()},
                               {"profile", currentName},
                               {"music", currentName.startsWith("a2dp")},
                               {"calls", calls},
                               {"codec", currentName.startsWith("a2dp") ? codec : QString()},
                               {"label", currentName.startsWith("a2dp") && !codec.isEmpty() ? label(codec) : QString()},
                               {"rate", 0}, {"bitrate", 0}, {"bitrateMin", 0}, {"klass", QString()},
                               {"errors", -1}, {"ldac", QString()}, {"codecs", codecs}};
  }
  return out;
}

// t2-bt-codec --json: [{address, name, profile, a2dp, codec, codec_label, rate, bitrate (bit/s),
// bitrate_min, class, ldac_quality, errors, profiles: [{codec, label, available, best, active}]}]
QVariantMap BtAudio::withDetails(QVariantMap devices, const QByteArray &toolJson) {
  for (const auto &v : QJsonDocument::fromJson(toolJson).array()) {
    const auto d = v.toObject();
    const auto address = d["address"].toString().toUpper();
    if (address.isEmpty()) continue;
    auto row = devices.value(address).toMap();
    if (row.isEmpty()) row = {{"name", d["name"].toString()}, {"calls", false}, {"device", d["id"].toInt()}};
    const bool music = d["a2dp"].toBool();
    row["profile"] = d["profile"].toString();
    row["music"] = music;
    row["codec"] = music ? d["codec"].toString() : QString();
    row["label"] = music ? d["codec_label"].toString() : QString();
    row["rate"] = d["rate"].toInt();
    row["bitrate"] = d["bitrate"].isNull() ? 0 : qRound(d["bitrate"].toDouble() / 1000);
    row["bitrateMin"] = d["bitrate_min"].isNull() ? 0 : qRound(d["bitrate_min"].toDouble() / 1000);
    row["klass"] = d["class"].toString();
    row["errors"] = d["errors"].isNull() ? -1 : d["errors"].toInt();
    row["ldac"] = d["ldac_quality"].toString();
    QVariantList codecs;
    for (const auto &p : d["profiles"].toArray()) {
      const auto profile = p.toObject();
      if (!profile["available"].toBool(true)) continue;
      codecs << QVariantMap{{"codec", profile["codec"].toString()}, {"label", profile["label"].toString()},
                            {"active", profile["active"].toBool()}, {"best", profile["best"].toBool()}};
    }
    if (!codecs.isEmpty()) row["codecs"] = codecs;
    devices[address] = row;
  }
  return devices;
}

void BtAudio::watch(bool on) {
  if (!m_live) return;
  m_watchers = qMax(0, m_watchers + (on ? 1 : -1));
  m_pw->watch(on);
  if (on) refresh();
}
void BtAudio::refresh() {
  if (!m_live) return;
  if (m_reading) { m_readAgain = true; return; }
  m_reading = true;
  PwMonitor::dump(this, [this](const QByteArray &dump) {
    m_dump = dump;
    auto devices = fromPipeWire(dump);
    const auto done = [this](const QVariantMap &devices) {
      m_reading = false;
      if (devices != m_devices) {
        m_devices = devices;
        Q_EMIT changed();
      }
      if (std::exchange(m_readAgain, false)) refresh();
    };
    if (m_tool.isEmpty() || devices.isEmpty()) { done(devices); return; }
    auto *tool = new QProcess(this);
    connect(tool, &QProcess::finished, this, [tool, devices, done](int code) {
      tool->deleteLater();
      // 3: no PipeWire in this session — the codec line goes
      done(code == 0 ? withDetails(devices, tool->readAllStandardOutput()) : code == 3 ? QVariantMap() : devices);
    });
    tool->start(m_tool, {"--json"});
  });
}
void BtAudio::again(int ms) { QTimer::singleShot(ms, this, &BtAudio::refresh); }

void BtAudio::setCodec(const QString &address, const QString &codec) {
  const auto row = m_devices.value(address.toUpper()).toMap();
  if (!m_live || row.isEmpty() || !m_pending.isEmpty() || !row["music"].toBool()) return;   // in a call: waits
  static const QRegularExpression valid("^[a-z0-9_]{2,20}$");
  if (!valid.match(codec).hasMatch()) return;
  m_pending = address.toUpper();
  Q_EMIT changed();
  const auto finish = [this] {
    // the headset reopens its stream (1–3 s, a new output node): read what it really took
    again(1500);
    QTimer::singleShot(3500, this, [this] { m_pending.clear(); Q_EMIT changed(); refresh(); });
  };
  if (!m_tool.isEmpty()) {
    auto *tool = new QProcess(this);
    connect(tool, &QProcess::finished, this, [tool, finish] { tool->deleteLater(); finish(); });
    tool->start(m_tool, {"set", codec, "-d", address.toUpper()});
    return;
  }
  // PipeWire alone: the profile of that codec (the best one for "auto"), remembered (save)
  int index = -1;
  for (const auto &v : QJsonDocument::fromJson(m_dump).array()) {
    const auto o = v.toObject();
    if (o["id"].toInt() != row["device"].toInt()) continue;
    for (const auto &p : params(o)["EnumProfile"].toArray()) {
      const auto name = p.toObject()["name"].toString();
      if (!name.startsWith("a2dp-sink")) continue;
      if ((codec == "auto" && name == "a2dp-sink") || codecOf(name, p.toObject()["description"].toString()) == codec) {
        index = p.toObject()["index"].toInt();
        break;
      }
    }
  }
  if (index >= 0)
    QProcess::startDetached("pw-cli", {"s", QString::number(row["device"].toInt()), "Profile", QString("{ index: %1, save: true }").arg(index)});
  finish();
}
void BtAudio::setLdac(const QString &address, const QString &quality) {
  const auto row = m_devices.value(address.toUpper()).toMap();
  if (!m_live || m_tool.isEmpty() || row["codec"] != "ldac" || !QStringList{"auto", "hq", "sq", "mq"}.contains(quality)) return;
  auto *tool = new QProcess(this);
  connect(tool, &QProcess::finished, this, [this, tool] { tool->deleteLater(); refresh(); });
  tool->start(m_tool, {"ldac", quality, "--save", "-d", address.toUpper()});
}
