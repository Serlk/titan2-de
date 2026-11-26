#pragma once
#include <QByteArray>
#include <QMap>
#include <QString>
#include <QVariantMap>

// Other applications in the shell's palette (as titan-theme's apply does): the GTK 3/4 and
// libadwaita named colors in a managed block of gtk.css (titan-theme's own markers, so
// whichever shell runs owns the one block), settings.ini, the GNOME color scheme, KDE's
// kdeglobals for Qt and the qt6ct/qt5ct palette.
namespace apptheme {
// theme: the shell's tokens (bg, surface, ink, muted, accent, line, selected, onSelected, danger)
void apply(const QVariantMap &theme, qreal textScale, bool animations, const QString &configHome = {});
QByteArray gtkBlock(const QVariantMap &theme);
QByteArray replaceBlock(const QByteArray &old, const QByteArray &block);
QByteArray mergeIni(const QByteArray &old, const QMap<QString, QVariantMap> &groups);
} // namespace apptheme
