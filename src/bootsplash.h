#pragma once
#include <QImage>
#include <QString>
#include <QVariantMap>

// The look carried to the boot: a Plymouth script theme (most distributions) and an SVG logo for
// pbsplash (postmarketOS), both in the look's colors, with a README naming the commands that
// install them (they need root: the shell writes the files, a person installs them).
namespace bootsplash {
QString svgLogo(const QVariantMap &theme, const QString &title);
bool write(const QVariantMap &theme, const QString &title, const QString &directory);
}
