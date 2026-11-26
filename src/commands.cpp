#include "commands.h"
#include <QRegularExpression>
#include <cmath>

namespace commands {

namespace {
// a small recursive descent over the expression
struct Calc {
  QString s;
  int i = 0;
  bool ok = true;
  void space() { while (i < s.size() && s[i].isSpace()) ++i; }
  bool eat(QChar c) { space(); if (i < s.size() && s[i] == c) { ++i; return true; } return false; }
  double number() {
    space();
    const int start = i;
    while (i < s.size() && (s[i].isDigit() || s[i] == '.')) ++i;
    bool good = false;
    const double v = s.mid(start, i - start).toDouble(&good);
    if (!good) ok = false;
    return v;
  }
  double primary() {
    if (eat('(')) { const double v = sum(); if (!eat(')')) ok = false; return v; }
    if (eat('-')) return -primary();
    if (eat('+')) return primary();
    double v = number();
    if (eat('%')) v /= 100;                       // 15% → 0.15
    return v;
  }
  double power() {
    const double base = primary();
    if (eat('^')) return std::pow(base, power());
    return base;
  }
  double product() {
    double v = power();
    for (;;) {
      if (eat('*')) v *= power();
      else if (eat('/')) { const double d = power(); if (d == 0) ok = false; else v /= d; }
      else return v;
    }
  }
  double sum() {
    double v = product();
    for (;;) {
      space();
      // "200 + 15%" adds 15 % of 200, as a phone calculator does (the term alone is "N%")
      static const QRegularExpression percentTerm("^[0-9.]+\\s*%$");
      if (eat('+')) {
        const int mark = i; const double rhs = product();
        v = percentTerm.match(s.mid(mark, i - mark).trimmed()).hasMatch() ? v * (1 + rhs) : v + rhs;
      } else if (eat('-')) {
        const int mark = i; const double rhs = product();
        v = percentTerm.match(s.mid(mark, i - mark).trimmed()).hasMatch() ? v * (1 - rhs) : v - rhs;
      } else return v;
    }
  }
};

QString norm(QString text) {
  text = text.trimmed().toLower();
  text.replace(QChar(0x0451), QChar(0x0435));   // ё → е
  return text.simplified();
}

// on / off / nothing (a toggle)
std::optional<bool> onOff(const QString &word) {
  static const QStringList on{"on", "вкл", "включить", "включи", "да"}, off{"off", "выкл", "выключить", "выключи", "нет"};
  if (on.contains(word)) return true;
  if (off.contains(word)) return false;
  return std::nullopt;
}
}

std::optional<double> calculate(const QString &expression) {
  auto e = expression;
  e.replace(',', '.').replace(QChar(0x00D7), '*').replace(QChar(0x00F7), '/').replace(QChar(0x2212), '-');
  // "15% of 2400" / "15% от 2400"
  static const QRegularExpression of("^\\s*([0-9.]+)\\s*%\\s*(of|от)\\s*([0-9.]+)\\s*$");
  if (const auto m = of.match(e); m.hasMatch()) return m.captured(1).toDouble() / 100 * m.captured(3).toDouble();
  static const QRegularExpression allowed("^[0-9.\\s+\\-*/^%()]+$"), op("[+\\-*/^%]"), digit("[0-9]");
  if (!allowed.match(e).hasMatch() || !op.match(e).hasMatch() || !digit.match(e).hasMatch()) return std::nullopt;
  if (QRegularExpression("^\\s*[+-]?[0-9.]+\\s*$").match(e).hasMatch()) return std::nullopt;   // a bare number
  Calc c{e};
  const double v = c.sum();
  c.space();
  if (!c.ok || c.i != e.size() || !std::isfinite(v)) return std::nullopt;
  return v;
}

QString formatNumber(double value) {
  if (std::abs(value - std::round(value)) < 1e-9 && std::abs(value) < 1e15) return QString::number(qint64(std::llround(value)));
  return QString::number(value, 'g', 12);
}

int duration(const QString &input) {
  const auto t = norm(input).remove(' ');
  if (t.isEmpty()) return 0;
  static const QRegularExpression clock("^(\\d{1,3}):(\\d{2})(?::(\\d{2}))?$");
  if (const auto m = clock.match(t); m.hasMatch()) {
    if (m.captured(3).isEmpty()) return m.captured(1).toInt() * 60 + m.captured(2).toInt();   // m:ss
    return m.captured(1).toInt() * 3600 + m.captured(2).toInt() * 60 + m.captured(3).toInt();
  }
  static const QRegularExpression bare("^\\d{1,4}$");
  if (bare.match(t).hasMatch()) return t.toInt() * 60;                                         // minutes
  // 1ч20м, 1h20m, 90с, 5мин, 2часа
  static const QRegularExpression part("(\\d+)(часов|часа|час|ч|hours?|hr|h|минуты|минут|мин|м|minutes?|min|m|секунд|сек|с|seconds?|sec|s)");
  int total = 0, consumed = 0;
  for (auto it = part.globalMatch(t); it.hasNext();) {
    const auto m = it.next();
    if (m.capturedStart() != consumed) return 0;
    consumed = m.capturedEnd();
    const int n = m.captured(1).toInt();
    const QChar u = m.captured(2)[0];
    total += (u == QChar(0x0447) || u == 'h') ? n * 3600 : (u == QChar(0x043C) || u == 'm') ? n * 60 : n;
  }
  return consumed == t.size() ? total : 0;
}

namespace {
// a unit: its canonical name, its kind, the factor to the kind's base (temperature is special)
struct Unit { QString id, kind; double factor; QStringList names; };
const QList<Unit> &units() {
  static const QList<Unit> list{
      {"km", "length", 1000, {"km", "км", "километр", "километра", "километров", "километры", "kilometer", "kilometers"}},
      {"m", "length", 1, {"m", "м", "метр", "метра", "метров", "метры", "meter", "meters", "metre", "metres"}},
      {"cm", "length", 0.01, {"cm", "см", "сантиметр", "сантиметра", "сантиметров"}},
      {"mm", "length", 0.001, {"mm", "мм", "миллиметр", "миллиметров"}},
      {"mi", "length", 1609.344, {"mi", "mile", "miles", "миля", "мили", "миль", "милях"}},
      {"ft", "length", 0.3048, {"ft", "foot", "feet", "фут", "фута", "футов", "футах"}},
      {"in", "length", 0.0254, {"inch", "inches", "дюйм", "дюйма", "дюймов", "дюймах"}},
      {"kg", "mass", 1, {"kg", "кг", "килограмм", "килограмма", "килограммов", "kilogram", "kilograms"}},
      {"g", "mass", 0.001, {"g", "г", "гр", "грамм", "грамма", "граммов", "gram", "grams"}},
      {"lb", "mass", 0.45359237, {"lb", "lbs", "pound", "pounds", "фунт", "фунта", "фунтов", "фунтах"}},
      {"oz", "mass", 0.028349523125, {"oz", "ounce", "ounces", "унция", "унции", "унций"}},
      {"l", "volume", 1, {"l", "л", "литр", "литра", "литров", "liter", "liters", "litre", "litres"}},
      {"ml", "volume", 0.001, {"ml", "мл", "миллилитр", "миллилитров"}},
      {"gal", "volume", 3.785411784, {"gal", "gallon", "gallons", "галлон", "галлона", "галлонов"}},
      {"kmh", "speed", 1 / 3.6, {"km/h", "kmh", "kph", "км/ч"}},
      {"mph", "speed", 0.44704, {"mph", "миль/ч"}},
      {"ms", "speed", 1, {"m/s", "м/с"}},
      {"c", "temperature", 1, {"c", "°c", "с", "°с", "celsius", "цельсий", "цельсия", "градусов"}},
      {"f", "temperature", 1, {"f", "°f", "ф", "°ф", "fahrenheit", "фаренгейт", "фаренгейта"}}};
  return list;
}
const Unit *unitNamed(const QString &word) {
  for (const auto &u : units())
    if (u.names.contains(word)) return &u;
  return nullptr;
}
// the usual other side when only one unit is given
QString partner(const QString &id) {
  static const QMap<QString, QString> pairs{{"km", "mi"}, {"mi", "km"}, {"m", "ft"}, {"ft", "m"}, {"cm", "in"}, {"in", "cm"},
                                            {"mm", "in"}, {"kg", "lb"}, {"lb", "kg"}, {"g", "oz"}, {"oz", "g"}, {"l", "gal"},
                                            {"gal", "l"}, {"ml", "oz"}, {"kmh", "mph"}, {"mph", "kmh"}, {"ms", "kmh"},
                                            {"c", "f"}, {"f", "c"}};
  return pairs.value(id);
}
}  // namespace

std::optional<Converted> convert(const QString &raw) {
  auto text = norm(raw);
  text.replace(',', '.');
  // "5km", "5 km", "-3 c", then optionally "in|to|в|во|into" and the target
  static const QRegularExpression pattern("^(-?[0-9]+(?:\\.[0-9]+)?)\\s*([^\\s0-9][^\\s]*)(?:\\s+(?:in|to|into|в|во|на)\\s+([^\\s]+))?$");
  const auto m = pattern.match(text);
  if (!m.hasMatch()) return std::nullopt;
  const auto *from = unitNamed(m.captured(2));
  if (!from) return std::nullopt;
  const Unit *to = nullptr;
  if (!m.captured(3).isEmpty()) to = unitNamed(m.captured(3));
  else {
    const auto other = partner(from->id);
    for (const auto &u : units()) if (u.id == other) to = &u;
  }
  if (!to || to->kind != from->kind || to->id == from->id) return std::nullopt;
  const double v = m.captured(1).toDouble();
  double out;
  if (from->kind == "temperature") out = from->id == "c" ? v * 9 / 5 + 32 : (v - 32) * 5 / 9;
  else out = v * from->factor / to->factor;
  return Converted{out, from->id, to->id, v};
}

QList<Command> parse(const QString &raw, const Resolver &people) {
  QList<Command> out;
  const auto text = norm(raw);
  if (text.isEmpty()) return out;
  const auto words = text.split(' ');
  const auto head = words.first();
  const auto rest = words.mid(1).join(' ');

  if (const auto v = calculate(raw))
    out << Command{"copy", {{"text", formatNumber(*v)}}, "cmdResult", formatNumber(*v), "system"};
  // units: "5 km in mi", "72 f", "10 кг в фунтах"
  if (const auto c = convert(raw)) {
    const double rounded = std::round(c->value * 100) / 100;
    out << Command{"copy", {{"text", formatNumber(rounded)}, {"unit", c->to}, {"input", formatNumber(c->input)}, {"fromUnit", c->from}},
                   "cmdConverted", formatNumber(rounded), "system"};
  }

  static const QStringList timerWords{"таймер", "timer", "t"};
  if (timerWords.contains(head) && !rest.isEmpty())
    if (const int s = duration(rest); s > 0) {
      const QString shown = s >= 3600 ? QString("%1:%2:%3").arg(s / 3600).arg(s % 3600 / 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'))
                                      : QString("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QChar('0'));
      out << Command{"timer", {{"seconds", s}}, "cmdTimer", shown, "clock"};
    }

  static const QStringList alarmWords{"будильник", "alarm", "разбуди", "wake"};
  if (alarmWords.contains(head) && !rest.isEmpty()) {
    auto time = rest;
    time.remove(QRegularExpression("^(в|at|на)\\s+"));
    static const QRegularExpression hm("^(\\d{1,2})[:.]?(\\d{2})$");
    if (const auto m = hm.match(time); m.hasMatch() && m.captured(1).toInt() < 24 && m.captured(2).toInt() < 60) {
      const auto shown = QString("%1:%2").arg(m.captured(1).toInt(), 2, 10, QChar('0')).arg(m.captured(2));
      out << Command{"alarm", {{"time", shown}}, "cmdAlarm", shown, "clock"};
    }
  }

  // the radios: a name and on / off, or the name alone (a toggle)
  static const QList<std::pair<QStringList, QString>> radios{
      {{"wifi", "wi-fi", "вайфай", "вифи", "wlan"}, "wifi"},
      {{"bluetooth", "bt", "блютуз", "блютус"}, "bluetooth"},
      {{"data", "данные", "интернет", "mobile"}, "data"}};
  for (const auto &[names, id] : radios) {
    if (!names.contains(head) || words.size() > 2) continue;
    const auto state = words.size() == 2 ? onOff(words[1]) : std::nullopt;
    if (words.size() == 2 && !state) continue;
    QVariantMap args{{"radio", id}};
    if (state) args["on"] = *state;
    out << Command{"radio", args, state ? (*state ? "cmdRadioOn" : "cmdRadioOff") : "cmdRadioToggle", id == "wifi" ? "Wi-Fi" : id == "bluetooth" ? "Bluetooth" : "", id == "data" ? "sim" : id};
  }
  if (QStringList{"полет", "airplane", "авиа", "авиарежим", "flight"}.contains(text))
    out << Command{"airplane", {}, "cmdAirplane", {}, "airplane"};
  if (QStringList{"dnd", "не беспокоить", "тишина", "do not disturb"}.contains(text))
    out << Command{"dnd", {}, "cmdDnd", {}, "moon"};
  static const QList<std::pair<QStringList, QString>> ringers{
      {{"звук", "sound", "громко"}, "sound"}, {{"вибро", "вибрация", "vibrate"}, "vibrate"}, {{"без звука", "silent", "беззвука"}, "silent"}};
  for (const auto &[names, mode] : ringers)
    if (names.contains(text)) out << Command{"ringer", {{"mode", mode}}, "cmdRinger", mode, "audio"};
  static const QList<std::pair<QStringList, QString>> modes{
      {{"calm", "спокойный", "спокойно"}, "calm"}, {{"standard", "стандарт", "обычный"}, "standard"},
      {{"overdrive", "овердрайв"}, "overdrive"}, {{"night ops", "nightops", "ночь", "ночной", "night"}, "nightops"}};
  for (const auto &[names, mode] : modes)
    if (names.contains(text)) out << Command{"intensity", {{"mode", mode}}, "cmdIntensity", mode, mode == "nightops" ? "night" : "controls"};
  if (QStringList{"lock", "блок", "заблокировать", "блокировка"}.contains(text))
    out << Command{"lock", {}, "cmdLock", {}, "lock"};
  if (QStringList{"скрин", "скриншот", "screenshot", "снимок"}.contains(text))
    out << Command{"screenshot", {}, "cmdScreenshot", {}, "capture"};

  // a call / a message: a number as typed, or the people whose name matches
  static const QStringList callWords{"позвонить", "звонок", "call", "набрать", "звони"}, smsWords{"смс", "sms", "написать", "text", "сообщение"};
  const bool calling = callWords.contains(head), texting = smsWords.contains(head);
  if ((calling || texting) && !rest.isEmpty()) {
    const auto who = texting ? words.value(1) : rest;
    const auto draft = texting ? words.mid(2).join(' ') : QString();
    static const QRegularExpression number("^\\+?[0-9 ()\\-]{3,}$");
    QList<Person> targets;
    if (number.match(who).hasMatch()) targets << Person{QString(), QString(who).remove(QRegularExpression("[ ()\\-]"))};
    else if (people) targets = people(who).mid(0, 3);
    for (const auto &p : targets) {
      const auto label = p.name.isEmpty() ? p.number : p.name + " · " + p.number;
      out << Command{calling ? "call" : "sms", {{"number", p.number}, {"text", draft}}, calling ? "cmdCall" : "cmdSms", label, calling ? "phone" : "messages"};
    }
  }

  static const QStringList settingsWords{"настройки", "settings", "настройка"};
  if (settingsWords.contains(head))
    out << Command{"settings", {{"search", rest}}, rest.isEmpty() ? "cmdSettings" : "cmdSettingsFind", rest, "settings"};
  return out;
}

}
