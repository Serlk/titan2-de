#include "phone/telephony.h"
#include <QTest>

// Pure parts of the phone: the call's sound route from `pw-dump`
class PhoneTest : public QObject {
  Q_OBJECT
private Q_SLOTS:
  void voiceCallProfiles() {
    // the codec card of Titan 2 with ALSA UCM conflicting devices (titan-phone audio_route)
    const QByteArray dump = R"json([
      {"id": 30, "type": "PipeWire:Interface:Node", "info": {}},
      {"id": 51, "type": "PipeWire:Interface:Device", "info": {"params": {"EnumProfile": [
        {"index": 0, "name": "off", "description": "Off"},
        {"index": 1, "name": "HiFi (Earpiece, Mic)", "description": "HiFi (Earpiece, Mic)"},
        {"index": 5, "name": "Voice Call (Earpiece, Mic)", "description": "Voice Call (Earpiece, Mic)"},
        {"index": 6, "name": "Voice Call (Mic, Speaker)", "description": "Voice Call (Mic, Speaker)"}]}}}
    ])json";
    const auto loud = phone::Telephony::voiceRoute(dump, true);
    QCOMPARE(loud.device, 51);
    QCOMPARE(loud.index, 6);
    const auto ear = phone::Telephony::voiceRoute(dump, false);
    QCOMPARE(ear.index, 5);
    QCOMPARE(phone::Telephony::voiceRoute("[]", true).device, -1);       // no Voice Call profiles
    QCOMPARE(phone::Telephony::voiceRoute("not json", false).device, -1);
  }
};

QTEST_GUILESS_MAIN(PhoneTest)
#include "phone_test.moc"
