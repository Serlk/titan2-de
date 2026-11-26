#include "apptheme.h"
#include <QColor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <gio/gio.h>

namespace apptheme {
namespace {
// titan-theme's markers: one managed block, owned by whichever shell applied last
const QByteArray kBegin = "/* titan-theme: начало — блок пишет titan-theme, правки внутри будут перезаписаны */";
const QByteArray kEnd = "/* titan-theme: конец */";
const QString kFont = "DejaVu Sans";

QString color(const QVariantMap &theme, const char *key, const char *fallback) {
  const QColor c(theme.value(key, fallback).toString());
  return (c.isValid() ? c : QColor(fallback)).name();
}
QString rgb(const QString &hex) {
  const QColor c(hex);
  return QString("%1,%2,%3").arg(c.red()).arg(c.green()).arg(c.blue());
}
void writeChanged(const QString &path, const QByteArray &bytes) {
  QFile old(path);
  if (old.open(QIODevice::ReadOnly) && old.readAll() == bytes) return;
  QDir().mkpath(QFileInfo(path).absolutePath());
  QSaveFile out(path);
  if (out.open(QIODevice::WriteOnly)) { out.write(bytes); out.commit(); }
}
QByteArray read(const QString &path) {
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
} // namespace

QByteArray gtkBlock(const QVariantMap &t) {
  const auto bg = color(t, "bg", "#080c07"), surface = color(t, "surface", "#161e10"), ink = color(t, "ink", "#e1e9cd");
  const auto accent = color(t, "accent", "#c1e77b"), onAccent = color(t, "onSelected", "#101507");
  const auto danger = color(t, "danger", "#f19c81"), line = color(t, "line", "#53643a"), muted = color(t, "muted", "#a6b293");
  const QList<QPair<QString, QString>> named{
      {"window_bg_color", bg}, {"window_fg_color", ink}, {"view_bg_color", surface}, {"view_fg_color", ink},
      {"headerbar_bg_color", surface}, {"headerbar_fg_color", ink}, {"headerbar_backdrop_color", surface},
      {"sidebar_bg_color", surface}, {"sidebar_fg_color", ink}, {"card_bg_color", surface}, {"card_fg_color", ink},
      {"popover_bg_color", bg}, {"popover_fg_color", ink}, {"dialog_bg_color", surface}, {"dialog_fg_color", ink},
      {"thumbnail_bg_color", surface}, {"thumbnail_fg_color", ink},
      {"accent_bg_color", accent}, {"accent_fg_color", onAccent}, {"accent_color", accent},
      {"destructive_bg_color", danger}, {"destructive_fg_color", bg}, {"destructive_color", danger},
      {"success_color", accent}, {"warning_color", muted}, {"error_color", danger},
      // GTK 3 Adwaita
      {"theme_bg_color", bg}, {"theme_fg_color", ink}, {"theme_base_color", surface}, {"theme_text_color", ink},
      {"theme_selected_bg_color", accent}, {"theme_selected_fg_color", onAccent}, {"borders", line}};
  QByteArray out = kBegin + '\n';
  for (const auto &[key, value] : named) out += "@define-color " + key.toUtf8() + ' ' + value.toUtf8() + ";\n";
  out += ":root {\n";
  for (const auto &[key, value] : named)
    if (!key.startsWith("theme_") && key != "borders")
      out += "  --" + QString(key).replace('_', '-').toUtf8() + ": " + value.toUtf8() + ";\n";
  out += "}\n" + kEnd + '\n';
  return out;
}

QByteArray replaceBlock(const QByteArray &old, const QByteArray &block) {
  QByteArray rest = old;
  const auto begin = rest.indexOf(kBegin);
  const auto end = begin >= 0 ? rest.indexOf(kEnd, begin) : -1;
  if (begin >= 0 && end >= 0) {
    auto stop = end + kEnd.size();
    if (stop < rest.size() && rest[stop] == '\n') ++stop;
    rest.remove(begin, stop - begin);
  }
  while (rest.startsWith('\n')) rest.remove(0, 1);
  return rest.isEmpty() ? block : block + '\n' + rest;
}

// Set keys of INI groups, keeping everything else in the file (kdeglobals is shared)
QByteArray mergeIni(const QByteArray &old, const QMap<QString, QVariantMap> &groups) {
  auto remaining = groups;
  QByteArray result;
  QString section;
  auto flush = [&] {
    const auto values = remaining.take(section);
    for (auto it = values.cbegin(); it != values.cend(); ++it)
      result += it.key().toUtf8() + '=' + it.value().toString().toUtf8() + '\n';
  };
  auto lines = old.split('\n');
  if (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
  for (const auto &line : lines) {
    const auto trimmed = line.trimmed();
    if (trimmed.startsWith('[') && trimmed.endsWith(']')) {
      flush();
      section = QString::fromUtf8(trimmed.mid(1, trimmed.size() - 2));
    }
    const auto eq = trimmed.indexOf('=');
    const auto key = eq > 0 ? QString::fromUtf8(trimmed.left(eq)) : QString();
    if (eq > 0 && groups.value(section).contains(key)) {
      if (remaining.value(section).contains(key))
        result += key.toUtf8() + '=' + remaining[section].take(key).toString().toUtf8() + '\n';
    } else
      result += line + '\n';
  }
  flush();
  for (auto it = remaining.cbegin(); it != remaining.cend(); ++it) {
    if (it.value().isEmpty()) continue;
    result += "\n[" + it.key().toUtf8() + "]\n";
    for (auto v = it.value().cbegin(); v != it.value().cend(); ++v)
      result += v.key().toUtf8() + '=' + v.value().toString().toUtf8() + '\n';
  }
  return result;
}

void apply(const QVariantMap &t, qreal textScale, bool animations, const QString &configHome) {
  const auto base = configHome.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) : configHome;
  const auto block = gtkBlock(t);
  const auto size = QString::number(qRound(11 * textScale * 10) / 10.);
  const bool light = t.value("light").toBool();   // the paper palette: applications go light too
  for (const auto *version : {"gtk-3.0", "gtk-4.0"}) {
    const auto dir = base + '/' + version;
    writeChanged(dir + "/gtk.css", replaceBlock(read(dir + "/gtk.css"), block));
    const bool gtk3 = QByteArray(version) == "gtk-3.0";
    writeChanged(dir + "/settings.ini",
                 mergeIni(read(dir + "/settings.ini"),
                          {{"Settings", {{"gtk-theme-name", gtk3 && !light ? "Adwaita-dark" : "Adwaita"},
                                         {"gtk-application-prefer-dark-theme", light ? 0 : 1},
                                         {"gtk-font-name", kFont + ' ' + size},
                                         {"gtk-enable-animations", animations ? 1 : 0}}}}));
  }
  // libadwaita follows the GNOME color scheme (dark, or light for a light palette)
  if (auto *source = g_settings_schema_source_get_default()) {
    if (auto *schema = g_settings_schema_source_lookup(source, "org.gnome.desktop.interface", TRUE)) {
      auto *settings = g_settings_new_full(schema, nullptr, nullptr);
      if (g_settings_schema_has_key(schema, "color-scheme")) g_settings_set_string(settings, "color-scheme", light ? "prefer-light" : "prefer-dark");
      g_settings_sync();
      g_object_unref(settings);
      g_settings_schema_unref(schema);
    }
  }
  // Qt: KDE color groups (plasma-integration) and the qt6ct/qt5ct palette
  const auto bg = color(t, "bg", "#080c07"), surface = color(t, "surface", "#161e10"), ink = color(t, "ink", "#e1e9cd");
  const auto accent = color(t, "accent", "#c1e77b"), onAccent = color(t, "onSelected", "#101507");
  const auto muted = color(t, "muted", "#a6b293"), danger = color(t, "danger", "#f19c81");
  const auto lineColor = color(t, "line", "#53643a");
  QMap<QString, QVariantMap> groups;
  for (const auto *group : {"Window", "View", "Button", "Tooltip", "Complementary", "Header", "Selection"}) {
    const bool selection = QByteArray(group) == "Selection";
    groups[QString("Colors:") + group] = {
        {"BackgroundNormal", rgb(selection ? accent : QByteArray(group) == "Window" ? bg : surface)},
        {"BackgroundAlternate", rgb(surface)}, {"ForegroundNormal", rgb(selection ? onAccent : ink)},
        {"ForegroundInactive", rgb(muted)}, {"DecorationFocus", rgb(accent)}, {"DecorationHover", rgb(accent)},
        {"ForegroundNegative", rgb(danger)}, {"ForegroundPositive", rgb(accent)}, {"ForegroundLink", rgb(accent)}};
  }
  const auto font = QString("%1,%2,-1,5,400,0,0,0,0,0").arg(kFont, size);
  groups["General"] = {{"ColorScheme", "Titan"}, {"AccentColor", rgb(accent)}, {"font", font}, {"menuFont", font},
                       {"toolBarFont", font}, {"smallestReadableFont", font}};
  groups["KDE"] = {{"widgetStyle", "Fusion"}, {"AnimationDurationFactor", animations ? 1 : 0}};
  writeChanged(base + "/kdeglobals", mergeIni(read(base + "/kdeglobals"), groups));
  // QPalette roles: WindowText Button Light Midlight Dark Mid Text BrightText ButtonText Base Window
  // Shadow Highlight HighlightedText Link LinkVisited AlternateBase NoRole ToolTipBase ToolTipText PlaceholderText
  const QStringList roles{ink, surface, surface, surface, bg, lineColor, ink, ink, ink, surface, bg,
                          light ? lineColor : QString("#000000"), accent, onAccent, accent, accent, bg, bg, surface, ink, muted};
  QStringList argb;
  for (const auto &r : roles) argb << QColor(r).name(QColor::HexArgb);
  for (const auto *tool : {"qt6ct", "qt5ct"}) {
    const auto colors = base + '/' + tool + "/colors/titan.conf";
    const auto palette = argb.join(", ").toUtf8();
    writeChanged(colors, "[ColorScheme]\nactive_colors=" + palette + "\ndisabled_colors=" + palette + "\ninactive_colors=" + palette + '\n');
    const auto conf = base + '/' + tool + '/' + tool + ".conf";
    writeChanged(conf, mergeIni(read(conf), {{"Appearance", {{"custom_palette", "true"}, {"color_scheme_path", colors},
                                                              {"style", "Fusion"}}}}));
  }
  for (const int change : {0, 1, 2, 4}) {   // running KDE/Qt applications reread kdeglobals
    auto message = QDBusMessage::createSignal("/KGlobalSettings", "org.kde.KGlobalSettings", "notifyChange");
    message << change << 0;
    QDBusConnection::sessionBus().send(message);
  }
}
} // namespace apptheme
