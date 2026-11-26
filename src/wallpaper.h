#pragma once
#include <QColor>
#include <QImage>
#include <QString>

// A photo made part of the theme: treated in the palette's colors once (on the CPU, cached as
// a PNG), so the shell, its panel and the lock screen show a still image — no shader runs for
// it at rest. Treatments:
//   duotone  — the photo's light and shade mapped from the background to the accent;
//   dither   — two inks through a 4 × 4 ordered (Bayer) dither, as an old terminal would print it;
//   halftone — accent dots on the background, larger where the photo is darker (lighter on
//              a light palette);
//   photo    — the photo's own colors, faded toward the background so text stays readable.
// strength 0…1: how much of the picture shows through.
namespace wallpaper {

QImage treat(const QImage &source, const QSize &size, const QString &treatment,
             const QColor &background, const QColor &ink, double strength);
// The photo's most characteristic color, adjusted until it reads on the background
// (contrast ≥ 4.5 : 1); invalid for a grey photo.
QColor accentOf(const QImage &source, const QColor &background);
double contrast(const QColor &a, const QColor &b);
// treat() through a cache directory: the PNG's path, or "" when the photo cannot be read
QString render(const QString &path, const QSize &size, const QString &treatment, const QColor &background,
               const QColor &ink, double strength, const QString &cacheDirectory);

}
