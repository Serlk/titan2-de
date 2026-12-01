#pragma once
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

// Looks: whole themes a person picks by name ("Everyday", "Sunlight", "Night", "Terminal" …).
// A look bundles the four independent axes of the shell's appearance —
//   form (style: hardline, raster, relay, studio, paper),
//   light (palette: amber, phosphor, red, graphite, paper, contrast),
//   character (intensity: calm, standard, overdrive, nightops; texture, motion),
//   words (vocabulary: field or plain, plus the look's own labels for any string) —
// and its own heading style (case, decoration, letter spacing), color overrides and wallpaper.
//
// Built-in looks come from :/themes/looks.json; a person's own looks are JSON files in
// $XDG_CONFIG_HOME/<app>/looks/<id>.json (data only, never code). Every look can be made one's
// own: changes to a built-in look (its labels, captions, colors, wallpaper …) are kept beside it
// as an overlay (looks/builtin/<id>.json) and "reset" drops them. A look travels as one .fstheme file: the same JSON
// with the wallpaper embedded (base64), so it can be passed to someone else.
class Looks : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Looks")
  Q_PROPERTY(QVariantList all READ all NOTIFY changed)
public:
  explicit Looks(QObject *parent = nullptr, const QString &directory = {});
  static const QStringList styles, palettes, vocabularies, headingCases, headingDecors, treatments;

  QVariantList all() const;                       // built-ins, then own looks: summaries for cards
  // a look as it is now: a built-in one with the person's changes to it (its overlay)
  Q_INVOKABLE QVariantMap get(const QString &id) const;
  QVariantMap original(const QString &id) const;   // a built-in look as shipped
  Q_INVOKABLE bool builtin(const QString &id) const;
  // a built-in look the person changed (labels, captions, colors, wallpaper, any axis)
  Q_INVOKABLE bool modified(const QString &id) const;
  // keeps a look as it is now: an own look's file, a built-in look's overlay
  bool store(const QString &id, const QVariantMap &look);
  bool wallpaperShared(const QString &path, const QString &exceptId) const;
  Q_INVOKABLE bool resetBuiltin(const QString &id);
  bool exists(const QString &id) const { return !get(id).isEmpty(); }
  // stores an own look (a built-in id is refused); returns the id (new one when id is empty)
  QString save(QVariantMap look);
  Q_INVOKABLE bool remove(const QString &id);
  // a copy of any look as an own one, named
  Q_INVOKABLE QString duplicate(const QString &id, const QString &name);
  Q_INVOKABLE bool rename(const QString &id, const QString &name);
  // one file: the look, its wallpaper embedded; import gives the new own look's id or ""
  Q_INVOKABLE bool exportTo(const QString &id, const QString &path) const;
  Q_INVOKABLE QString importFrom(const QString &path);

  // a look as stored, every field checked; unknown or broken values fall back
  static QVariantMap sanitize(const QVariantMap &look);
  // "Everyday" etc. in the language, a user look's own name otherwise
  static QString nameOf(const QVariantMap &look, const QString &language);
  QString directory() const { return m_directory; }
  QString wallpaperDirectory() const { return m_directory + "/wallpapers"; }
  void setLanguage(const QString &language) { m_language = language; Q_EMIT changed(); }
Q_SIGNALS:
  void changed();

private:
  QString fileOf(const QString &id) const;
  QString overlayOf(const QString &id) const;
  QString freeId(const QString &name) const;
  QList<QVariantMap> m_builtin;
  QString m_directory, m_language = "en";
};
