#include "shell.h"

bool Shell::builtinTool(const QString &id) const {
  return m_defaultFavorites.contains(id) || id == "clock" || (m_phoneEnabled && (id == "phone" || id == "messages"));
}
QVariantMap Shell::appInfo(const QString &id) const {
  if (builtinTool(id))
    return {{"id", id},
            {"name", trKey(id)},
            {"icon", id},
            {"kind", "builtin"},
            {"available", true}};
  for (const auto &item : m_apps) {
    auto row = item.toMap();
    if (row.value("id") == id) {
      row["available"] = true;
      return row;
    }
  }
  // Retain an uninstalled favorite so its slot never silently changes identity.
  return {{"id", id},
          {"name", id.startsWith("desktop:") ? id.mid(8) : id},
          {"icon", "app"},
          {"kind", "external"},
          {"available", false}};
}

QVariantList Shell::favorites() const {
  QVariantList rows;
  for (const auto &id : m_favoriteIds)
    rows.append(appInfo(id));
  return rows;
}

void Shell::setFavoriteSlot(int slot) {
  if (slot < 0 || slot >= m_favoriteIds.size() || slot == m_favoriteSlot)
    return;
  m_favoriteSlot = slot;
  Q_EMIT favoriteSlotChanged();
}

void Shell::editFavorite(int slot) {
  if (slot < 0 || slot >= m_favoriteIds.size())
    return;
  setFavoriteSlot(slot);
  setPage("favorites");
}

void Shell::saveFavorites() {
  m_settings.setValue("favorites", m_favoriteIds);
  Q_EMIT favoritesChanged();
}

bool Shell::assignFavorite(int slot, const QString &id) {
  if (slot < 0 || slot >= m_favoriteIds.size() ||
      !appInfo(id).value("available").toBool())
    return false;
  if (m_favoriteIds[slot] == id)
    return true;
  const int previous = m_favoriteIds.indexOf(id);
  if (previous >= 0)
    m_favoriteIds.swapItemsAt(slot, previous);
  else
    m_favoriteIds[slot] = id;
  saveFavorites();
  notify(trKey("favoriteAssigned")
             .arg(slot + 1, 0, 10)
             .arg(appInfo(id).value("name").toString()));
  return true;
}

void Shell::resetFavorite(int slot) {
  if (slot >= 0 && slot < m_defaultFavorites.size())
    assignFavorite(slot, m_defaultFavorites[slot]);
}

void Shell::launchFavorite(int slot) {
  if (slot >= 0 && slot < m_favoriteIds.size())
    launchApp(m_favoriteIds[slot]);
}

int Shell::overviewIndex() const { return m_tasks.indexOf(m_overviewTask); }

void Shell::setOverviewIndex(int index) {
  if (index < 0 || index >= m_tasks.size() || m_overviewTask == m_tasks[index])
    return;
  m_overviewTask = m_tasks[index];
  Q_EMIT taskSelectionChanged();
}

QString Shell::currentTask() const {
  const auto focused = m_niri.focusedTask();
  if (!focused.isEmpty()) return focused;
  return m_tasks.contains(m_page) ? m_page : QString();
}

void Shell::touchTask(const QString &id) {
  if (id.isEmpty() || m_switchSettle.isActive()) return;
  const int at = m_tasks.indexOf(id);
  if (at <= 0) return;
  m_tasks.move(at, 0);
  Q_EMIT tasksChanged();
}

void Shell::cycleTask(int delta) {
  if (delta == 0) return;
  if (!m_switchSettle.isActive()) {
    if (m_tasks.isEmpty()) return;
    m_switchOrder = m_tasks;
    m_switchPos = m_switchOrder.indexOf(currentTask());   // −1: from home, the newest comes first
  }
  m_switchSettle.start();
  const int pos = m_switchPos + (delta > 0 ? 1 : -1);
  // the ends hold: no wrapping round to the program used longest ago
  if (pos < 0 || pos >= m_switchOrder.size() || !m_tasks.contains(m_switchOrder[pos])) {
    Q_EMIT taskSwitchChanged();
    return;
  }
  const bool first = m_switchPos == m_switchOrder.indexOf(currentTask());
  m_switchPos = pos;
  Q_EMIT taskSwitchChanged();
  const auto target = m_switchOrder[pos];
  // the program left at the first step keeps its picture for the recents
  if (first) captureThen([this, target] { openTask(target); });
  else openTask(target);
}

QVariantMap Shell::taskSwitch() const {
  if (!m_switchSettle.isActive()) return {{"active", false}};
  QVariantList items;
  for (const auto &id : m_switchOrder)
    items << QVariantMap{{"id", id}, {"name", taskName(id)},
                         {"appId", id.startsWith("window:") ? windowInfo(id).value("appId").toString() : id}};
  return {{"active", true}, {"index", m_switchPos}, {"items", items}};
}

void Shell::leaveOverview() {
  if (m_niri.contains(m_overviewReturn))
    openTask(m_overviewReturn);
  else
    setPage(m_tasks.contains(m_overviewReturn) ? m_overviewReturn : "home");
}

void Shell::connectCompositor(const QString &path) {
  m_devices.setCompositor(path);
  if (ownSession()) {
    m_notifications.start();
    m_media.start();
    m_weather.start();
  }
  m_niri.start(path);
  filterApps();
}

QVariantMap Shell::windowInfo(const QString &id) const {
  for (const auto &item : windowTasks())
    if (item.toMap().value("id") == id)
      return item.toMap();
  return {};
}
void Shell::syncWindows() {
  const auto focused = m_niri.focusedTask();
  if (focused != m_previousFocus) {
    cancelSnapshot();
    m_previousFocus = focused;
    m_focusAge.restart();
  }
  const auto previous = m_tasks;
  const int oldIndex = overviewIndex();
  QStringList live;
  for (const auto &row : windowTasks())
    live.append(row.toMap().value("id").toString());
  m_snapshots->retain(live);
  Q_EMIT snapshotsChanged();
  m_tasks.removeIf([&live](const QString &id) {
    return id.startsWith("window:") && !live.contains(id);
  });
  for (const auto &id : live)
    if (!m_tasks.contains(id))
      m_tasks.append(id);
  if (!m_tasks.contains(m_overviewTask))
    m_overviewTask =
        m_tasks.isEmpty()
            ? QString()
            : m_tasks[qBound(0, oldIndex, int(m_tasks.size()) - 1)];
  if (!m_tasks.contains(m_lastTask))
    m_lastTask = m_overviewTask;
  if (!m_tasks.contains(m_overviewReturn))
    m_overviewReturn = "home";
  if (!m_niri.focusedTask().isEmpty()) {
    m_lastTask = m_niri.focusedTask();
    m_overviewTask = m_lastTask;
    // the window in use is the most recent (not while a quick switch passes through others)
    if (!m_switchSettle.isActive() && m_tasks.indexOf(m_lastTask) > 0) m_tasks.move(m_tasks.indexOf(m_lastTask), 0);
  }
  if (previous != m_tasks)
    Q_EMIT tasksChanged();
  Q_EMIT taskSelectionChanged();
  Q_EMIT windowTasksChanged();
}
void Shell::presentPage(const QString &page) {
  if (page != "home" && page != "tasks" && page != "settings" &&
      page != "favorites")
    return;
  if (page == "tasks" && !m_niri.focusedTask().isEmpty())
    m_overviewReturn = m_niri.focusedTask();
  setPage(page);
  returnToShell();
  Q_EMIT raiseRequested();
}
void Shell::goBack() {
  if (m_shadeOpen) { setShadeOpen(false); return; }   // ◁ first closes the shade
  if (m_niri.connected() && !m_niri.shellFocused()) {
    // the keys come from titan-gestured's virtual keyboard (it knows the program's back key);
    // never KEY_BACK from here: niri's own ◁ bind would take it and bring it back to goBack
    if (m_titan.state().value("appBack").toBool() && !m_niri.focusedTask().isEmpty()) {
      m_titan.send({{"event", "back"}});
      return;
    }
    returnToShell();
    Q_EMIT raiseRequested();
  } else
    Q_EMIT backRequested();
}
void Shell::appSelectKey() {
  if (!m_appSelectClock.isValid()) m_appSelectClock.start();
  const qint64 now = m_appSelectClock.elapsed(), gap = now - m_appSelectLast;
  const bool press = m_appSelectLast < 0 || gap > AppSelectNewPressMs;
  m_appSelectLast = now;
  if (press) m_appSelectHeld = false;
  else if (m_appSelectHeld) return;                     // home is given: the rest of the repeats
  if (!press && (m_appSelectPending.isActive() || gap <= AppSelectRepeatMs)) {
    m_appSelectPending.stop();                          // repeats close together: the key is held
    m_appSelectHeld = true;
    presentPage("home");
    return;
  }
  if (!press && gap >= AppSelectDelayMs) {              // the first repeat, or a second press
    m_appSelectPending.start();
    return;
  }
  appSelectTap();
}
void Shell::appSelectTap() {
  if (m_page == "tasks" && (!m_niri.connected() || m_niri.shellFocused()))
    leaveOverview();                                    // the recents again: back to the program
  else
    presentPage("tasks");
}
void Shell::cancelSnapshot() {
  m_captureTask.clear();
  m_capture.cancel();
}
void Shell::returnToShell() {
  captureThen([this] { m_niri.focusShell(); });
}
void Shell::captureThen(std::function<void()> next) {
  cancelSnapshot();
  const auto task = m_niri.focusedTask();
  // Skip transitions: output snapshots must belong to a stable, focused app.
  if (task.isEmpty() || !m_focusAge.isValid() || m_focusAge.elapsed() < 350) {
    next();
    return;
  }
  m_captureTask = task;
  m_capture.capture([this, task, next](QImage image) {
    if (m_captureTask != task || m_niri.focusedTask() != task ||
        !m_niri.contains(task))
      return;
    m_captureTask.clear();
    if (!image.isNull()) {
      m_snapshots->put(task, image);
      Q_EMIT snapshotsChanged();
    }
    next();
  });
}
QVariantMap Shell::sessionStatus() const {
  QVariantList rows;
  for (const auto &id : m_tasks)
    rows.append(QVariantMap{{"id", id},
                            {"name", taskName(id)},
                            {"detail", taskDetail(id)},
                            {"preview", windowPreview(id)}});
  return {{"page", m_page},
          {"compositor", compositorState()},
          {"tasks", rows},
          {"windows", windowTasks()},
          {"focusedTask", m_niri.focusedTask()},
          {"selectedIndex", overviewIndex()},
          {"favoriteSlot", m_favoriteSlot},
          {"panelActive", panelActive()},
          {"navigationBlocked", navigationBlocked()},
          {"appsLoading", m_appsLoading}};
}

void Shell::triggerFavorite(int slot) {
  if (m_page == "favorites" && (!sessionMode() || m_niri.shellFocused()))
    setFavoriteSlot(slot);
  else
    launchFavorite(slot);
}

void Shell::showFieldControls() {
  // the shade took over the Field controls (mode, power, settings): open it expanded; the old
  // popup remains for a shell without layer-shell (a preview on a desktop)
  if (m_shadeAvailable) {
    setShadeOpen(true);
    Q_EMIT shadeExpandRequested();
    return;
  }
  returnToShell();
  Q_EMIT raiseRequested();
  Q_EMIT fieldControlsRequested();
}
bool Shell::activatePanel(const QString &action) {
  if (action == "media") return m_media.action("playpause");   // a tap on the track: no navigation
  if (action == "back") { goBack(); return true; }             // edge swipe, as the ◁ key
  if (action == "next" || action == "previous") {               // along the bottom edge: the quick switch
    if (!navigationBlocked()) cycleTask(action == "next" ? 1 : -1);
    return true;
  }
  if (action.startsWith("traymenu:")) {                        // a tray icon held: its menu, in the shell
    returnToShell();
    Q_EMIT raiseRequested();
    Q_EMIT trayMenuRequested(action.mid(9));
    return true;
  }
  if (action == "shade") {                                     // panel swipe down or the bell
    if (m_shadeAvailable) setShadeOpen(!m_shadeOpen);
    else showNotifications();
    return true;
  }
  if (!QStringList{"home", "tasks", "settings", "notifications", "controls", "configure"}.contains(action))
    return false;
  // A panel tap must always provide a way back to a pending shell dialog.
  // Do not navigate away from it or execute its action on the user's behalf.
  if (navigationBlocked()) {
    returnToShell();
    Q_EMIT raiseRequested();
  } else if (action == "controls") showFieldControls();
  else if (action == "notifications") showNotifications();
  else if (action == "configure") openSettings("panel");
  else if (action == "settings") openSettings();
  else presentPage(action);
  return true;
}
QVariantMap Shell::panelStatus() const {
  return {{"unread", m_notifications.unread()}, {"notification", m_notifications.banner()}, {"banner", m_ownBanner ? QVariantMap() : m_notifications.bannerItem()}, {"media", m_media.current()}, {"signal", signalStatus()}, {"wifi", m_wifi},
          {"bluetooth", m_bluetooth},
          {"privacy", QVariantMap{{"camera", m_privacy.camera()}, {"cameraApps", m_privacy.cameraApps()}, {"gnss", m_privacy.gnss()}, {"gnssApps", m_privacy.gnssApps()}}},
          {"hotspot", QVariantMap{{"state", m_hotspot.state()}, {"vpn", !m_hotspot.vpn().isEmpty()}, {"clients", m_hotspot.clients()}}},
          {"clock", m_clock}, {"power", m_power}, {"theme", m_theme},
          {"date", QLocale(m_language == "ru" ? QLocale::Russian : QLocale::English).toString(QDate::currentDate(), "ddd d")},
          {"layout", panelLayout()},
          // titan-keyboard's strip of suggestions at the bottom: the bottom edge steps aside for it
          {"keyboardBar", m_titan.state().value("kbd").toMap().value("bar").toBool()},
          {"language", m_language}, {"style", m_style}, {"logicalSize", m_logicalSize},
          {"motion", m_motion}, {"intensity", m_intensity}, {"texture", m_texture},
          {"textScale", m_textScale}, {"page", m_niri.shellFocused() ? m_page : QString()},
          {"heading", m_heading}, {"vocabulary", m_vocabulary}, {"infoEffects", m_infoEffects},
          {"batteryLevel", m_batteryLevel}, {"charging", m_charging},
          {"modal", navigationBlocked()},
          {"focusedTitle", taskName(m_niri.focusedTask())},
          {"connected", m_niri.connected()},
          {"labels", QVariantMap{{"home", trKey("home")}, {"tasks", trKey("tasks")},
                                 {"settings", trKey("settings")}, {"deck", trKey("deck")},
                                 {"notifications", trKey("notificationsSettings")},
                                 {"controls", trKey("fieldControls")},
                                 {"reconnecting", trKey("panelReconnecting")},
                                 {"pendingDialog", trKey("panelPendingDialog")},
                                 {"actionFailed", trKey("panelActionFailed")}}}};
}

void Shell::showNotifications() {
  openSettings("notifications");
}
