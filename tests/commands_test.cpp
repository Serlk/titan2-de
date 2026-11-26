#include "commands.h"
#include <QTest>

using namespace commands;

// The home search as a command line (src/commands.cpp): what parses into what
class CommandsTest : public QObject {
  Q_OBJECT
  static Command only(const QString &text, const Resolver &people = {}) {
    const auto list = parse(text, people);
    return list.size() == 1 ? list.first() : Command{"none"};
  }
private Q_SLOTS:
  void calculator() {
    QCOMPARE(*calculate("2+2*3"), 8.0);
    QCOMPARE(*calculate("(1+2)*3"), 9.0);
    QCOMPARE(*calculate("2^10"), 1024.0);
    QCOMPARE(*calculate("200+15%"), 230.0);            // a phone calculator's percent
    QCOMPARE(*calculate("200 - 50%"), 100.0);
    QCOMPARE(*calculate("15% of 2400"), 360.0);
    QCOMPARE(*calculate("15% от 2400"), 360.0);
    QCOMPARE(*calculate("1,5*2"), 3.0);
    QCOMPARE(*calculate("-3+5"), 2.0);
    QVERIFY(!calculate("42"));                         // a bare number: not a sum
    QVERIFY(!calculate("1/0"));
    QVERIFY(!calculate("2+"));
    QVERIFY(!calculate("firefox"));
    QCOMPARE(formatNumber(2.5), QString("2.5"));
    QCOMPARE(formatNumber(8.0), QString("8"));
    QCOMPARE(only("2+2*3").action, QString("copy"));
    QCOMPARE(only("2+2*3").titleArg, QString("8"));
  }
  void durations() {
    QCOMPARE(duration("5"), 300);
    QCOMPARE(duration("5м"), 300);
    QCOMPARE(duration("5 мин"), 300);
    QCOMPARE(duration("90с"), 90);
    QCOMPARE(duration("1:30"), 90);
    QCOMPARE(duration("1:05:00"), 3900);
    QCOMPARE(duration("1ч20м"), 4800);
    QCOMPARE(duration("1h 20m"), 4800);
    QCOMPARE(duration("пять"), 0);
    QCOMPARE(duration("5x"), 0);
  }
  void actions() {
    auto c = only("таймер 5м");
    QCOMPARE(c.action, QString("timer"));
    QCOMPARE(c.args["seconds"].toInt(), 300);
    QCOMPARE(c.titleArg, QString("5:00"));
    QCOMPARE(only("Timer 1:30").args["seconds"].toInt(), 90);
    QCOMPARE(only("будильник 7:30").args["time"].toString(), QString("07:30"));
    QCOMPARE(only("alarm 730").args["time"].toString(), QString("07:30"));
    QCOMPARE(only("разбуди в 6.15").args["time"].toString(), QString("06:15"));
    QCOMPARE(only("будильник 25:00").action, QString("none"));
    c = only("wifi off");
    QCOMPARE(c.action, QString("radio"));
    QCOMPARE(c.args["radio"].toString(), QString("wifi"));
    QCOMPARE(c.args["on"].toBool(), false);
    QVERIFY(!only("блютуз").args.contains("on"));       // the name alone: a toggle
    QCOMPARE(only("Данные вкл").args["on"].toBool(), true);
    QCOMPARE(only("wifi please").action, QString("none"));
    QCOMPARE(only("Полёт").action, QString("airplane"));
    QCOMPARE(only("не беспокоить").action, QString("dnd"));
    QCOMPARE(only("вибро").args["mode"].toString(), QString("vibrate"));
    QCOMPARE(only("night ops").args["mode"].toString(), QString("nightops"));
    QCOMPARE(only("calm").args["mode"].toString(), QString("calm"));
    QCOMPARE(only("lock").action, QString("lock"));
    QCOMPARE(only("скриншот").action, QString("screenshot"));
    QCOMPARE(only("настройки яркость").args["search"].toString(), QString("яркость"));
    QVERIFY(parse("firefox").isEmpty());                // an app name stays a search
  }
  void people() {
    const Resolver book = [](const QString &name) {
      QList<Person> out;
      if (QString("мама").startsWith(name)) out << Person{"Мама", "+79990000001"} << Person{"Мама", "+79990000002"};
      return out;
    };
    auto calls = parse("позвонить мама", book);
    QCOMPARE(calls.size(), 2);                          // each number of the contact
    QCOMPARE(calls[0].action, QString("call"));
    QCOMPARE(calls[1].args["number"].toString(), QString("+79990000002"));
    QCOMPARE(only("call +7 999 123-45-67", book).args["number"].toString(), QString("+79991234567"));
    auto sms = only("смс +79991234567 привет как дела", book);
    QCOMPARE(sms.action, QString("sms"));
    QCOMPARE(sms.args["text"].toString(), QString("привет как дела"));
    QVERIFY(parse("позвонить никому", book).isEmpty());
  }
};

QTEST_GUILESS_MAIN(CommandsTest)
#include "commands_test.moc"
