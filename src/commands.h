#pragma once
#include <QString>
#include <QVariantMap>
#include <functional>
#include <optional>

// The home search as a command line: what is typed may be an action, not only an app.
//   2+2*3 · 15% of 2400 → = 360          (a calculator; ↵ copies the result)
//   таймер 5м · timer 1:30               (the countdown)
//   будильник 7:30 · alarm 730           (a one-time alarm)
//   wifi off · bluetooth on · данные выкл · полёт · не беспокоить · вибро
//   calm · overdrive · night ops · lock · скриншот
//   позвонить мама · call +7… · смс саша · настройки яркость
// parse() only reads the text; the shell runs what it returns (Shell::runCommand).
namespace commands {

struct Command {
  QString action;        // copy timer alarm radio airplane dnd ringer intensity lock screenshot call sms settings
  QVariantMap args;
  QString titleKey;      // a string of the shell; %1 the argument
  QString titleArg;
  QString glyph;
};

// a contact for "позвонить …": name and number
struct Person { QString name, number; };
using Resolver = std::function<QList<Person>(const QString &)>;

QList<Command> parse(const QString &text, const Resolver &people = {});

// the calculator: + - * / ^ %, parentheses, a decimal comma; nullopt — not an expression
std::optional<double> calculate(const QString &expression);
// "5", "5м", "5 мин", "90с", "1:30", "1ч20м", "1h 20m" → seconds; 0 — not a duration
int duration(const QString &text);
// "5 km in mi", "10 кг в фунтах", "72 f", "3 фута": {value, unit} in the other unit; nullopt — not one
struct Converted { double value; QString from, to; double input; };
std::optional<Converted> convert(const QString &text);
QString formatNumber(double value);

}
