#include "phone/telephony.h"
#include "tomlfile.h"
#include <QDBusConnectionInterface>
#include <QFileInfo>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
using namespace phone;

// The ModemManager contract against the fake modem (tests/fixtures/mmstub) on a private session
// bus (dbus-run-session, TITAN_MM_BUS=session). The stub is the Titan 2 dual-modem layout of
// modemmanager-frontend.md: SIM 1 = Device "mtk-ccci" (t2), SIM 2 = "mtk-ccci-sim2" (only the
// code 25002), each its own modem with its own signal, calls and SMS.
class ValueService : public QObject {
  Q_OBJECT
  Q_CLASSINFO("D-Bus Interface", "org.titan.TestValues")
public Q_SLOTS:
  QVariantMap Values() {
    return {
        {"Profiles", QVariant::fromValue(QList<QVariantMap>{{{"Profile", "balanced"}}, {{"Profile", "power-saver"}}})},
        {"Names", QStringList{"a", "b"}},
        {"Data", QByteArray("bytes")}};
  }
};
struct Phone {
  QTemporaryDir dir;
  History history{dir.path() + "/data"};
  Contacts contacts{dir.path() + "/contacts"};
  Notifications notices;
  Modems modems;
  Telephony telephony{&modems, &history, &contacts, &notices, [](const QString &key) { return key; }, true};
  Line *sim(int slot) { return modems.lineFor(slot); }
  bool ready() { return sim(1)->registered() && sim(2)->registered() && !sim(1)->iccid().isEmpty(); }
};
class ModemTest : public QObject {
  Q_OBJECT
  QProcess stub;
  QTemporaryDir config;
  void startStub(const QMap<QString, QString> &extra = {}) {
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("PYTHONPATH", QString(MMSTUB_DIR));
    env.insert("TITAN_STUB_STATE_SIGNAL_ONLY", "1");
    env.insert("TITAN_STUB_MULTIPART", "1");
    for (auto i = extra.cbegin(); i != extra.cend(); ++i)
      env.insert(i.key(), i.value());
    stub.setProcessEnvironment(env);
    stub.start("python3", {"-m", "titan_phone.mmstub"});
    QVERIFY(stub.waitForStarted());
    QTRY_VERIFY_WITH_TIMEOUT(
        QDBusConnection::sessionBus().interface()->isServiceRegistered("org.freedesktop.ModemManager1"), 5000);
  }
  void stopStub() {
    stub.terminate();
    QVERIFY(stub.waitForFinished(3000));
    QTRY_VERIFY_WITH_TIMEOUT(
        !QDBusConnection::sessionBus().interface()->isServiceRegistered("org.freedesktop.ModemManager1"), 3000);
  }
  QVariantList control(const QString &method, const QVariantList &args = {}) {
    auto request = QDBusMessage::createMethodCall("org.freedesktop.ModemManager1", "/org/titan/ModemStub",
                                                  "org.titan.ModemStub", method);
    request.setArguments(args);
    auto reply = QDBusConnection::sessionBus().call(request, QDBus::Block, 3000);
    if (reply.type() == QDBusMessage::ErrorMessage) qWarning() << method << reply.errorMessage();
    return reply.arguments();
  }
  // calls left on the stub for a SIM (DeleteCall removes them)
  int stubCalls(int slot) {
    const auto reply = control("Calls");
    if (reply.isEmpty()) return -1;
    int n = 0;
    const auto arg = reply[0].value<QDBusArgument>();
    arg.beginArray();
    while (!arg.atEnd()) {
      uint s;
      QString number;
      int state, reason;
      arg.beginStructure();
      arg >> s >> number >> state >> reason;
      arg.endStructure();
      n += int(s) == slot;
    }
    arg.endArray();
    return n;
  }
  void hangupAll(Phone &p) {
    control("RemoteHangup");
    QTRY_VERIFY_WITH_TIMEOUT(!p.modems.busy(), 3000);
  }
private Q_SLOTS:
  void initTestCase() {
    QVERIFY(qEnvironmentVariable("TITAN_MM_BUS") == "session");
    QVERIFY(!qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS").isEmpty());
    // the SIM names, ICCIDs and preferences of a test never reach the user's ~/.config
    qputenv("XDG_CONFIG_HOME", config.filePath("config").toUtf8());
    qputenv("XDG_RUNTIME_DIR", config.path().toUtf8());
    tomlfile::write(config.filePath("config/titan/notifications.toml"), "ringer", "\"silent\"");
    startStub();
  }
  void cleanupTestCase() {
    stub.terminate();
    stub.waitForFinished(3000);
  }
  void nestedDbusArraysDecodeWithoutPolling() {
    qDBusRegisterMetaType<QList<QVariantMap>>();
    ValueService service;
    auto bus = QDBusConnection::sessionBus();
    QVERIFY(bus.registerService("org.titan.TestValues"));
    QVERIFY(bus.registerObject("/org/titan/TestValues", &service, QDBusConnection::ExportAllSlots));
    bool completed = false;
    QVariantMap properties;
    dbusCall(this, bus, "org.titan.TestValues", "/org/titan/TestValues", "org.titan.TestValues", "Values", {},
             [&](bool ok, const auto &args, const auto &) {
               if (ok && !args.isEmpty()) properties = unpackProperties(args[0]);
               completed = true;
             });
    QTRY_VERIFY_WITH_TIMEOUT(completed, 2000);
    QCOMPARE(properties["Profiles"].toList().size(), 2);
    QCOMPARE(properties["Profiles"].toList()[1].toMap()["Profile"].toString(), QString("power-saver"));
    QCOMPARE(properties["Data"].toByteArray(), QByteArray("bytes"));
    QCOMPARE(properties["Names"].toStringList(), QStringList({"a", "b"}));
    bus.unregisterObject("/org/titan/TestValues");
    bus.unregisterService("org.titan.TestValues");
  }
  // §2.1, §2.2, §6.1: two lines by Device, operator by code, independent signals and radios
  void twoModemsTwoLines() {
    Phone p;
    QTRY_VERIFY_WITH_TIMEOUT(p.ready(), 5000);
    QVERIFY(p.modems.dual());
    QCOMPARE(p.sim(1)->device(), QString("mtk-ccci"));
    QCOMPARE(p.sim(2)->device(), QString("mtk-ccci-sim2"));
    QCOMPARE(p.sim(1)->operatorName(), QString("t2"));
    QCOMPARE(p.sim(2)->operatorName(), QString("МегаФон"));   // the plugin says only "25002"
    QCOMPARE(p.sim(2)->title(), QString("SIM 2 · МегаФон"));
    QCOMPARE(p.sim(1)->technology(), QString("4G"));
    QCOMPARE(p.sim(1)->signal(), 72);
    QCOMPARE(p.sim(2)->signal(), 52);
    QVERIFY(p.sim(1)->data());
    QVERIFY(!p.sim(2)->data());
    control("SetSignalOn", {uint(2), uint(10)});
    QTRY_COMPARE_WITH_TIMEOUT(p.sim(2)->signal(), 10, 2000);
    QCOMPARE(p.sim(2)->bars(), 1);
    QCOMPARE(p.sim(1)->signal(), 72);
    // SIM 2 off: only its indicator goes grey, SIM 1 stays on the network
    p.sim(2)->setPowered(false);
    QTRY_COMPARE_WITH_TIMEOUT(p.sim(2)->indicator(), QString("off"), 2000);
    QVERIFY(!p.sim(2)->signalRecent());
    QCOMPARE(p.sim(1)->indicator(), QString("registered"));
    p.sim(2)->setPowered(true);
    QTRY_COMPARE_WITH_TIMEOUT(p.sim(2)->indicator(), QString("registered"), 3000);
    // a user's name for the card wins over the operator
    p.sim(2)->rename("Работа");
    QCOMPARE(p.sim(2)->title(), QString("SIM 2 · Работа"));
    p.sim(2)->rename("");
  }
  // §4.1, §4.2: the SIM of a call — chosen, asked, remembered; incoming labelled by its SIM
  void callsOnEachSim() {
    Phone p;
    QTRY_VERIFY_WITH_TIMEOUT(p.ready(), 5000);
    QSignalSpy ask(&p.telephony, &Telephony::chooseSim);
    QVERIFY(!p.telephony.call("+70000000010"));   // both registered, "ask", no history
    QCOMPARE(ask.count(), 1);
    QCOMPARE(ask[0][0].toString(), QString("call"));
    QVERIFY(p.telephony.call("+70000000010", 2));
    QTRY_COMPARE_WITH_TIMEOUT(p.modems.activeCall()["slot"].toInt(), 2, 3000);
    QCOMPARE(p.modems.busySlot(), 2);
    QCOMPARE(p.modems.activeCall()["lineTitle"].toString(), QString("SIM 2 · МегаФон"));
    QVERIFY(!p.modems.dial("+70000000011", 1));   // one radio: no call from SIM 1 meanwhile
    QCOMPARE(p.telephony.callSlot("+70000000099"), 2);   // only the busy SIM during a call
    QVERIFY(!p.sim(2)->dial("+70000000012"));   // one action, one call
    QTRY_COMPARE_WITH_TIMEOUT(p.modems.activeCall()["stateName"].toString(), QString("active"), 5000);
    hangupAll(p);
    QTRY_COMPARE_WITH_TIMEOUT(stubCalls(2), 0, 3000);   // the record written, the call deleted
    QCOMPARE(p.history.callLog()->get(0)["slot"].toInt(), 2);
    QVERIFY(!p.history.callLog()->get(0)["iccid"].toString().isEmpty());
    // the contact's last SIM is remembered
    QCOMPARE(p.telephony.callSlot("+70000000010"), 2);
    p.telephony.setPreference("callSim", "1");
    QCOMPARE(p.telephony.callSlot("+70000000010"), 1);
    p.telephony.setPreference("callSim", "ask");
    // an incoming call on SIM 1, rings with its label
    control("IncomingCallOn", {uint(1), QString("+70000000020")});
    QTRY_VERIFY_WITH_TIMEOUT(p.telephony.ringing(), 3000);
    QCOMPARE(p.modems.activeCall()["slot"].toInt(), 1);
    QVERIFY(p.modems.activeCall()["incoming"].toBool());
    p.modems.hangup(p.modems.activeCall()["path"].toString());
    QTRY_VERIFY_WITH_TIMEOUT(!p.telephony.ringing(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!p.modems.busy(), 3000);
  }
  // §5: SMS received on each SIM with its slot, the reply goes from it, errors are shown
  void smsOnEachSim() {
    Phone p;
    QTRY_VERIFY_WITH_TIMEOUT(p.ready(), 5000);
    control("IncomingSmsOn", {uint(2), QString("+70000000001"), QString("на вторую SIM")});
    QTRY_COMPARE_WITH_TIMEOUT(p.history.threads()->count(), 1, 3000);
    QCOMPARE(p.history.threads()->get(0)["text"].toString(), QString("на вторую SIM"));
    QCOMPARE(p.history.threads()->get(0)["slot"].toInt(), 2);
    QTRY_VERIFY_WITH_TIMEOUT(p.sim(2)->sms().isEmpty(), 3000);   // off the SIM after archiving
    QCOMPARE(p.telephony.replySlot("+70000000001"), 2);
    QCOMPARE(p.telephony.replySlot("+70000000077"), 0);          // new: ask
    QVERIFY(p.telephony.send("+70000000001", "ответ"));
    QTRY_VERIFY_WITH_TIMEOUT(!p.sim(2)->smsBusy(), 3000);
    p.history.openThread("+70000000001");
    QTRY_COMPARE_WITH_TIMEOUT(p.history.messages()->get(1)["state"].toString(), QString("sent"), 3000);
    QCOMPARE(p.history.messages()->get(1)["slot"].toInt(), 2);
    // SIM 2 sends through the MIPC tunnel, not verified on the phone: a failure is kept, not resent
    control("FailSend", {uint(2), true});
    QVERIFY(p.telephony.send("+70000000001", "не уйдёт", 2));
    QTRY_COMPARE_WITH_TIMEOUT(p.history.messages()->get(2)["state"].toString(), QString("failed"), 3000);
    control("FailSend", {uint(2), false});
    QVERIFY(p.telephony.resend(p.history.messages()->get(2)["id"].toLongLong()));
    QTRY_COMPARE_WITH_TIMEOUT(p.history.messages()->get(2)["state"].toString(), QString("sent"), 3000);
    QCOMPARE(p.history.messages()->count(), 3);
    // from SIM 1 as well
    QVERIFY(p.telephony.send("+70000000003", "с первой", 1));
    p.history.openThread("+70000000003");
    QTRY_COMPARE_WITH_TIMEOUT(p.history.messages()->get(0)["state"].toString(), QString("sent"), 3000);
    QCOMPARE(p.history.messages()->get(0)["slot"].toInt(), 1);
  }
  // §4.3 with the plugin's policy: refused-or-busy on SIM 2 while SIM 1 talks
  void busyPolicyWhileTalking() {
    Phone p;
    QTRY_VERIFY_WITH_TIMEOUT(p.ready(), 5000);
    control("SetDsdsPolicy", {true});
    control("IncomingCallOn", {uint(1), QString("+70000000030")});
    QTRY_VERIFY_WITH_TIMEOUT(p.telephony.ringing(), 3000);
    p.modems.accept(p.modems.activeCall()["path"].toString());
    QTRY_COMPARE_WITH_TIMEOUT(p.modems.activeCall()["stateName"].toString(), QString("active"), 3000);
    control("IncomingCallOn", {uint(2), QString("+70000000031")});
    QTRY_COMPARE_WITH_TIMEOUT(p.telephony.lineNotice()["slot"].toInt(), 2, 3000);
    QCOMPARE(p.telephony.lineNotice()["onSlot"].toInt(), 1);
    QVERIFY(!p.telephony.ringing());                  // no ringing, no incoming screen
    QVERIFY(p.modems.secondCall().isEmpty());
    QCOMPARE(p.modems.activeCall()["slot"].toInt(), 1);
    const auto row = p.history.callLog()->get(0);
    QCOMPARE(row["slot"].toInt(), 2);
    QVERIFY(row["missed"].toBool());
    QVERIFY(row["busy"].toBool());                    // "line busy"
    QTRY_COMPARE_WITH_TIMEOUT(stubCalls(2), 0, 3000); // DeleteCall after the record
    hangupAll(p);
    QTRY_VERIFY_WITH_TIMEOUT(p.telephony.lineNotice().isEmpty(), 3000);
    control("SetDsdsPolicy", {false});
    // the missed call's notification: a tap opens the call log, it never calls back by itself
    QVariantMap missed;
    QTRY_VERIFY_WITH_TIMEOUT([&] {
      for (const auto &v : p.notices.history())
        if (v.toMap()["body"].toString().contains("+70000000031")) missed = v.toMap();
      return !missed.isEmpty();
    }(), 3000);
    QSignalSpy log(&p.telephony, &Telephony::openLog);
    p.notices.invoke(missed["id"].toUInt(), "default");
    QCOMPARE(log.count(), 1);
    QTest::qWait(300);
    QVERIFY(p.modems.activeCall().isEmpty());
  }
  // §4.3 before the policy: a second line rings as a banner; end SIM 1 and answer SIM 2
  void secondLineEndAndAnswer() {
    Phone p;
    QTRY_VERIFY_WITH_TIMEOUT(p.ready(), 5000);
    control("IncomingCallOn", {uint(1), QString("+70000000040")});
    QTRY_VERIFY_WITH_TIMEOUT(!p.modems.activeCall().isEmpty(), 3000);
    p.modems.accept(p.modems.activeCall()["path"].toString());
    QTRY_COMPARE_WITH_TIMEOUT(p.modems.activeCall()["stateName"].toString(), QString("active"), 3000);
    control("IncomingCallOn", {uint(2), QString("+70000000041")});
    QTRY_COMPARE_WITH_TIMEOUT(p.modems.secondCall()["slot"].toInt(), 2, 3000);
    QVERIFY(!p.modems.secondCall()["sameLine"].toBool());
    QVERIFY(!p.telephony.ringing());                  // the talking call stays on screen
    QCOMPARE(p.modems.activeCall()["slot"].toInt(), 1);
    p.modems.endAndAccept(p.modems.secondCall()["path"].toString());
    QTRY_COMPARE_WITH_TIMEOUT(p.modems.activeCall()["slot"].toInt(), 2, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(p.modems.activeCall()["stateName"].toString(), QString("active"), 5000);
    QVERIFY(p.modems.secondCall().isEmpty());
    hangupAll(p);
  }
  // An incoming call marks $XDG_RUNTIME_DIR/titan-ringing (titan-gestured reads it); the power
  // or a volume key silences it: the mark goes, the call keeps ringing until answered
  void silenceRingingCall() {
    Phone p;
    QTRY_VERIFY_WITH_TIMEOUT(p.modems.available(), 3000);
    QVERIFY(!p.telephony.silence());
    control("IncomingCallOn", {uint(2), QString("+70000000003")});
    QTRY_VERIFY_WITH_TIMEOUT(p.telephony.ringing(), 3000);
    const auto mark = config.filePath("titan-ringing");
    QVERIFY(QFileInfo::exists(mark));
    QVERIFY(p.telephony.silence());
    QVERIFY(!QFileInfo::exists(mark));
    QVERIFY(p.telephony.ringing());
    QVERIFY(!p.telephony.silence());
    p.modems.hangup(p.modems.activeCall()["path"].toString());
    QTRY_VERIFY_WITH_TIMEOUT(!p.telephony.ringing(), 3000);
    QVERIFY(!QFileInfo::exists(mark));
  }
  // §6.2, §6.3, §6.4: network modes per modem, airplane mode, PIN
  void modesAirplanePin() {
    Phone p;
    QTRY_VERIFY_WITH_TIMEOUT(p.ready(), 5000);
    QCOMPARE(p.sim(1)->modes().size(), 4);
    QCOMPARE(p.sim(1)->mode(), QString("30:16"));
    p.sim(2)->setMode("14:8");
    QTRY_COMPARE_WITH_TIMEOUT(p.sim(2)->mode(), QString("14:8"), 2000);
    QCOMPARE(p.sim(1)->mode(), QString("30:16"));
    p.modems.setAirplane(true);
    QTRY_VERIFY_WITH_TIMEOUT(p.sim(1)->indicator() == "off" && p.sim(2)->indicator() == "off", 3000);
    QVERIFY(p.modems.airplane());
    p.modems.setAirplane(false);
    QTRY_VERIFY_WITH_TIMEOUT(p.ready(), 4000);
    // a SIM off before airplane mode stays off after it
    p.sim(2)->setPowered(false);
    QTRY_COMPARE_WITH_TIMEOUT(p.sim(2)->indicator(), QString("off"), 2000);
    p.modems.setAirplane(true);
    QTRY_COMPARE_WITH_TIMEOUT(p.sim(1)->indicator(), QString("off"), 3000);
    p.modems.setAirplane(false);
    QTRY_COMPARE_WITH_TIMEOUT(p.sim(1)->indicator(), QString("registered"), 4000);
    QTest::qWait(800);
    QCOMPARE(p.sim(2)->indicator(), QString("off"));
    p.sim(2)->setPowered(true);
    QTRY_COMPARE_WITH_TIMEOUT(p.sim(2)->indicator(), QString("registered"), 3000);
    control("LockSim", {uint(2)});
    QTRY_COMPARE_WITH_TIMEOUT(p.sim(2)->indicator(), QString("locked"), 2000);
    QCOMPARE(p.sim(2)->unlock(), QString("sim-pin"));
    QCOMPARE(p.sim(2)->unlockRetries(), 3);
    p.sim(2)->sendPin("0000");
    QTRY_VERIFY_WITH_TIMEOUT(!p.sim(2)->lastError().isEmpty(), 2000);
    QTRY_COMPARE_WITH_TIMEOUT(p.sim(2)->unlockRetries(), 2, 2000);
    p.sim(2)->sendPin("1234");
    QTRY_COMPARE_WITH_TIMEOUT(p.sim(2)->indicator(), QString("registered"), 2000);
    QCOMPARE(p.sim(1)->indicator(), QString("registered"));
  }
  // §2.3: one modem restarting leaves the other alone; MM restarting brings both back
  void modemRecreationAndOwnerChange() {
    Phone p;
    QTRY_VERIFY_WITH_TIMEOUT(p.ready(), 5000);
    const auto path2 = p.sim(2)->path(), path1 = p.sim(1)->path();
    const auto old = p.modems.identity("/SMS/0");
    control("RestartModem", {uint(2)});
    QTRY_VERIFY_WITH_TIMEOUT(!p.sim(2)->present(), 2000);
    QCOMPARE(p.sim(1)->path(), path1);
    QCOMPARE(p.sim(1)->indicator(), QString("registered"));
    QCOMPARE(p.sim(2)->indicator(), QString("no-modem"));
    QTRY_VERIFY_WITH_TIMEOUT(p.sim(2)->present() && p.sim(2)->registered(), 4000);
    QVERIFY(p.sim(2)->path() != path2);
    // the new modem object is used: a call goes from it
    QVERIFY(p.telephony.call("+70000000050", 2));
    QTRY_VERIFY_WITH_TIMEOUT(p.modems.busySlot() == 2, 3000);
    QTRY_VERIFY2_WITH_TIMEOUT(!p.modems.activeCall().isEmpty(), qPrintable(p.sim(2)->lastError()), 3000);
    hangupAll(p);
    QCOMPARE(p.history.callLog()->count(), 1);
    stopStub();
    QTRY_VERIFY_WITH_TIMEOUT(!p.modems.available() && !p.modems.service(), 3000);
    QCOMPARE(p.sim(1)->indicator(), QString("no-service"));
    startStub();
    QTRY_VERIFY_WITH_TIMEOUT(p.ready(), 5000);
    QVERIFY(p.modems.identity("/SMS/0") != old);
    QVERIFY(p.history.callLog()->count() > 0);   // the history is kept
  }
  // SIM 2 missing (the plugin in single mode, or not up yet): "no data", no error
  void singleModemFallback() {
    stopStub();
    startStub({{"TITAN_STUB_SINGLE", "1"}});
    Phone p;
    QTRY_VERIFY_WITH_TIMEOUT(p.sim(1)->registered(), 5000);
    QVERIFY(!p.modems.dual());
    QVERIFY(p.sim(2)->standby());
    QCOMPARE(p.sim(2)->indicator(), QString("standby"));
    QVERIFY(!p.sim(2)->canCall());
    p.sim(2)->activate();   // SetPrimarySimSlot(2): the modem is recreated for SIM 2
    QTRY_VERIFY_WITH_TIMEOUT(p.sim(2)->registered() && p.sim(1)->standby(), 5000);
    QCOMPARE(p.sim(2)->operatorName(), QString("МегаФон"));
    stopStub();
    startStub({{"TITAN_STUB_NO_SIM2", "1"}});
    Phone q;
    QTRY_VERIFY_WITH_TIMEOUT(q.sim(1)->registered(), 5000);
    QCOMPARE(q.sim(2)->indicator(), QString("no-modem"));
    QVERIFY(!q.sim(2)->standby());
    QCOMPARE(q.telephony.callSlot("+70000000060"), 1);   // one SIM: no question
    QVERIFY(q.modems.lastError().isEmpty());
    stopStub();
    startStub();
  }
  // The Titan 2 policy closes Device.Control to the session user: SIM power, modes, signal
  // details and PIN go through titan-modem-control (system/), which never spends the last attempt
  void deniedControlThroughHelper() {
    stopStub();
    startStub({{"TITAN_STUB_DENY_CONTROL", "1"}});
    QProcess helper;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("TITAN_MODEM_CONTROL_NOAUTH", "1");   // honoured on a session bus only
    helper.setProcessEnvironment(env);
    helper.start("python3", {MODEM_CONTROL});
    QVERIFY(helper.waitForStarted());
    QTRY_VERIFY_WITH_TIMEOUT(QDBusConnection::sessionBus().interface()->isServiceRegistered("org.titan.ModemControl"), 5000);
    {
      Phone p;
      QTRY_VERIFY_WITH_TIMEOUT(p.ready(), 5000);
      p.sim(2)->setPowered(false);
      QTRY_COMPARE_WITH_TIMEOUT(p.sim(2)->indicator(), QString("off"), 4000);
      QCOMPARE(p.sim(1)->indicator(), QString("registered"));
      p.sim(2)->setPowered(true);
      QTRY_COMPARE_WITH_TIMEOUT(p.sim(2)->indicator(), QString("registered"), 4000);
      p.sim(1)->setMode("14:8");
      QTRY_COMPARE_WITH_TIMEOUT(p.sim(1)->mode(), QString("14:8"), 3000);
      p.sim(1)->watchSignal(true);
      QTRY_COMPARE_WITH_TIMEOUT(p.sim(1)->signalDetails()["technology"].toString(), QString("LTE"), 3000);
      p.sim(1)->watchSignal(false);
      QTRY_VERIFY_WITH_TIMEOUT(p.sim(1)->signalDetails().isEmpty(), 3000);
      QVERIFY(p.sim(1)->lastError().isEmpty());
      // the helper passes only what the modem supports
      auto request = QDBusMessage::createMethodCall("org.titan.ModemControl", "/org/titan/ModemControl",
                                                    "org.titan.ModemControl1", "SetModes");
      request.setArguments({uint(1), uint(99), uint(0)});
      const auto reply = QDBusConnection::sessionBus().call(request, QDBus::Block, 5000);
      QCOMPARE(reply.errorName(), QString("org.titan.ModemControl.Error.Invalid"));
      // PIN: a wrong one costs an attempt; too fast is refused; the last attempt is never spent
      control("LockSim", {uint(2)});
      QTRY_COMPARE_WITH_TIMEOUT(p.sim(2)->indicator(), QString("locked"), 2000);
      p.sim(2)->sendPin("0000");
      QTRY_COMPARE_WITH_TIMEOUT(p.sim(2)->unlockRetries(), 2, 3000);
      p.sim(2)->sendPin("0000");
      QTRY_COMPARE_WITH_TIMEOUT(p.sim(2)->lastError(), QString("errPinTooFast"), 3000);
      QCOMPARE(p.sim(2)->unlockRetries(), 2);
      QTest::qWait(3200);
      p.sim(2)->sendPin("0000");
      QTRY_COMPARE_WITH_TIMEOUT(p.sim(2)->unlockRetries(), 1, 3000);
      QTest::qWait(3200);
      p.sim(2)->sendPin("1234");
      QTRY_COMPARE_WITH_TIMEOUT(p.sim(2)->lastError(), QString("errPinLastAttempt"), 3000);
      QCOMPARE(p.sim(2)->indicator(), QString("locked"));
      QCOMPARE(p.sim(2)->unlockRetries(), 1);
    }
    // without the helper: polkit's refusal is shown, nothing hangs
    helper.terminate();
    QVERIFY(helper.waitForFinished(3000));
    {
      Phone p;
      QTRY_VERIFY_WITH_TIMEOUT(p.sim(1)->registered(), 5000);
      p.sim(1)->setPowered(false);
      QTRY_VERIFY_WITH_TIMEOUT(p.sim(1)->lastError().startsWith("errUnauthorized|"), 3000);
      QCOMPARE(p.sim(1)->indicator(), QString("registered"));
    }
    stopStub();
    startStub();
  }
  void smsParts() {
    auto info = Telephony::smsInfo(QString(160, 'a'));
    QCOMPARE(info["parts"].toInt(), 1);
    QCOMPARE(info["left"].toInt(), 0);
    info = Telephony::smsInfo(QString(161, 'a'));
    QCOMPARE(info["parts"].toInt(), 2);
    QCOMPARE(info["perPart"].toInt(), 153);
    info = Telephony::smsInfo("[]");   // the extension table: two septets each
    QCOMPARE(info["chars"].toInt(), 4);
    info = Telephony::smsInfo(QString(70, QChar(0x0436)));   // ж: UCS-2
    QVERIFY(info["unicode"].toBool());
    QCOMPARE(info["parts"].toInt(), 1);
    info = Telephony::smsInfo(QString(71, QChar(0x0436)));
    QCOMPARE(info["parts"].toInt(), 2);
    QCOMPARE(info["perPart"].toInt(), 67);
    QCOMPARE(Telephony::smsInfo("")["parts"].toInt(), 0);
    QCOMPARE(Modems::operatorFor("25099"), QString("Билайн"));
    QVERIFY(Modems::operatorFor("99999").isEmpty());
  }
};
QTEST_GUILESS_MAIN(ModemTest)
#include "modem_test.moc"
