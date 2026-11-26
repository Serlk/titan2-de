#pragma once
#include <QString>
#include <QVariantMap>

// One file with everything that makes this phone the person's: the shell's settings (looks,
// favorites, panel, adaptive rules), the Titan components' settings (~/.config/titan: lock,
// power, notifications, phone, alarms, keyboard), the looks with their wallpapers, the notes
// and the address book. Restoring writes them back (only under those folders) and the shell
// restarts to read them. The PIN hash and passwords of networks are never included.
namespace backup {
struct Roots {
  QString titanConfig;   // ~/.config/titan
  QString appConfig;     // the shell's config folder (looks, themes)
  QString appData;       // the shell's data folder (notes)
  QString contacts;      // the vCard address book
};
Roots defaultRoots();
// the bundle as JSON: {format, version, created, settings, files: {"root:relative": base64}}
QVariantMap collect(const QVariantMap &settings, const Roots &roots);
bool write(const QVariantMap &bundle, const QString &path);
QVariantMap read(const QString &path);
// files restored (a path outside the roots or with ".." is skipped); -1 for an invalid bundle
int restore(const QVariantMap &bundle, const Roots &roots, QVariantMap *settings);
}
