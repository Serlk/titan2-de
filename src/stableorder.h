#pragma once
#include <QHash>
#include <QStringList>
#include <QVariantList>
#include <algorithm>
#include <functional>

// A list that does not jump under the finger (found Wi-Fi networks, Bluetooth devices): rows
// already shown keep their places, new ones go below them, gone ones leave. Only the group
// reorders (connected or paired first) — that changes by the person's own action. A fresh order
// (by the list's own ranking, e.g. signal) is taken only when `order` is empty: the first
// reading, or a search the person started.
//
// rows: in their natural ranking; key: a row's identity; group: smaller first.
inline QVariantList stableOrder(QStringList &order, const QVariantList &rows,
                                const std::function<QString(const QVariantMap &)> &key,
                                const std::function<int(const QVariantMap &)> &group) {
  QHash<QString, int> was;
  for (int i = 0; i < order.size(); ++i) was.insert(order[i], i);
  struct Row { int group, place; QVariant value; QString key; };
  QList<Row> list;
  list.reserve(rows.size());
  for (int i = 0; i < rows.size(); ++i) {
    const auto m = rows[i].toMap();
    const auto k = key(m);
    // known rows where they were; new ones after every known one, in their natural ranking
    list << Row{group(m), was.contains(k) ? was.value(k) : int(order.size()) + i, rows[i], k};
  }
  std::stable_sort(list.begin(), list.end(), [](const Row &a, const Row &b) {
    return a.group != b.group ? a.group < b.group : a.place < b.place;
  });
  QVariantList out;
  order.clear();
  for (const auto &r : list) {
    out << r.value;
    order << r.key;
  }
  return out;
}
