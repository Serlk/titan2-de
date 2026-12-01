#pragma once
#include <QAbstractListModel>
namespace phone {
class Rows : public QAbstractListModel {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Rows")
  Q_PROPERTY(int count READ count NOTIFY changed)
public:
  explicit Rows(QObject *parent = nullptr) : QAbstractListModel(parent) {}
  int rowCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : m_rows.size(); }
  int count() const { return m_rows.size(); }
  QVariant data(const QModelIndex &i, int role) const override {
    return role == Qt::UserRole + 1 && i.isValid() && i.row() < m_rows.size() ? m_rows[i.row()] : QVariant();
  }
  QHash<int, QByteArray> roleNames() const override { return {{Qt::UserRole + 1, "item"}}; }
  Q_INVOKABLE QVariantMap get(int row) const {
    return row >= 0 && row < m_rows.size() ? m_rows[row].toMap() : QVariantMap{};
  }
  const QVariantList &items() const { return m_rows; }
  void replace(QVariantList rows) {
    if (rows == m_rows) return;
    beginResetModel();
    m_rows = std::move(rows);
    endResetModel();
    Q_EMIT changed();
  }
Q_SIGNALS:
  void changed();

private:
  QVariantList m_rows;
};
} // namespace phone
