#pragma once
#include <QColor>
#include <QQuickPaintedItem>

class Chrome : public QQuickPaintedItem {
  Q_OBJECT
  Q_PROPERTY(bool weathered READ weathered WRITE setWeathered NOTIFY changed)
  Q_PROPERTY(QString style READ style WRITE setStyle NOTIFY changed)
  Q_PROPERTY(QString role READ role WRITE setRole NOTIFY changed)
  Q_PROPERTY(QColor ink READ ink WRITE setInk NOTIFY changed)
  Q_PROPERTY(QColor fill READ fill WRITE setFill NOTIFY changed)
public:
  explicit Chrome(QQuickItem *p = nullptr) : QQuickPaintedItem(p) {
    setAntialiasing(true);
  }
  bool weathered() const { return m_weathered; }
  void setWeathered(bool value) {
    if (value == m_weathered)
      return;
    m_weathered = value;
    update();
    Q_EMIT changed();
  }
  QString style() const { return m_style; }
  QString role() const { return m_role; }
  QColor ink() const { return m_ink; }
  QColor fill() const { return m_fill; }
  void setStyle(const QString &v) {
    if (v == m_style)
      return;
    m_style = v;
    update();
    Q_EMIT changed();
  }
  void setRole(const QString &v) {
    if (v == m_role)
      return;
    m_role = v;
    update();
    Q_EMIT changed();
  }
  void setInk(const QColor &v) {
    if (v == m_ink)
      return;
    m_ink = v;
    update();
    Q_EMIT changed();
  }
  void setFill(const QColor &v) {
    if (v == m_fill)
      return;
    m_fill = v;
    update();
    Q_EMIT changed();
  }
  void paint(QPainter *) override;
private:
  void paintQuiet(QPainter *);
public:
Q_SIGNALS:
  void changed();

private:
  bool m_weathered = true;
  QString m_style = "hardline", m_role = "panel";
  QColor m_ink = "#a9d477", m_fill = Qt::transparent;
};
