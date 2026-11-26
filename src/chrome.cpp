#include "chrome.h"
#include <QPainter>
#include <QPainterPath>

void Chrome::paint(QPainter *p) {
  const qreal w = width(), h = height();
  if (w < 2 || h < 2)
    return;
  if (m_style == "studio" || m_style == "paper") {
    paintQuiet(p);
    return;
  }
  const bool hard = m_style == "hardline";
  const bool raster = m_style == "raster";
  const bool focus = m_role == "focus";
  const bool bezel = m_role == "bezel";
  const bool mast = m_role == "masthead";
  const qreal cut = qMin(qreal(13), h / 3);
  p->setRenderHint(QPainter::Antialiasing, !raster);

  // Section and status rules use the same geometry as the frame language.
  if (m_role == "rule") {
    QPainterPath rule;
    rule.moveTo(0, h * .45);
    if (hard) {
      rule.lineTo(w * .23, h * .45);
      rule.lineTo(w * .23 + 6, h * .75);
    }
    rule.lineTo(w, h * .75);
    QPen pen(m_ink, hard ? 1.4 : 1.);
    if (raster)
      pen.setStyle(Qt::DotLine);
    p->setPen(pen);
    p->drawPath(rule);
    if (!hard && !raster) {
      p->drawLine(QPointF(0, h * .75 + 3), QPointF(w, h * .75 + 3));
      p->fillRect(QRectF(w - 14, h * .75 - 2, 9, 5), m_ink);
    }
    return;
  }

  QPainterPath path;
  if (hard) {
    path.moveTo(.5, .5);
    path.lineTo(w - (mast ? 20 : .5), .5);
    if (mast) {
      path.lineTo(w - 14, 6.5);
      path.lineTo(w - .5, 6.5);
    }
    path.lineTo(w - .5, h - cut);
    path.lineTo(w - cut, h - .5);
    path.lineTo(.5, h - .5);
    path.closeSubpath();
  } else if (!raster) {
    path.moveTo(5, .5);
    path.lineTo(w - 5, .5);
    path.lineTo(w - 5, 4.5);
    path.lineTo(w - .5, 4.5);
    path.lineTo(w - .5, h - 5);
    path.lineTo(w - 5, h - 5);
    path.lineTo(w - 5, h - .5);
    path.lineTo(5, h - .5);
    path.lineTo(5, h - 5);
    path.lineTo(.5, h - 5);
    path.lineTo(.5, 4.5);
    path.lineTo(5, 4.5);
    path.closeSubpath();
  } else {
    path.addRect(QRectF(.5, .5, w - 1, h - 1));
  }
  p->fillPath(path, m_fill);
  QPen pen(m_ink, focus ? 1.8 : 1.);
  if (raster && !focus)
    pen.setStyle(Qt::DotLine);
  p->setPen(pen);
  p->drawPath(path);

  p->save();
  p->setClipPath(path);
  if (hard && (focus || mast || bezel)) {
    // Hatching is kept in the edge rail, away from labels and editable text.
    const bool inverse = m_fill.alpha() > 0 && m_fill.lightnessF() > .45;
    const QColor hatch = inverse ? QColor("#111509") : m_ink;
    p->setPen(QPen(hatch, focus ? 2.4 : 2.));
    if (mast) {
      for (int i = 0; i < 3; ++i)
        p->drawLine(QPointF(7 + i * 9, h - 8), QPointF(15 + i * 9, 7));
    } else if (focus && h < 100) {
      for (int y = -15; y < h + 12; y += 7)
        p->drawLine(QPointF(w - 13, y + 13), QPointF(w, y));
    } else {
      for (int i = 0; i < 5; ++i)
        p->drawLine(QPointF(w - 63 + i * 9, 0), QPointF(w - 72 + i * 9, 9));
    }
    p->fillRect(QRectF(0, 0, focus ? 3 : 2, h), m_ink);
  } else if (focus && raster) {
    p->fillRect(QRectF(3, 5, 3, h - 10), m_ink);
  } else if (!hard && !raster) {
    if (focus) {
      p->fillRect(QRectF(0, 7, 4, h - 14), m_ink);
      p->fillRect(QRectF(w - 4, 7, 4, h - 14), m_ink);
    }
    for (int i = 0; i < 3; ++i) {
      p->fillRect(QRectF(w - 28 + i * 6, h - 3, 3, 3), m_ink);
      p->fillRect(QRectF(12 + i * 6, 0, 3, 3), m_ink);
    }
  }

  // Deterministic etched wear, cached by QQuickPaintedItem. Only the border
  // rail is marked; no random CPU work per frame or scratches over content.
  if (m_weathered && !raster && (bezel || mast || (focus && h > 100))) {
    QColor dust = m_ink;
    dust.setAlpha(bezel ? 105 : 68);
    p->setPen(QPen(dust, .65));
    const int count = int((w + h) * (hard ? .7 : .25));
    quint32 seed = 0x8c73a9u;
    auto next = [&seed]() {
      seed = seed * 1664525u + 1013904223u;
      return (seed & 0xffffu) / 65535.;
    };
    for (int i = 0; i < count; ++i) {
      const qreal along = next(), depth = next() * next() * 7;
      const qreal length = .4 + next() * 2.4;
      if (i % 2)
        p->drawLine(
            QPointF(along * w, i % 4 == 1 ? depth : h - depth),
            QPointF(along * w + length, i % 4 == 1 ? depth : h - depth));
      else
        p->drawPoint(QPointF(i % 4 == 0 ? depth : w - depth, along * h));
    }
  }
  p->restore();
  if (bezel) {
    p->setPen(QPen(m_ink, 2));
    for (int side = 0; side < 2; ++side) {
      const qreal x = side ? w - 1 : 1;
      for (int y = 40; y < h - 30; y += 32)
        p->drawLine(QPointF(x, y), QPointF(x + (side ? -2 : 2), y));
    }
  }
}

// The quiet styles: no wear, no hatching, nothing that reads as "a machine".
//   studio — soft rounded panels, a filled focus bar, a single hairline rule;
//   paper  — a printed page: hairline boxes, a double rule (thin over thick) under captions,
//            focus as a heavy rule at the left edge, captions underlined rather than boxed.
void Chrome::paintQuiet(QPainter *p) {
  const qreal w = width(), h = height();
  const bool paper = m_style == "paper";
  const bool focus = m_role == "focus";
  p->setRenderHint(QPainter::Antialiasing, true);
  if (m_role == "bezel") return;              // the screen's own edge is the frame
  if (m_role == "rule") {
    p->setPen(QPen(m_ink, paper ? 0.8 : 1.0));
    const qreal y = h * .65;
    p->drawLine(QPointF(0, y), QPointF(w, y));
    if (paper) p->fillRect(QRectF(0, y + 2.2, w, 1.6), m_ink);
    return;
  }
  if (m_role == "tab") {
    if (paper) {
      if (m_fill.alpha() > 0) p->fillRect(QRectF(0, 0, w, h), m_fill);
      p->fillRect(QRectF(0, h - 2, w, 2), m_ink);
      return;
    }
    QPainterPath pill;
    pill.addRoundedRect(QRectF(.5, .5, w - 1, h - 1), h / 2 - .5, h / 2 - .5);
    p->fillPath(pill, m_fill.alpha() > 0 ? m_fill : Qt::transparent);
    p->setPen(QPen(m_ink, 1.));
    p->drawPath(pill);
    return;
  }
  const qreal radius = paper ? 0 : qMin(qreal(m_role == "masthead" ? 6 : 8), h / 3);
  QPainterPath box;
  box.addRoundedRect(QRectF(.5, .5, w - 1, h - 1), radius, radius);
  p->fillPath(box, m_fill);
  if (paper && m_role == "masthead") {
    p->fillRect(QRectF(0, h - 2.5, w, 2.5), m_ink);
    return;
  }
  QPen pen(m_ink, focus ? (paper ? 1.0 : 1.6) : (paper ? 0.8 : 1.0));
  p->setPen(pen);
  p->drawPath(box);
  if (focus) {
    // the focus mark: a solid bar at the left edge, a second sign besides the color
    p->save();
    p->setClipPath(box);
    p->fillRect(QRectF(0, 0, paper ? 4 : 3.5, h), m_ink);
    p->restore();
  }
}
