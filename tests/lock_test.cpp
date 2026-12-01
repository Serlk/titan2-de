#include "lockproto.h"
#include "tomlfile.h"
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <QFileInfo>
#include <QUrl>

// The lock screen keeps and checks no secret (LOCK-AUTH-spec.md): what it reads from lock.toml,
// the helper's protocol, the Titan letter digits, fprintd's texts. PAM itself is never run with
// a real secret here: a test must not lock or change the account of the machine running it.
class LockTest : public QObject {
  Q_OBJECT
  QTemporaryDir m_dir;
  QString write(const QByteArray &text) {
    const auto path = m_dir.filePath("lock.toml");
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(text);
    return path;
  }

private Q_SLOTS:
  void methodsAndTheOldPin() {
    using lockproto::loadProtection;
    // a PIN is the account password: no hash needed to lock with it
    QCOMPARE(loadProtection(write("method = \"pin\"\n")).method, QString("pin"));
    QVERIFY(!loadProtection(write("method = \"pin\"\n")).legacyPin);
    // the old scrypt PIN: still "pin", but it must be set again (PAM asks the account password)
    const auto legacy = loadProtection(write("method = \"pin\"\npin_hash = \"32c1\"\npin_salt = \"0011\"\n"));
    QCOMPARE(legacy.method, QString("pin"));
    QVERIFY(legacy.legacyPin);
    QCOMPARE(loadProtection(write("method = \"bogus\"\n")).method, QString("none"));
    QCOMPARE(loadProtection(m_dir.filePath("absent.toml")).method, QString("none"));
    QCOMPARE(loadProtection(write("method = \"password\"\n")).method, QString("password"));
    QVERIFY(lockproto::validPin("2580"));
    QVERIFY(!lockproto::validPin("25"));
    QVERIFY(!lockproto::validPin("25a0"));
  }

  // the unlock: idle first (no PIN), then the PIN — typed by the keyboard, the screen, or both;
  // a quarter of the height (or a quick flick) reveals it; the glitch stays modest
  void unlockStages() {
    using namespace lockproto;
    QCOMPARE(pinInputMode("keyboard"), QString("keyboard"));
    QCOMPARE(pinInputMode("screen"), QString("screen"));
    QCOMPARE(pinInputMode(""), QString("both"));
    QCOMPARE(pinInputMode("anything"), QString("both"));
    QVERIFY(!keypadShown("keyboard") && keypadShown("screen") && keypadShown("both"));
    QVERIFY(keysType("keyboard") && !keysType("screen") && keysType("both"));
    QCOMPARE(swipeProgress(0, 720), 0.0);
    QCOMPARE(swipeProgress(90, 720), 0.5);
    QCOMPARE(swipeProgress(400, 720), 1.0);
    QVERIFY(!swipeReveals(100, 720, 200));        // a short slow drag springs back
    QVERIFY(swipeReveals(180, 720, 0));           // a quarter
    QVERIFY(swipeReveals(70, 720, 1500));         // a flick
    QVERIFY(!swipeReveals(30, 720, 1500));        // a tap's jitter is no flick
    QVERIFY(glitchBands(0.8, 1, 720, 720, false).isEmpty());   // motion off: none
    QVERIFY(glitchBands(0.0, 1, 720, 720).isEmpty());
    for (int seed = 0; seed < 50; ++seed) {
      const auto bands = glitchBands(1.0, seed, 720, 720);
      QVERIFY(bands.size() <= 4 && !bands.isEmpty());
      for (const auto &b : bands) QVERIFY(b.alpha <= 0.33 && b.alpha > 0 && b.height < 720 * 0.05);
      QCOMPARE(glitchBands(1.0, seed, 720, 720, true, true).size(), 1);   // calm, night ops: one
    }
  }
  // the lock screen's own picture: only one the person set, only a picture that is there
  void ownLockPicture() {
    QTemporaryDir dir;
    const auto png = dir.filePath("own.png"), xml = dir.filePath("adwaita-timed.xml");
    for (const auto &f : {png, xml}) { QFile file(f); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("x"); }
    const auto uri = [](const QString &f) { return QUrl::fromLocalFile(f).toString(); };
    QCOMPARE(lockproto::ownLockPicture(uri(png), true), QFileInfo(png).absoluteFilePath());
    QVERIFY(lockproto::ownLockPicture(uri(png), false).isEmpty());          // GNOME's default, not the person's
    QVERIFY(lockproto::ownLockPicture(uri(xml), true).isEmpty());           // a slideshow, not a picture
    QVERIFY(lockproto::ownLockPicture(uri(dir.filePath("gone.jpg")), true).isEmpty());
    QVERIFY(lockproto::ownLockPicture("https://example.org/a.png", true).isEmpty());
    QVERIFY(lockproto::ownLockPicture("", true).isEmpty());
  }
  void titanLettersAreDigits() {
    QCOMPARE(lockproto::titanDigit('w'), '1');
    QCOMPARE(lockproto::titanDigit('V'), '9');
    QCOMPARE(lockproto::titanDigit('q'), '0');
    QCOMPARE(lockproto::titanDigit('5'), '5');
    QCOMPARE(lockproto::titanDigit('a'), '\0');
    QCOMPARE(lockproto::titanDigit(0x0439), '\0');   // й
  }

  void helperProtocol() {
    auto e = lockproto::parseLine("info\tPlace your finger on the fingerprint reader\n");
    QCOMPARE(e.kind, QString("info"));
    QCOMPARE(e.text, QString("Place your finger on the fingerprint reader"));
    e = lockproto::parseLine("error\tThe account is locked due to 5 failed logins.\n");
    QCOMPARE(e.kind, QString("error"));
    e = lockproto::parseLine("result\t7\tAuthentication failure\n");
    QCOMPARE(e.kind, QString("result"));
    QCOMPARE(e.code, lockproto::AuthErr);
    QVERIFY(lockproto::parseLine("garbage").kind.isEmpty());
    QVERIFY(lockproto::parseLine("result\tx\ty").kind.isEmpty());
    // pam_chauthtok: the current password first, by its prompt
    QVERIFY(lockproto::asksCurrent("Current password: "));
    QVERIFY(lockproto::asksCurrent("(current) UNIX password: "));
    QVERIFY(lockproto::asksCurrent("Текущий пароль: "));
    QVERIFY(!lockproto::asksCurrent("New password: "));
    QVERIFY(!lockproto::asksCurrent("Retype new password: "));
  }

  // faillock and pam_t2fp by their templates (LOCK-AUTH-spec §8), the pause from the text
  void pamTexts() {
    QCOMPARE(lockproto::pamText("The account is locked due to 5 failed logins. (1 minute left to unlock)", true),
             QString("Слишком много неверных попыток (5). Снова через 1 мин."));
    QCOMPARE(lockproto::pamText("The account is locked due to 15 failed logins.", false),
             QString("The account is locked due to 15 failed logins."));
    QCOMPARE(lockproto::pamText("Fingerprint PIN changed with the password.", true), QString("PIN отпечатка изменён вместе с паролем."));
    QCOMPARE(lockproto::pamText("The fingerprint PIN was not changed: no sensor", true), QString("PIN отпечатка не изменён: no sensor"));
    QCOMPARE(lockproto::pauseSeconds("The account is locked due to 5 failed logins. (1 minute left to unlock)"), 30);
    QCOMPARE(lockproto::pauseSeconds("(4 minutes left to unlock)"), 180);
    QCOMPARE(lockproto::pauseSeconds("The account is locked due to 5 failed logins."), 30);
    QCOMPARE(lockproto::pauseSeconds("Authentication failure"), 0);
    QCOMPARE(lockproto::parseLine("prompt\t\n").kind, QString("prompt"));
  }

  void fingerprintTexts() {
    QCOMPARE(lockproto::fingerprintText("Place your finger on the fingerprint reader", true), QString("Приложите палец к сканеру"));
    QCOMPARE(lockproto::fingerprintText("Failed to match fingerprint", true), QString("Не распознано. Попробуйте ещё раз"));
    QCOMPARE(lockproto::fingerprintText("Swipe too short, try again", false), QString("Too quick. Try again"));
    QCOMPARE(lockproto::fingerprintText("Something new from fprintd", true), QString("Something new from fprintd"));
    QCOMPARE(lockproto::fingerName("right-index-finger", true), QString("Правый указательный"));
    QCOMPARE(lockproto::fingerName("left-thumb", false), QString("Left thumb"));
    QCOMPARE(lockproto::fingers().size(), 10);
  }

  void servicesFollowTheSystem() {
    QTemporaryDir pam;
    qputenv("FIELD_SIGNAL_PAM_DIR", pam.path().toUtf8());
    QVERIFY(lockproto::authService().isEmpty());
    QVERIFY(lockproto::fingerprintService().isEmpty());   // no file: no fingerprint mark (§6)
    QVERIFY(lockproto::passwordService().isEmpty());
    QFile(pam.filePath("field-signal-lock")).open(QIODevice::WriteOnly);
    QCOMPARE(lockproto::authService(), QString("field-signal-lock"));
    QFile(pam.filePath("titan-lock")).open(QIODevice::WriteOnly);
    QCOMPARE(lockproto::authService(), QString("titan-lock"));   // the system's own wins
    QFile(pam.filePath("titan-lock-fingerprint")).open(QIODevice::WriteOnly);
    QCOMPARE(lockproto::fingerprintService(), QString("titan-lock-fingerprint"));
    qunsetenv("FIELD_SIGNAL_PAM_DIR");
  }

#ifdef LOCK_BIN
  // the helper and --set-method, as the shell runs them (never with a real secret)
  void helperAndMethod() {
    QProcess helper;
    helper.start(LOCK_BIN, {"--pam-helper", "auth", "../escape"});
    helper.closeWriteChannel();
    QVERIFY(helper.waitForFinished(5000));
    QCOMPARE(helper.exitCode(), 1);
    QCOMPARE(lockproto::parseLine(helper.readAllStandardOutput()).code, lockproto::AuthInfoUnavail);
    QProcess bogus;
    bogus.start(LOCK_BIN, {"--pam-helper", "bogus"});
    QVERIFY(bogus.waitForFinished(5000));
    QCOMPARE(bogus.exitCode(), 2);
    // the first new PIN takes the old hash out of lock.toml; nothing secret stays
    QTemporaryDir config;
    QDir(config.path()).mkpath("titan");
    const auto toml = config.filePath("titan/lock.toml");
    QVERIFY(tomlfile::write(toml, "method", "\"pin\"", true));
    QVERIFY(tomlfile::write(toml, "pin_hash", "\"32c1\"", true));
    QVERIFY(tomlfile::write(toml, "privacy", "true", true));
    QProcess set;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("XDG_CONFIG_HOME", config.path());
    set.setProcessEnvironment(env);
    set.start(LOCK_BIN, {"--set-method", "pin"});
    QVERIFY(set.waitForFinished(5000));
    QCOMPARE(set.exitCode(), 0);
    const auto values = tomlfile::read(toml);
    QVERIFY(!values.contains("pin_hash"));
    QCOMPARE(values.value("method"), QString("\"pin\""));
    QCOMPARE(values.value("privacy"), QString("true"));
    // the PIN change: the setuid passwd on a pty, its prompts answered (a stand-in here)
    QTemporaryDir bin;
    const auto fake = bin.filePath("passwd");
    QFile script(fake);
    QVERIFY(script.open(QIODevice::WriteOnly));
    script.write("#!/bin/sh\n"
                 "echo 'Changing password for tester.'\n"
                 "printf 'Current password: '; read cur\n"
                 "[ \"$cur\" = 1111 ] || { echo 'passwd: Authentication token manipulation error'; exit 1; }\n"
                 "printf 'New password: '; read new\n"
                 "printf 'Retype new password: '; read again\n"
                 "[ \"$new\" = \"$again\" ] || { echo 'Sorry, passwords do not match.'; exit 1; }\n"
                 "echo 'Fingerprint PIN changed with the password.'\n"
                 "echo 'passwd: password updated successfully'\n");
    script.close();
    script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    auto change = [&](const QByteArray &input, QString *out) {
      QProcess p;
      auto e = QProcessEnvironment::systemEnvironment();
      e.insert("FIELD_SIGNAL_PASSWD", fake);
      p.setProcessEnvironment(e);
      p.start(LOCK_BIN, {"--pam-helper", "passwd"});
      p.write(input);
      p.closeWriteChannel();
      if (!p.waitForFinished(15000)) return -2;
      *out = QString::fromUtf8(p.readAllStandardOutput());
      return p.exitCode();
    };
    QString said;
    QCOMPARE(change("1111\n2580\n", &said), 0);
    QVERIFY2(said.contains("info\tFingerprint PIN changed with the password."), qPrintable(said));
    QVERIFY(said.contains("result\t0\t"));
    QVERIFY(!said.contains("2580"));                               // the secret never comes back
    QCOMPARE(change("0000\n2580\n", &said), 1);
    QVERIFY2(said.contains("error\tpasswd: Authentication token manipulation error"), qPrintable(said));

    QProcess refused;
    refused.setProcessEnvironment(env);
    refused.start(LOCK_BIN, {"--set-method", "fingerprint"});
    QVERIFY(refused.waitForFinished(5000));
    QCOMPARE(refused.exitCode(), 2);
  }
#endif
};

QTEST_GUILESS_MAIN(LockTest)
#include "lock_test.moc"
