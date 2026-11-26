#include "apptheme.h"
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

// Other applications' theme files: one managed block (shared with titan-theme), the user's
// own CSS and unrelated INI keys kept. Writes into a temporary directory only.
class AppThemeTest : public QObject {
  Q_OBJECT
  static QByteArray read(const QString &path) { QFile f(path); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }
private Q_SLOTS:
  void managedBlockReplacesTitans() {
    const QVariantMap amber{{"bg", "#0e0b06"}, {"accent", "#efb84d"}, {"ink", "#eee1c7"}};
    const QByteArray titan = "/* titan-theme: начало — блок пишет titan-theme, правки внутри будут перезаписаны */\n"
                             "@define-color accent_color #409cff;\n/* titan-theme: конец */\n\n"
                             "button { padding: 3px; }\n";
    const auto merged = apptheme::replaceBlock(titan, apptheme::gtkBlock(amber));
    QVERIFY(merged.contains("@define-color accent_color #efb84d;"));
    QVERIFY(!merged.contains("#409cff"));
    QVERIFY(merged.endsWith("button { padding: 3px; }\n"));            // the user's CSS stays
    QCOMPARE(merged.count("titan-theme: конец"), 1);
    QCOMPARE(apptheme::replaceBlock(merged, apptheme::gtkBlock(amber)), merged);   // idempotent
  }
  void iniMergeKeepsOtherKeys() {
    const QByteArray old = "[General]\nfont=Old\nshadeSortColumn=true\n\n[Icons]\nTheme=breeze\n";
    const auto merged = QString::fromUtf8(apptheme::mergeIni(old, {{"General", {{"font", "New"}}}, {"KDE", {{"widgetStyle", "Fusion"}}}}));
    QVERIFY(merged.contains("font=New\n"));
    QVERIFY(!merged.contains("font=Old"));
    QVERIFY(merged.contains("shadeSortColumn=true"));
    QVERIFY(merged.contains("[Icons]\nTheme=breeze"));
    QVERIFY(merged.contains("[KDE]\nwidgetStyle=Fusion"));
  }
  void writesTheFiles() {
    QTemporaryDir home;
    QFile css(home.filePath("gtk-4.0/gtk.css"));
    QDir().mkpath(home.filePath("gtk-4.0"));
    QVERIFY(css.open(QIODevice::WriteOnly)); css.write("label { color: red; }\n"); css.close();
    apptheme::apply({{"bg", "#080c07"}, {"accent", "#c1e77b"}}, 1.0, true, home.path());
    QVERIFY(read(home.filePath("gtk-4.0/gtk.css")).contains("@define-color window_bg_color #080c07;"));
    QVERIFY(read(home.filePath("gtk-4.0/gtk.css")).contains("label { color: red; }"));
    QVERIFY(read(home.filePath("gtk-3.0/settings.ini")).contains("gtk-theme-name=Adwaita-dark"));
    QVERIFY(read(home.filePath("kdeglobals")).contains("ColorScheme=Titan"));
    QVERIFY(read(home.filePath("qt6ct/colors/titan.conf")).contains("active_colors=#ff"));
  }
};

QTEST_GUILESS_MAIN(AppThemeTest)
#include "apptheme_test.moc"
