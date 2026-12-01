// The icon theme for programs' icons: without a platform theme Qt knows none. The desktop's
// (GNOME's setting, as GTK programs do), else Adwaita, then hicolor. The shell and the settings
// program both.
#pragma once
#include <QIcon>
#include <QString>
#include <gio/gio.h>

inline void useDesktopIconTheme() {
  // Program icons come from the icon theme; without a platform theme Qt knows none.
  // Use the desktop's (GNOME's setting, as GTK programs do), else Adwaita, then hicolor.
  if (QIcon::themeName().isEmpty() || QIcon::themeName() == "hicolor") {
    QString theme = "Adwaita";
    if (auto *source = g_settings_schema_source_get_default())
      if (auto *schema = g_settings_schema_source_lookup(source, "org.gnome.desktop.interface", TRUE)) {
        auto *settings = g_settings_new_full(schema, nullptr, nullptr);
        char *name = g_settings_get_string(settings, "icon-theme");
        if (name && *name) theme = QString::fromUtf8(name);
        g_free(name);
        g_object_unref(settings);
        g_settings_schema_unref(schema);
      }
    QIcon::setThemeName(theme);
  }
  QIcon::setFallbackThemeName("hicolor");
}
