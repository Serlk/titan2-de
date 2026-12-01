#include "btaudio.h"
#include "phone/callaudio.h"
#include "phone/telephony.h"
#include <QSettings>
#include <QSignalSpy>
#include <QTest>

// Pure parts of the phone's sound: the call's routes from `pw-dump` without the system's
// CallAudio1 service (BT-CALLS-for-DE.md §3.5), the DE's route rules with it (§4.2), the
// ringtone's and the music's outputs, and the Bluetooth music codecs (BT-CODECS-for-DE.md)
namespace {
// the phone's card as on Titan 2 (wired headset "unknown": no plug detection yet), a headset
// connected with HFP, its output node in A2DP, the speaker node and the default output
const QByteArray kDump = R"json([
  {"id": 49, "type": "PipeWire:Interface:Device", "info": {"props": {"device.api": "alsa", "device.name": "alsa_card.platform-sound"},
   "params": {"Profile": [{"index": 9, "name": "HiFi (Mic, Speaker)", "description": "Play HiFi quality Music (Mic, Speaker)"}],
    "EnumProfile": [
    {"index": 3, "name": "Voice Call (Earpiece, Mic)", "description": "Voice Call (Earpiece, Mic)", "available": "unknown"},
    {"index": 4, "name": "Voice Call (Earpiece, Headset)", "description": "Voice Call (Earpiece, Headset)", "available": "unknown"},
    {"index": 5, "name": "Voice Call (Mic, Speaker)", "description": "Voice Call (Mic, Speaker)", "available": "unknown"},
    {"index": 6, "name": "Voice Call (Headset, Speaker)", "description": "Voice Call (Headset, Speaker)", "available": "unknown"},
    {"index": 7, "name": "Voice Call (Headphones, Headset)", "description": "Voice Call (Headphones, Headset)", "available": "unknown"},
    {"index": 9, "name": "HiFi (Mic, Speaker)", "description": "Play HiFi quality Music (Mic, Speaker)", "available": "unknown"}]}}},
  {"id": 50, "type": "PipeWire:Interface:Node", "info": {"props": {"media.class": "Audio/Sink", "device.id": 49,
   "node.name": "alsa_output.platform-sound.HiFi__Speaker__sink"}, "params": {"Props": [{"channelVolumes": [0.216], "mute": false}]}}},
  {"id": 51, "type": "PipeWire:Interface:Node", "info": {"props": {"media.class": "Audio/Source", "device.id": 49,
   "node.name": "alsa_input.platform-sound.HiFi__Mic__source"}, "params": {"Props": [{"mute": true}]}}},
  {"id": 70, "type": "PipeWire:Interface:Device", "info": {"props": {"device.api": "bluez5", "api.bluez5.address": "AA:BB:CC:00:11:22",
   "device.description": "Buds"}, "params": {"Profile": [{"index": 1, "name": "a2dp-sink"}], "EnumProfile": [
    {"index": 0, "name": "off", "description": "Off", "available": "yes"},
    {"index": 1, "name": "a2dp-sink", "description": "High Fidelity Playback (A2DP Sink, codec LDAC)", "available": "yes"},
    {"index": 2, "name": "a2dp-sink-aac", "description": "High Fidelity Playback (A2DP Sink, codec AAC)", "available": "yes"},
    {"index": 3, "name": "a2dp-sink-sbc", "description": "High Fidelity Playback (A2DP Sink, codec SBC)", "available": "yes"},
    {"index": 4, "name": "headset-head-unit", "description": "Headset Head Unit (HSP/HFP, codec mSBC)", "available": "yes"}]}}},
  {"id": 71, "type": "PipeWire:Interface:Node", "info": {"props": {"media.class": "Audio/Sink", "device.id": 70,
   "node.name": "bluez_output.AA_BB_CC_00_11_22.1", "api.bluez5.profile": "a2dp-sink", "api.bluez5.codec": "ldac"}}},
  {"id": 0, "type": "PipeWire:Interface:Metadata", "metadata": [
    {"subject": 0, "key": "default.audio.sink", "type": "Spa:String:JSON", "value": {"name": "bluez_output.AA_BB_CC_00_11_22.1"}}]}
])json";
QVariantMap route(const QVariantList &routes, const QString &id) {
  for (const auto &r : routes)
    if (r.toMap()["id"] == id) return r.toMap();
  return {};
}
QVariantList serviceRoutes(bool budsReady, bool carReady = false) {
  QVariantList out{QVariantList{"earpiece", "earpiece", "", true, "/"}, QVariantList{"speaker", "speaker", "", true, "/"},
                   QVariantList{"bt:AA_BB_CC_00_11_22", "bluetooth", "Buds", budsReady, "/org/bluez/hci0/dev_AA_BB_CC_00_11_22"}};
  if (carReady) out.append(QVariant(QVariantList{"bt:11_22_33_44_55_66", "bluetooth", "Car", true, "/org/bluez/hci0/dev_11_22_33_44_55_66"}));
  return out;
}
} // namespace

class PhoneTest : public QObject {
  Q_OBJECT
private Q_SLOTS:
  void initTestCase() {
    QStandardPaths::setTestModeEnabled(true);
    QSettings("FieldSignal", "Prototype").remove("phone");
  }
  // §3.5: the earpiece and the speaker; a wired headset only when the card says it is plugged
  // in; a hands-free device listed but grey — the system cannot take the voice to it yet
  void fallbackRoutes() {
    const auto routes = phone::CallAudio::fallbackRoutes(kDump);
    QCOMPARE(routes.size(), 3);
    QVERIFY(route(routes, "earpiece")["available"].toBool());
    QVERIFY(route(routes, "speaker")["available"].toBool());
    QVERIFY(route(routes, "wired").isEmpty());
    const auto buds = route(routes, "bt:AA_BB_CC_00_11_22");
    QCOMPARE(buds["name"].toString(), QString("Buds"));
    QVERIFY(!buds["available"].toBool());
    QCOMPARE(buds["reason"].toString(), QString("unsupported"));
    // the profiles: the earpiece one is not the one with a headset's microphone
    QCOMPARE(phone::CallAudio::fallbackProfile(kDump, "earpiece").index, 3);
    QCOMPARE(phone::CallAudio::fallbackProfile(kDump, "speaker").index, 5);
    // "unknown" is no headset: its profile is never set (CALL-AUDIO-wired-bug)
    QCOMPARE(phone::CallAudio::fallbackProfile(kDump, "wired").device, -1);
    QCOMPARE(phone::CallAudio::fallbackProfile(kDump, "bt:AA_BB_CC_00_11_22").device, -1);
    QVERIFY(phone::CallAudio::currentFallback(kDump).isEmpty());      // HiFi: not in a call
    auto plugged = kDump;
    plugged.replace(R"x("Voice Call (Headphones, Headset)", "available": "unknown")x", R"x("Voice Call (Headphones, Headset)", "available": "yes")x");
    QVERIFY(route(phone::CallAudio::fallbackRoutes(plugged), "wired")["available"].toBool());
    QCOMPARE(phone::CallAudio::fallbackProfile(plugged, "wired").index, 7);
    auto inCall = kDump;
    inCall.replace(R"x("Profile": [{"index": 9, "name": "HiFi (Mic, Speaker)", "description": "Play HiFi quality Music (Mic, Speaker)"}])x",
                   R"x("Profile": [{"index": 5, "name": "Voice Call (Mic, Speaker)", "description": "Voice Call (Mic, Speaker)"}])x");
    QCOMPARE(phone::CallAudio::currentFallback(inCall), QString("speaker"));
    QVERIFY(phone::CallAudio::fallbackRoutes("not json").isEmpty());
  }
  // the microphone and the volume are the built-in card's nodes, never the default ones; the
  // ringtone goes to the phone's speaker; music waits for its output to be back in A2DP
  void outputs() {
    const auto nodes = phone::CallAudio::voiceNodes(kDump);
    QCOMPARE(nodes.sink, 50);
    QCOMPARE(nodes.source, 51);
    QVERIFY(nodes.muted);
    QCOMPARE(nodes.volume, 60);       // cubic, as wpctl shows it: 0.216 → 60
    QCOMPARE(phone::CallAudio::builtinSink(kDump), QString("alsa_output.platform-sound.HiFi__Speaker__sink"));
    QCOMPARE(phone::CallAudio::defaultSink(kDump), QString("bluez_output.AA_BB_CC_00_11_22.1"));
    QVERIFY(phone::CallAudio::sinkPresent(kDump, "bluez_output.AA_BB_CC_00_11_22.1"));
    auto hfp = kDump;
    hfp.replace(R"("api.bluez5.profile": "a2dp-sink")", R"("api.bluez5.profile": "headset-head-unit")");
    QVERIFY(!phone::CallAudio::sinkPresent(hfp, "bluez_output.AA_BB_CC_00_11_22.1"));   // still in HFP
    QVERIFY(!phone::CallAudio::sinkPresent(kDump, "bluez_output.AA.1"));
  }
  // §4.2: the start — the device of the last call, else the latest; else a wired headset
  void startRoute() {
    using phone::CallAudio;
    QVariantList routes{QVariantMap{{"id", "earpiece"}, {"kind", "earpiece"}, {"available", true}},
                        QVariantMap{{"id", "speaker"}, {"kind", "speaker"}, {"available", true}}};
    QVERIFY(CallAudio::startRoute(routes, {}).isEmpty());                  // never the speaker
    routes << QVariantMap{{"id", "wired"}, {"kind", "wired"}, {"available", true}};
    QCOMPARE(CallAudio::startRoute(routes, {}), QString("wired"));
    routes << QVariantMap{{"id", "bt:A"}, {"kind", "bluetooth"}, {"available", true}}
           << QVariantMap{{"id", "bt:B"}, {"kind", "bluetooth"}, {"available", true}}
           << QVariantMap{{"id", "bt:C"}, {"kind", "bluetooth"}, {"available", false}};
    QCOMPARE(CallAudio::startRoute(routes, {}), QString("bt:B"));          // the latest
    QCOMPARE(CallAudio::startRoute(routes, "bt:A"), QString("bt:A"));      // the last call's
    QCOMPARE(CallAudio::startRoute(routes, "bt:C"), QString("bt:B"));      // not ready: the latest
  }
  // with the service: the rules mid-call (§4.2, §4.3)
  void serviceRules() {
    phone::CallAudio audio(nullptr, false);
    audio.serviceState({{"Routes", serviceRoutes(false)}, {"Route", ""}, {"RouteState", "idle"}});
    QVERIFY(audio.service());
    QCOMPARE(phone::CallAudio::serviceRoutes(serviceRoutes(false)).size(), 3);
    QCOMPARE(route(audio.routes(), "bt:AA_BB_CC_00_11_22")["reason"].toString(), QString("notConnected"));
    audio.begin(false);
    audio.serviceState({{"Route", "earpiece"}, {"RouteState", "active"}});
    QVERIFY(audio.atEar());
    // the headset gets ready at the ear, nothing chosen: it takes the voice, with a word
    audio.serviceState({{"Routes", serviceRoutes(true)}});
    QCOMPARE(audio.switching(), QString("bt:AA_BB_CC_00_11_22"));
    QCOMPARE(audio.notice()["kind"].toString(), QString("moved"));
    QCOMPARE(audio.notice()["name"].toString(), QString("Buds"));
    audio.serviceState({{"Route", "bt:AA_BB_CC_00_11_22"}, {"RouteState", "active"}, {"Codec", "msbc"}});
    QVERIFY(audio.switching().isEmpty());
    QVERIFY(!audio.atEar());          // the proximity sensor goes
    // the person picks the earpiece; a second device then is only offered
    audio.setRoute("earpiece", true);
    audio.serviceState({{"Route", "earpiece"}, {"RouteState", "active"}});
    audio.serviceState({{"Routes", serviceRoutes(true, true)}});
    QCOMPARE(audio.notice()["kind"].toString(), QString("offer"));
    QCOMPARE(audio.notice()["id"].toString(), QString("bt:11_22_33_44_55_66"));
    QVERIFY(audio.switching().isEmpty());
    // the voice in the headset, the headset goes: back at the ear, said
    audio.setRoute("bt:AA_BB_CC_00_11_22", true);
    audio.serviceState({{"Route", "bt:AA_BB_CC_00_11_22"}, {"RouteState", "active"}});
    audio.serviceState({{"Routes", serviceRoutes(false, true)}});
    QCOMPARE(audio.notice()["kind"].toString(), QString("lost"));
    QCOMPARE(audio.notice()["name"].toString(), QString("Buds"));
    // a failed switch says so; the speaker is never chosen for the person
    audio.setRoute("bt:11_22_33_44_55_66", true);
    audio.serviceState({{"Route", "earpiece"}, {"RouteState", "failed"}});
    QCOMPARE(audio.notice()["kind"].toString(), QString("failed"));
    QVERIFY(audio.route() != "speaker");
    audio.serviceState({{"Route", "bt:AA_BB_CC_00_11_22"}, {"RouteState", "active"}});
    audio.end();
    QCOMPARE(QSettings("FieldSignal", "Prototype").value("phone/lastHandsfree").toString(), QString("bt:AA_BB_CC_00_11_22"));
    QVERIFY(!audio.inCall());
  }
  // §3.5 without the service: Bluetooth cannot be chosen, said so
  void fallbackRefusesBluetooth() {
    phone::CallAudio audio(nullptr, false);
    audio.fallbackDump(kDump);
    audio.begin(false);
    QCOMPARE(audio.route(), QString("earpiece"));
    audio.setRoute("bt:AA_BB_CC_00_11_22", true);
    QCOMPARE(audio.route(), QString("earpiece"));
    QCOMPARE(audio.notice()["kind"].toString(), QString("unsupported"));
    // no plug detection ("unknown"): a wired headset is never chosen, not even by name
    audio.setRoute("wired", true);
    QCOMPARE(audio.route(), QString("earpiece"));
    audio.setRoute("speaker", true);
    QCOMPARE(audio.route(), QString("speaker"));
    QVERIFY(!audio.atEar());
  }
  // BT-CODECS-for-DE.md: the codecs from PipeWire alone, and with t2-bt-codec's details
  void codecs() {
    const auto devices = BtAudio::fromPipeWire(kDump);
    QCOMPARE(devices.size(), 1);
    const auto buds = devices["AA:BB:CC:00:11:22"].toMap();
    QCOMPARE(buds["name"].toString(), QString("Buds"));
    QCOMPARE(buds["codec"].toString(), QString("ldac"));
    QCOMPARE(buds["label"].toString(), QString("LDAC"));
    QVERIFY(buds["music"].toBool());
    QVERIFY(buds["calls"].toBool());
    const auto codecs = buds["codecs"].toList();
    QCOMPARE(codecs.size(), 3);
    QCOMPARE(codecs[0].toMap()["codec"].toString(), QString("ldac"));
    QVERIFY(codecs[0].toMap()["best"].toBool() && codecs[0].toMap()["active"].toBool());
    QCOMPARE(codecs[1].toMap()["codec"].toString(), QString("aac"));
    QCOMPARE(BtAudio::codecOf("a2dp-sink-aptx_hd", ""), QString("aptx_hd"));
    QCOMPARE(BtAudio::codecOf("a2dp-sink", "High Fidelity Playback (A2DP Sink, codec SBC-XQ)"), QString("sbc_xq"));
    QCOMPARE(BtAudio::label("sbc_xq"), QString("SBC-XQ"));
    const QByteArray tool = R"json([{"id": 70, "name": "Buds", "address": "AA:BB:CC:00:11:22", "profile": "a2dp-sink",
      "a2dp": true, "codec": "ldac", "codec_label": "LDAC", "rate": 48000, "bitrate": 990000, "bitrate_min": 330000,
      "class": "hires", "ldac_quality": "auto", "errors": 0,
      "profiles": [{"codec": "ldac", "label": "LDAC", "available": true, "best": true, "active": true},
                   {"codec": "aptx", "label": "aptX", "available": false, "best": false, "active": false},
                   {"codec": "sbc", "label": "SBC", "available": true, "best": false, "active": false}]}])json";
    const auto detailed = BtAudio::withDetails(devices, tool)["AA:BB:CC:00:11:22"].toMap();
    QCOMPARE(detailed["bitrate"].toInt(), 990);
    QCOMPARE(detailed["bitrateMin"].toInt(), 330);
    QCOMPARE(detailed["rate"].toInt(), 48000);
    QCOMPARE(detailed["klass"].toString(), QString("hires"));
    QCOMPARE(detailed["ldac"].toString(), QString("auto"));
    QCOMPARE(detailed["codecs"].toList().size(), 2);        // the unavailable one is not offered
    QVERIFY(detailed["calls"].toBool());                     // kept from PipeWire
    // in a call (HFP) there is no music codec to show
    const QByteArray inCall = R"json([{"address": "AA:BB:CC:00:11:22", "profile": "headset-head-unit", "a2dp": false,
      "codec": "msbc", "codec_label": "mSBC", "rate": 16000, "bitrate": null, "bitrate_min": null, "class": null, "profiles": []}])json";
    const auto calling = BtAudio::withDetails(devices, inCall)["AA:BB:CC:00:11:22"].toMap();
    QVERIFY(!calling["music"].toBool());
    QVERIFY(calling["codec"].toString().isEmpty());
    QCOMPARE(calling["codecs"].toList().size(), 3);          // the list stays (grey in the page)
  }
};

QTEST_GUILESS_MAIN(PhoneTest)
#include "phone_test.moc"
