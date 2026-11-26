#include "modem.h"
#undef signals
#include <glib-object.h>
namespace phone {
namespace {
// group → libmm-glib GType getter; the fallback is the ModemManager 1.x API (a development
// machine without libmm-glib)
struct Group {
  const char *name, *symbol;
  QList<QPair<const char *, int>> fallback;
};
const QList<Group> &groups() {
  static const QList<Group> list{
      {"call", "mm_call_state_get_type",
       {{"unknown", 0}, {"dialing", 1}, {"ringing-out", 2}, {"ringing-in", 3}, {"active", 4}, {"held", 5},
        {"waiting", 6}, {"terminated", 7}}},
      {"reason", "mm_call_state_reason_get_type",
       {{"unknown", 0}, {"outgoing-started", 1}, {"incoming-new", 2}, {"accepted", 3}, {"terminated", 4},
        {"refused-or-busy", 5}, {"error", 6}, {"audio-setup-failed", 7}, {"transferred", 8}, {"deflected", 9}}},
      {"sms", "mm_sms_state_get_type",
       {{"unknown", 0}, {"stored", 1}, {"receiving", 2}, {"received", 3}, {"sending", 4}, {"sent", 5}}},
      {"modem", "mm_modem_state_get_type",
       {{"failed", -1}, {"unknown", 0}, {"initializing", 1}, {"locked", 2}, {"disabled", 3}, {"disabling", 4},
        {"enabling", 5}, {"enabled", 6}, {"searching", 7}, {"registered", 8}, {"disconnecting", 9},
        {"connecting", 10}, {"connected", 11}}},
      {"direction", "mm_call_direction_get_type", {{"unknown", 0}, {"incoming", 1}, {"outgoing", 2}}},
      {"pdu", "mm_sms_pdu_type_get_type", {{"unknown", 0}, {"deliver", 1}, {"submit", 2}, {"status-report", 3}}},
      {"power", "mm_modem_power_state_get_type", {{"unknown", 0}, {"off", 1}, {"low", 2}, {"on", 3}}},
      {"lock", "mm_modem_lock_get_type",
       {{"unknown", 0}, {"none", 1}, {"sim-pin", 2}, {"sim-pin2", 3}, {"sim-puk", 4}, {"sim-puk2", 5}}},
      {"registration", "mm_modem_3gpp_registration_state_get_type",
       {{"idle", 0}, {"home", 1}, {"searching", 2}, {"denied", 3}, {"unknown", 4}, {"roaming", 5},
        {"home-sms-only", 6}, {"roaming-sms-only", 7}, {"emergency-only", 8}, {"home-csfb-not-preferred", 9},
        {"roaming-csfb-not-preferred", 10}, {"attached-rlos", 11}}},
  };
  return list;
}
} // namespace
MmEnums::MmEnums() : m_library("libmm-glib.so.0") {
  // Public libmm-glib registered enums; no duplicated numeric ordering when it is installed.
  const bool library = m_library.load();
  for (const auto &g : groups()) {
    QHash<QString, int> values;
    if (library) values = load(g.symbol);
    if (values.isEmpty())
      for (const auto &[nick, value] : g.fallback)
        values.insert(nick, value);
    m_groups.insert(g.name, values);
  }
  m_valid = !value("call", "terminated").isNull() && !value("sms", "received").isNull() &&
            !value("modem", "registered").isNull();
}
QVariant MmEnums::value(const QString &group, const QString &nick) const {
  const auto &g = m_groups.value(group);
  const auto it = g.constFind(nick);
  return it == g.cend() ? QVariant() : QVariant(*it);
}
int MmEnums::get(const QString &group, const QString &nick) const {
  return m_groups.value(group).value(nick, -999);
}
QString MmEnums::nick(const QString &group, int value, const QString &fallback) const {
  const auto &g = m_groups.value(group);
  for (auto i = g.cbegin(); i != g.cend(); ++i)
    if (i.value() == value) return i.key();
  return fallback;
}
QHash<QString, int> MmEnums::load(const char *symbol) {
  using GetType = GType (*)();
  auto function = reinterpret_cast<GetType>(m_library.resolve(symbol));
  if (!function) return {};
  auto klass = static_cast<GEnumClass *>(g_type_class_ref(function()));
  if (!klass) return {};
  QHash<QString, int> result;
  for (guint i = 0; i < klass->n_values; ++i)
    result[QString::fromUtf8(klass->values[i].value_nick)] = klass->values[i].value;
  g_type_class_unref(klass);
  return result;
}
} // namespace phone
