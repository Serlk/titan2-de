#include "wallpaper.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QSaveFile>
#include <cmath>

namespace wallpaper {
namespace {
double channel(double c) { return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
double luminance(const QColor &c) {
  return 0.2126 * channel(c.redF()) + 0.7152 * channel(c.greenF()) + 0.0722 * channel(c.blueF());
}
QRgb mix(QRgb a, QRgb b, double t) {
  t = std::clamp(t, 0.0, 1.0);
  return qRgb(int(qRed(a) + (qRed(b) - qRed(a)) * t), int(qGreen(a) + (qGreen(b) - qGreen(a)) * t),
              int(qBlue(a) + (qBlue(b) - qBlue(a)) * t));
}
// the photo, cropped to fill the size (centered) — as a wallpaper is
QImage cover(const QImage &source, const QSize &size) {
  if (source.isNull() || size.isEmpty()) return {};
  const auto scaled = source.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
  return scaled.copy((scaled.width() - size.width()) / 2, (scaled.height() - size.height()) / 2, size.width(), size.height())
      .convertToFormat(QImage::Format_RGB32);
}
}  // namespace

double contrast(const QColor &a, const QColor &b) {
  const double x = luminance(a), y = luminance(b);
  return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
}

QImage treat(const QImage &source, const QSize &size, const QString &treatment, const QColor &background,
             const QColor &ink, double strength) {
  QImage image = cover(source, size);
  if (image.isNull()) return {};
  strength = std::clamp(strength, 0.0, 1.0);
  const QRgb bg = background.rgb(), fg = ink.rgb();
  const bool lightBackground = luminance(background) > 0.4;
  const int w = image.width(), h = image.height();
  // gray value of a pixel, 0…1, inverted on a light palette so ink still means "dark parts"
  auto tone = [&](QRgb p) {
    const double v = (0.2126 * qRed(p) + 0.7152 * qGreen(p) + 0.0722 * qBlue(p)) / 255.0;
    return lightBackground ? 1.0 - v : v;
  };
  if (treatment == "dither") {
    static const int bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    const int cell = std::max(1, w / 360);        // chunky pixels on a big screen, as a terminal prints
    const QRgb dim = mix(bg, fg, strength);
    for (int y = 0; y < h; ++y) {
      auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
      for (int x = 0; x < w; ++x) {
        const QRgb p = reinterpret_cast<const QRgb *>(image.constScanLine(y - y % cell))[x - x % cell];
        const double threshold = (bayer[(y / cell) % 4][(x / cell) % 4] + 0.5) / 16.0;
        line[x] = tone(p) > threshold ? dim : bg;
      }
    }
    return image;
  }
  if (treatment == "halftone") {
    QImage out(size, QImage::Format_RGB32);
    out.fill(bg);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(mix(bg, fg, strength)));
    const int step = std::max(6, w / 120);
    for (int y = step / 2; y < h; y += step)
      for (int x = (y / step) % 2 ? step : step / 2; x < w; x += step) {
        const double v = tone(image.pixel(std::min(x, w - 1), std::min(y, h - 1)));
        const double r = step * 0.55 * std::sqrt(v);
        if (r > 0.4) painter.drawEllipse(QPointF(x, y), r, r);
      }
    return out;
  }
  for (int y = 0; y < h; ++y) {
    auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
    for (int x = 0; x < w; ++x) {
      if (treatment == "photo") line[x] = mix(bg, line[x], strength * 0.85);
      else line[x] = mix(bg, mix(bg, fg, std::pow(tone(line[x]), 1.15)), strength);   // duotone
    }
  }
  return image;
}

QColor accentOf(const QImage &source, const QColor &background) {
  if (source.isNull()) return {};
  const auto small = source.scaled(64, 64, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
  // hue buckets weighted by how vivid a pixel is; the heaviest bucket's average color wins
  double weight[24] = {}, sumH[24] = {}, sumS[24] = {}, sumV[24] = {};
  for (int y = 0; y < small.height(); ++y)
    for (int x = 0; x < small.width(); ++x) {
      const QColor c(small.pixel(x, y));
      const double s = c.hsvSaturationF(), v = c.valueF();
      if (s < 0.25 || v < 0.2) continue;
      const int b = std::clamp(int(c.hsvHueF() * 24), 0, 23);
      const double wgt = s * s * v;
      weight[b] += wgt; sumH[b] += c.hsvHueF() * wgt; sumS[b] += s * wgt; sumV[b] += v * wgt;
    }
  int best = -1;
  for (int b = 0; b < 24; ++b)
    if (weight[b] > 0.5 && (best < 0 || weight[b] > weight[best])) best = b;
  if (best < 0) return {};
  QColor c = QColor::fromHsvF(sumH[best] / weight[best], std::clamp(sumS[best] / weight[best], 0.45, 0.9), sumV[best] / weight[best]);
  // lighter on a dark background, darker on a light one, until it reads
  const bool light = luminance(background) > 0.4;
  for (int i = 0; i < 40 && contrast(c, background) < 4.5; ++i) {
    float h, s, l;
    c.getHslF(&h, &s, &l);
    c = QColor::fromHslF(h, s, std::clamp(l + (light ? -0.03f : 0.03f), 0.0f, 1.0f));
  }
  return contrast(c, background) >= 4.5 ? c : QColor();
}

QString render(const QString &path, const QSize &size, const QString &treatment, const QColor &background,
               const QColor &ink, double strength, const QString &cacheDirectory) {
  const QFileInfo info(path);
  if (!info.isFile() || size.isEmpty()) return {};
  QCryptographicHash key(QCryptographicHash::Sha1);
  key.addData(QString("%1|%2|%3|%4x%5|%6|%7|%8|%9")
                  .arg(info.absoluteFilePath()).arg(info.lastModified().toMSecsSinceEpoch()).arg(info.size())
                  .arg(size.width()).arg(size.height()).arg(treatment, background.name(), ink.name())
                  .arg(strength, 0, 'f', 3).toUtf8());
  const auto out = cacheDirectory + "/wallpaper-" + key.result().toHex().left(16) + ".png";
  if (QFileInfo::exists(out)) return out;
  QImageReader reader(path);
  reader.setAutoTransform(true);
  // a phone photo can be 50 MP: read it near the size it is needed at
  const auto original = reader.size();
  if (original.isValid() && original.width() > size.width() * 2 && original.height() > size.height() * 2)
    reader.setScaledSize(original.scaled(size * 2, Qt::KeepAspectRatioByExpanding));
  const auto image = treat(reader.read(), size, treatment, background, ink, strength);
  if (image.isNull()) return {};
  QDir().mkpath(cacheDirectory);
  // older renders of other looks are dropped (a handful of MB each at full size)
  QDir cache(cacheDirectory);
  const auto old = cache.entryInfoList({"wallpaper-*.png"}, QDir::Files, QDir::Time);
  for (int i = 6; i < old.size(); ++i) QFile::remove(old[i].absoluteFilePath());
  QSaveFile file(out);
  if (!file.open(QIODevice::WriteOnly) || !image.save(&file, "PNG") || !file.commit()) return {};
  return out;
}

}  // namespace wallpaper
