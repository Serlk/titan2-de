// What the lock screen and the settings share about authentication, without PAM itself
// (LOCK-AUTH-spec.md): the protection the person chose, the PAM services, the lines of the
// PAM helper process, the Titan letter digits and fprintd's texts in the shell's language.
// The secret itself is checked only by PAM, in a helper process (field-signal-lock --pam-helper).
#pragma once
#include <QDir>
#include <QFileInfo>
#include <QList>
#include <QUrl>
#include <algorithm>
#include <QFile>
#include <QMap>
#include <QRegularExpression>
#include <QString>

namespace lockproto {

// the lock screen's own picture from org.gnome.desktop.screensaver picture-uri: only a value the
// person set (GNOME's default there is an animated .xml set), a file:// URI of a picture that is
// there; "" means the look's own wallpaper
inline QString ownLockPicture(const QString &uri, bool setByPerson) {
  if (!setByPerson || !uri.startsWith("file://")) return {};
  const QFileInfo file(QUrl(uri).toLocalFile());
  static const QStringList pictures{"png", "jpg", "jpeg", "webp"};
  return file.isFile() && pictures.contains(file.suffix().toLower()) ? file.absoluteFilePath() : QString();
}

inline QString configPath() {
  return qEnvironmentVariable("XDG_CONFIG_HOME", QDir::homePath() + "/.config") + "/titan/lock.toml";
}

// none | pin | password. A PIN is the account password made of digits (checked by PAM);
// legacyPin: an old scrypt hash is still in lock.toml — the PIN must be set again (§2).
struct Protection {
  QString method = "none";
  bool legacyPin = false;
};

inline Protection loadProtection(const QString &path = configPath()) {
  Protection out;
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return out;
  QMap<QString, QString> v;
  for (const auto &line : QString::fromUtf8(f.readAll()).split('\n')) {
    const int eq = line.indexOf('=');
    if (eq < 0 || line.trimmed().startsWith('#')) continue;
    auto value = line.mid(eq + 1).trimmed();
    if (value.startsWith('"') && value.endsWith('"') && value.size() >= 2) value = value.mid(1, value.size() - 2);
    v.insert(line.left(eq).trimmed(), value);
  }
  out.method = v.value("method", "none");
  if (out.method != "pin" && out.method != "password") out.method = "none";
  out.legacyPin = out.method == "pin" && !v.value("pin_hash").isEmpty();
  return out;
}

inline bool validPin(const QString &pin) {
  static const QRegularExpression digits("^[0-9]{4,12}$");
  return digits.match(pin).hasMatch();
}

// Titan 2 letters carry the digits (W E R / S D F / X C V = 1–9, Q = 0): a PIN without alt
inline char titanDigit(uint c) {
  static const char *letters = "qwersdfxcv";
  if (c >= '0' && c <= '9') return char(c);
  if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
  for (int i = 0; i < 10; ++i)
    if (letters[i] == char(c) && c < 128) return char('0' + i);
  return 0;
}

// The PAM services: the PIN / password (titan-lock, else ours, else login), the fingerprint
// (only when the system installed it), the change of the account password
inline QString pamDirectory() { return qEnvironmentVariable("FIELD_SIGNAL_PAM_DIR", "/etc/pam.d"); }
inline QString authService() {
  for (const char *name : {"titan-lock", "field-signal-lock", "login"})
    if (QFile::exists(pamDirectory() + '/' + name)) return name;
  return {};
}
inline QString fingerprintService() {
  return QFile::exists(pamDirectory() + "/titan-lock-fingerprint") ? QStringLiteral("titan-lock-fingerprint") : QString();
}
// the change itself is the setuid passwd's (its PAM service "passwd" does the work)
inline QString passwordService() {
  const auto program = qEnvironmentVariable("FIELD_SIGNAL_PASSWD", "/usr/bin/passwd");
  return QFile::exists(pamDirectory() + "/passwd") && QFile::exists(program) ? QStringLiteral("passwd") : QString();
}

// The helper speaks one line per event on stdout:
//   prompt               — PAM asked for the secret (faillock's pause refuses before asking)
//   info <TAB> text      — PAM_TEXT_INFO, shown as it is
//   error <TAB> text     — PAM_ERROR_MSG (faillock's pause, a weak password …)
//   result <TAB> code <TAB> pam_strerror
constexpr int Success = 0, AuthErr = 7, AuthInfoUnavail = 9, MaxTries = 11, Killed = -1;
struct Event {
  QString kind;   // info | error | result | ""
  QString text;
  int code = Killed;
};
inline Event parseLine(const QByteArray &raw) {
  const auto line = QString::fromUtf8(raw).trimmed();
  const auto parts = line.split('\t');
  if (parts.size() >= 2 && (parts[0] == "info" || parts[0] == "error")) return {parts[0], parts.mid(1).join('\t'), Killed};
  if (parts[0] == "prompt") return {"prompt", {}, Killed};
  if (parts.size() >= 2 && parts[0] == "result") {
    bool ok = false;
    const int code = parts[1].toInt(&ok);
    if (ok) return {"result", parts.value(2), code};
  }
  return {};
}

// pam_chauthtok asks for the current password first (pam_unix: "Current password:" /
// "(current) UNIX password:"), then the new one twice
inline bool asksCurrent(const QString &prompt) {
  const auto p = prompt.toLower();
  return p.contains("current") || p.contains("old ") || p.contains("текущ") || p.contains("стар");
}

// fprintd's messages through pam_fprintd, as kscreenlocker does it: the known ones translated,
// anything else as it is
inline QString fingerprintText(const QString &message, bool russian) {
  const auto m = message.toLower();
  struct Known { const char *match, *en, *ru; };
  static const Known known[] = {
      {"place your", "Touch the fingerprint sensor", "Приложите палец к сканеру"},
      {"swipe your", "Swipe your finger across the sensor", "Проведите пальцем по сканеру"},
      {"failed to match", "Not recognized. Try again", "Не распознано. Попробуйте ещё раз"},
      {"no match", "Not recognized. Try again", "Не распознано. Попробуйте ещё раз"},
      {"too short", "Too quick. Try again", "Слишком быстро. Ещё раз"},
      {"not centered", "Center your finger on the sensor", "Приложите палец по центру"},
      {"center your finger", "Center your finger on the sensor", "Приложите палец по центру"},
      {"remove your finger", "Lift your finger and try again", "Уберите палец и приложите снова"},
      {"retry", "Try again", "Ещё раз"},
      {"timed out", "Fingerprint timed out", "Время ожидания отпечатка вышло"},
      {"verification timed out", "Fingerprint timed out", "Время ожидания отпечатка вышло"},
      {"unknown error", "Fingerprint error", "Ошибка сканера"},
      {"disconnected", "The sensor was disconnected", "Сканер отключился"},
  };
  for (const auto &k : known)
    if (m.contains(k.match)) return QString::fromUtf8(russian ? k.ru : k.en);
  return message;
}

// PAM's own words, by their templates (LOCK-AUTH-spec §8): faillock's pause in whole minutes,
// passwd's result and pam_t2fp's word on the sensor's PIN; anything else as it is
inline QString pamText(const QString &message, bool russian) {
  if (!russian) return message;
  QString out = message;
  static const QRegularExpression locked("The account is locked due to (\\d+) failed logins?\\.?"),
      left("\\((\\d+) minutes? left to unlock\\)");
  out.replace(locked, QStringLiteral("Слишком много неверных попыток (\\1)."));
  out.replace(left, QStringLiteral("Снова через \\1 мин."));
  struct Known { const char *en, *ru; };
  static const Known known[] = {
      {"Fingerprint PIN set to the new password.", "PIN отпечатка задан новым паролем."},
      {"Fingerprint PIN changed with the password.", "PIN отпечатка изменён вместе с паролем."},
      {"The fingerprint PIN is the new password already.", "PIN отпечатка уже совпадает с новым паролем."},
      {"Fingerprint PIN replaced by the new password", "PIN отпечатка заменён новым паролем"},
      {"The fingerprint PIN was not changed:", "PIN отпечатка не изменён:"},
      {"passwd: password updated successfully", "Пароль изменён."},
      {"passwd: password changed.", "Пароль изменён."},
      {"passwd: password unchanged", "Пароль не изменён."},
      {"passwd: Authentication failure", "Неверный текущий PIN или пароль."},
      {"passwd: Authentication token manipulation error", "Пароль не удалось изменить."},
      {"Sorry, passwords do not match.", "PIN-коды не совпадают."},
      {"BAD PASSWORD:", "Слабый пароль:"},
  };
  for (const auto &k : known) out.replace(QString::fromUtf8(k.en), QString::fromUtf8(k.ru));
  return out;
}
// how long faillock's pause still is, from its text: whole minutes ("1 minute" may be 30 s);
// 0 — the text names no pause
inline int pauseSeconds(const QString &message) {
  static const QRegularExpression left("\\((\\d+) minutes? left to unlock\\)");
  const auto m = left.match(message);
  if (!m.hasMatch()) return message.contains("account is locked", Qt::CaseInsensitive) ? 30 : 0;
  const int minutes = m.captured(1).toInt();
  return minutes <= 1 ? 30 : (minutes - 1) * 60;   // re-enabled early is harmless: PAM refuses again
}

// fprintd's finger names, as Android names them
inline QString fingerName(const QString &finger, bool russian) {
  static const QMap<QString, QPair<const char *, const char *>> names{
      {"right-thumb", {"Right thumb", "Правый большой"}}, {"right-index-finger", {"Right index", "Правый указательный"}},
      {"right-middle-finger", {"Right middle", "Правый средний"}}, {"right-ring-finger", {"Right ring", "Правый безымянный"}},
      {"right-little-finger", {"Right little", "Правый мизинец"}}, {"left-thumb", {"Left thumb", "Левый большой"}},
      {"left-index-finger", {"Left index", "Левый указательный"}}, {"left-middle-finger", {"Left middle", "Левый средний"}},
      {"left-ring-finger", {"Left ring", "Левый безымянный"}}, {"left-little-finger", {"Left little", "Левый мизинец"}}};
  const auto it = names.constFind(finger);
  return it == names.cend() ? finger : QString::fromUtf8(russian ? it->second : it->first);
}
inline const QStringList &fingers() {
  static const QStringList all{"right-index-finger", "right-thumb", "right-middle-finger", "right-ring-finger", "right-little-finger",
                               "left-index-finger", "left-thumb", "left-middle-finger", "left-ring-finger", "left-little-finger"};
  return all;
}

// ---------------------------------------------------------------- the unlock: idle, then the PIN
// How the PIN is typed (Settings → Security; QSettings "lock/pinInput"): the keyboard only (a
// swipe shows just the field), the screen only (an on-screen keypad; the keys do not type), or both.
inline QString pinInputMode(const QString &stored) {
  return stored == "keyboard" || stored == "screen" ? stored : QStringLiteral("both");
}
inline bool keypadShown(const QString &mode) { return mode != "keyboard"; }
inline bool keysType(const QString &mode) { return mode != "screen"; }
// the swipe up: how far, 0..1 of the way (a quarter of the height reveals)
inline double swipeProgress(double up, double height) { return height <= 0 ? 0 : std::clamp(up / (height * 0.25), 0.0, 1.0); }
inline bool swipeReveals(double up, double height, double velocityUp) {
  return swipeProgress(up, height) >= 1.0 || (velocityUp > 900 && up > height * 0.08);
}
// The glitch under the moving lock: a few torn bands — never more than four, never louder than a
// third — by how far it moved; none without motion. seed: the frame (the tears move).
struct Band { double y, height, shift, alpha; };
inline QList<Band> glitchBands(double progress, int seed, double width, double height, bool motion = true, bool quiet = false) {
  QList<Band> bands;
  if (!motion || progress <= 0.02 || width <= 0 || height <= 0) return bands;
  const int count = quiet ? 1 : std::min(4, 1 + int(progress * 4));
  quint32 r = quint32(seed) * 2654435761u + 0x9e3779b9u;
  auto next = [&r] { r ^= r << 13; r ^= r >> 17; r ^= r << 5; return (r % 10000) / 10000.0; };
  for (int i = 0; i < count; ++i) {
    const double y = next() * height;
    const double h = height * (0.006 + next() * 0.03);
    const double shift = (next() - 0.5) * width * 0.12 * progress;
    const double alpha = std::min(0.33, (quiet ? 0.12 : 0.18 + next() * 0.15) * progress);
    bands << Band{y, h, shift, alpha};
  }
  return bands;
}
}  // namespace lockproto
