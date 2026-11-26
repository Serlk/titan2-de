#include "keyboard.h"
#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

class KeyboardTest : public QObject {
  Q_OBJECT
  QTemporaryDir m_dir;
  QString m_data, m_config;

  void write(const QString &path, const QByteArray &text) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(text);
  }
  QString config() {
    QFile f(m_config);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
  }

private Q_SLOTS:
  void init() {
    m_data = m_dir.path() + "/data";
    m_config = m_dir.path() + "/config/titan/keyboard/config.toml";
    QDir(m_dir.path()).removeRecursively();
    write(m_data + "/plektra/layouts/qwerty.json", R"({"name": "QWERTY", "mappings": {}})");
    write(m_data + "/plektra/layouts/russian_standard.json", R"({"name": "Русская", "mappings": {}})");
    write(m_data + "/plektra/layouts/ukrainian.json", R"({"name": "Українська", "mappings": {}})");
  }

  void defaultsWithoutConfig() {
    Keyboard k(nullptr, m_data, m_config);
    QVERIFY(k.available());
    QCOMPARE(k.options().value("long_press").toString(), QString("alt"));
    QCOMPARE(k.options().value("suggestions").toBool(), true);
    const auto layouts = k.layouts();
    QCOMPARE(layouts.size(), 3);
    QCOMPARE(layouts[0].toMap().value("id").toString(), QString("qwerty"));
    QCOMPARE(layouts[1].toMap().value("position").toInt(), 2);
    QCOMPARE(layouts[2].toMap().value("enabled").toBool(), false);
  }

  void unavailableWithoutEngineData() {
    Keyboard k(nullptr, m_dir.path() + "/none", m_config);
    QVERIFY(!k.available());
  }

  void editsKeepTheRestOfTheFile() {
    write(m_config, "# keep me\nlayouts = [\"russian_standard\", \"gone\"]   # order\n"
                    "suggestions = false\nlong_press_ms = 280\nsnippet_prefix = \"#\"\n");
    Keyboard k(nullptr, m_data, m_config);
    QCOMPARE(k.options().value("suggestions").toBool(), false);
    // unknown layouts are skipped, as the engine does
    QCOMPARE(k.layouts()[0].toMap().value("id").toString(), QString("russian_standard"));
    QCOMPARE(k.layouts()[0].toMap().value("position").toInt(), 1);

    k.setOption("suggestions", true);
    k.setOption("long_press", "variations");
    k.setOption("long_press", "bogus");                 // ignored
    k.setLayout("qwerty", true);
    k.moveLayout("qwerty", -1);
    const auto text = config();
    QVERIFY(text.startsWith("# keep me\n"));
    QVERIFY(text.contains("layouts = [\"qwerty\", \"russian_standard\"]   # order\n"));
    QVERIFY(text.contains("suggestions = true\n"));
    QVERIFY(text.contains("long_press_ms = 280\n"));
    QVERIFY(text.contains("snippet_prefix = \"#\"\n"));
    QVERIFY(text.contains("long_press = \"variations\"\n"));
    QCOMPARE(k.options().value("long_press").toString(), QString("variations"));
  }

  void keepsAtLeastOneLayout() {
    write(m_config, "layouts = [\"qwerty\"]\n");
    Keyboard k(nullptr, m_data, m_config);
    k.setLayout("qwerty", false);
    QCOMPARE(k.layouts()[0].toMap().value("enabled").toBool(), true);
    QVERIFY(config().contains("layouts = [\"qwerty\"]"));
  }

  void followsExternalChanges() {
    write(m_config, "autocorrect = true\n");
    Keyboard k(nullptr, m_data, m_config);
    QSignalSpy spy(&k, &Keyboard::changed);
    // the engine's own settings tool replaces the file atomically
    write(m_config + ".tmp", "autocorrect = false\n");
    QFile::remove(m_config);
    QFile::rename(m_config + ".tmp", m_config);
    QTRY_VERIFY(spy.count() > 0);
    QCOMPARE(k.options().value("autocorrect").toBool(), false);
  }

  void parsesValues() {
    QCOMPARE(Keyboard::parseValue("true").toBool(), true);
    QCOMPARE(Keyboard::parseValue(" \"alt\" ").toString(), QString("alt"));
    QCOMPARE(Keyboard::parseValue("[\"a\", \"b\"]").toStringList(), QStringList({"a", "b"}));
    QCOMPARE(Keyboard::parseValue("300").toInt(), 300);
  }
};

QTEST_GUILESS_MAIN(KeyboardTest)
#include "keyboard_test.moc"
