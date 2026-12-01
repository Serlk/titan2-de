#include <QGuiApplication>
#include <QClipboard>
#include "commands.h"
#include <QFileInfo>
#include <QRegularExpression>
#include "shell.h"
#include "pwmonitor.h"
#include "tomlfile.h"
#include "apptheme.h"
#include "sun.h"
#include "wallpaper.h"
#include "deviceprofile.h"
#include "iconpath.h"
#include <QColor>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFutureWatcher>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSysInfo>
#include <QUrl>
#include <QtConcurrent>
#include <gio/gdesktopappinfo.h>
#include <unistd.h>

static QVariantMap readJson(const QString &path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return {};
  return QJsonDocument::fromJson(f.readAll()).object().toVariantMap();
}

Shell::Shell(QObject *parent, const QString &deviceToolDirectory)
    : QObject(parent), m_devices(nullptr, deviceToolDirectory), m_network(nullptr, deviceToolDirectory) {
  connect(&m_notifications, &Notifications::changed, this, &Shell::statusChanged);
  // the history outlives a restart of the shell, in its own session (never a test or a preview)
  if (ownSession())
    m_notifications.setStore(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/notifications.json");
  // the clock rings through the shell: the screen held on, a rising tone, the motor
  m_alarms.keepScreen = [this](bool on) { m_alarmHold = on; m_powerManager.hold(m_alarmHold || m_ringHold); };
  m_alarms.text = [this](const QString &key) { return trKey(key); };
  m_alarms.sound = [this](bool on, double volume) { alarmSound(on, volume); };
  m_alarms.vibrate = [this](bool on) { if (on) m_notifications.haptics().buzz("ring"); else m_notifications.haptics().stop(); };
  connect(&m_alarms, &Clock::rang, this, [this] { presentPage(m_page); });   // the alarm screen over any app
  connect(&m_alarmSound, &QProcess::finished, this, [this] { if (m_alarmLoop) alarmSound(true, m_alarmVolume); });
  // the power menu lives in the shell window: bring it up over the focused app
  m_appThemeTimer.setSingleShot(true);
  m_appThemeTimer.setInterval(500);
  connect(&m_appThemeTimer, &QTimer::timeout, this, [this] { apptheme::apply(m_theme, m_textScale, m_motion); });
  // never a UI preview's or a test's host desktop: only the shell's own session
  if (ownSession()) {
    connect(this, &Shell::appearanceChanged, &m_appThemeTimer, qOverload<>(&QTimer::start));
    m_appThemeTimer.start();
  }
  connect(&m_media, &Media::changed, this, &Shell::statusChanged);
  connect(&m_powerManager, &Power::menuRequested, this, [this] {
    m_menuReturn = m_niri.focusedTask();     // what was on screen: the menu's screenshot is of it
    returnToShell();
    Q_EMIT raiseRequested();
  });
  m_modem = std::make_unique<phone::Modems>(m_phoneEnabled);
  connect(m_modem.get(), &phone::Modems::changed, this, &Shell::statusChanged);   // the panel's signal
  m_livelyTimer.setSingleShot(true);
  m_livelyTimer.setInterval(8000);
  connect(&m_livelyTimer, &QTimer::timeout, this, &Shell::rest);
  m_livelyTimer.start();
  m_dataStall.setSingleShot(true);
  m_dataStall.setInterval(30000);
  connect(&m_dataStall, &QTimer::timeout, this, [this] { m_dataStalled = true; Q_EMIT statusChanged(); });
  connect(m_modem.get(), &phone::Modems::changed, this, &Shell::checkData);
  connect(&m_devices, &Devices::changed, this, &Shell::checkData);
  // the panel's ⇅ and the data watchdog need NetworkManager's state from the start (the refresh
  // also starts `nmcli monitor`, which keeps it current)
  // and the panel's Wi-Fi, on every device
  QTimer::singleShot(0, this, [this] { m_devices.refresh("network"); });
  connect(&m_devices, &Devices::changed, this, [this] {
    const auto wifi = wifiStatus();
    const auto bluetooth = bluetoothStatus();
    if (wifi == m_wifi && bluetooth == m_bluetooth) return;
    m_wifi = wifi;
    m_bluetooth = bluetooth;
    Q_EMIT statusChanged();
  });
  // and Bluetooth's connected devices (BlueZ signals keep it current)
  QTimer::singleShot(0, this, [this] { m_devices.refresh("bluetooth"); });
  connect(&m_privacy, &Privacy::changed, this, &Shell::statusChanged);
  connect(&m_gnss, &Gnss::changed, this, [this] {
    m_privacy.setGnssService(m_gnss.available());
    m_privacy.setReceiver(m_gnss.receiverOn(), m_gnss.listeners());
  });
  connect(&m_powerManager, &Power::screenChanged, this, [this] { m_privacy.setActive(m_powerManager.screenOn()); });
  connect(&m_location, &Location::changed, this, [this] { m_privacy.setOwnLocation(m_location.enabled()); });
  m_history = std::make_unique<phone::History>();
  m_contacts = std::make_unique<phone::Contacts>();
  m_telephony = std::make_unique<phone::Telephony>(m_modem.get(), m_history.get(), m_contacts.get(), &m_notifications,
                                                   [this](const QString &key) { return trKey(key); }, m_phoneEnabled);
  connect(m_telephony.get(), &phone::Telephony::showCall, this, [this] { returnToShell(); Q_EMIT raiseRequested(); });
  connect(m_telephony.get(), &phone::Telephony::openThread, this, [this](const QString &number) {
    m_history->openThread(number);
    openTask("messages");
  });
  // music around a call (BT-CALLS-for-DE.md §9): paused before the voice may move; after the
  // last call, it plays again only once its output is back (a headset in A2DP again, up to 5 s)
  connect(m_telephony.get(), &phone::Telephony::callAudioBegan, this, [this] {
    m_callPaused = m_media.pausePlaying();
    m_callPausedSink.clear();
    if (!m_callPaused.isEmpty())
      PwMonitor::dump(this, [this](const QByteArray &dump) { m_callPausedSink = phone::CallAudio::defaultSink(dump); });
  });
  connect(m_telephony.get(), &phone::Telephony::callAudioEnded, this, [this] {
    if (m_callPaused.isEmpty()) return;
    auto attempt = std::make_shared<std::function<void(int)>>();
    *attempt = [this, attempt](int tries) {
      PwMonitor::dump(this, [this, attempt, tries](const QByteArray &dump) {
        if (m_telephony->inCall()) return;                       // another call began: it keeps them paused
        const bool back = m_callPausedSink.isEmpty() || phone::CallAudio::sinkPresent(dump, m_callPausedSink);
        const bool idle = !m_telephony->audioService() || m_telephony->routeState() == "idle";
        if (back && idle) {
          m_media.play(std::exchange(m_callPaused, {}));
          return;
        }
        if (tries >= 5) { m_callPaused.clear(); return; }        // not back: no music from the speaker
        QTimer::singleShot(1000, this, [attempt, tries] { (*attempt)(tries + 1); });
      });
    };
    QTimer::singleShot(500, this, [attempt] { (*attempt)(0); });
  });
  connect(m_modem.get(), &phone::Modems::changed, this, &Shell::updateProximity);
  connect(m_telephony.get(), &phone::Telephony::changed, this, &Shell::updateProximity);
  connect(m_telephony.get(), &phone::Telephony::changed, this, &Shell::updateRingHold);
  connect(&m_proximity, &Proximity::changed, this, [this] {
    const bool near = m_proximity.near();
    m_powerManager.setProximityDark(near);
    if (near && m_niri.connected() && !m_niri.shellFocused()) {   // the call screen under the cheek
      returnToShell();
      Q_EMIT raiseRequested();
    }
    Q_EMIT proximityChanged();
  });
  connect(m_telephony.get(), &phone::Telephony::openLog, this, [this] {
    m_phoneTab = "log";
    openTask("phone");
    Q_EMIT phoneTabRequested("log");
  });
  connect(&m_powerManager, &Power::failed, this, [this](const QString &key) { notify(trKey(key)); });
  connect(&m_niri, &Niri::changed, this, &Shell::syncWindows);
  connect(&m_niri, &Niri::error, this, [this](const QString &message) {
    notify(trKey("windowActionFailed") + " · " + message);
  });
  // a fresh profile starts with the "Everyday" look; one that predates looks keeps exactly what
  // it had, as an own look ("My setup") in the deck's field vocabulary
  const bool fresh = !m_settings.contains("style") && !m_settings.contains("look");
  m_style = m_settings.value("style", "hardline").toString();
  if (!Looks::styles.contains(m_style))
    m_style = "hardline";
  m_palette = m_settings.value("palette", "phosphor").toString();
  if (!Looks::palettes.contains(m_palette))
    m_palette = "phosphor";
  m_language =
      m_settings.value("language", "en").toString() == "ru" ? "ru" : "en";
  m_looks.setLanguage(m_language);
  m_fingerprint.setLanguage(m_language);
  m_powerManager.setRussian(m_language == "ru");
  // dates and day names in QML (Qt.formatDate) follow the shell's language
  QLocale::setDefault(QLocale(m_language == "ru" ? QLocale::Russian : QLocale::English));
  m_textScale = qBound(.85, m_settings.value("textScale", 1.).toDouble(), 2.0);
  m_logicalSize = m_settings.value("logicalSize", 720).toInt();
  if (!QList<int>{0, 480, 576, 720}.contains(m_logicalSize))
    m_logicalSize = 720;
  m_vocabulary = m_settings.value("vocabulary", fresh ? "plain" : "field").toString() == "plain" ? "plain" : "field";
  m_infoEffects = m_settings.value("infoEffects", true).toBool();
  m_largeTargets = m_settings.value("a11y/largeTargets", false).toBool();
  m_stateMarks = m_settings.value("a11y/stateMarks", false).toBool();
  m_screenReader = m_settings.value("a11y/screenReader", false).toBool();
  m_adaptSun = m_settings.value("adaptive/sun", false).toBool();
  m_adaptNight = m_settings.value("adaptive/night", false).toBool();
  m_sunLook = m_settings.value("adaptive/sunLook", "sun").toString();
  m_nightLook = m_settings.value("adaptive/nightLook", "night").toString();
  m_adaptActive = m_settings.value("adaptive/active").toString();
  m_adaptReturn = m_settings.value("adaptive/return").toString();
  m_texture = m_settings.value("texture", true).toBool();
  m_flicker = m_settings.value("flicker", "touch").toString() == "always" ? "always" : "touch";
  m_motion = m_settings.value("motion", true).toBool();
  m_intensity = m_settings.value("intensity", "standard").toString();
  if (!intensities.contains(m_intensity)) m_intensity = "standard";
  loadPanel();
  // On the phone the dialer and messages take the first slots until the user arranges them
  if (m_phoneEnabled)
    m_favoriteIds = QStringList{"phone", "messages", "terminal", "files", "notes", "settings"};
  const auto savedFavorites = m_settings.value("favorites").toStringList();
  if (savedFavorites.size() == 6) {
    for (int i = 0; i < 6; ++i) {
      const auto &id = savedFavorites[i];
      if (builtinTool(id) ||
          (id.startsWith("desktop:") && id.endsWith(".desktop") &&
           id.size() < 512))
        m_favoriteIds[i] = id;
    }
  }
  m_device = deviceprofile::detect();
  m_privacy.setOwnLocation(m_location.enabled());
  m_privacy.setGnssSocket(m_device.value("location").toMap().value("gnssSocket").toString());
  if (const auto sensors = m_device.value("camera").toMap().value("sensors").toStringList(); !sensors.isEmpty())
    m_privacy.setCameraSensors(sensors);
  // a phone that is not square starts with the automatic grid (the output's own width)
  if (!m_settings.contains("logicalSize") && ownSession() && !m_device.value("display").toMap().value("square").toBool())
    m_logicalSize = 0;
  // the welcome guide: a fresh profile in the shell's own session (or asked for explicitly)
  m_firstRun = (fresh && ownSession() && !m_settings.value("setup/done").toBool()) || qEnvironmentVariable("FIELD_SIGNAL_WELCOME") == "1";
  m_look = m_settings.value("look").toString();
  if (fresh) {
    applyLook("everyday");
  } else {
    if (!m_looks.exists(m_look)) {
      // settings from before looks: they become an own look, nothing changes on screen
      m_heading = QVariantMap{{"case", "upper"}, {"decor", "auto"}, {"spacing", 0.6}};
      QVariantMap mine = currentLookData();
      mine.remove("id");
      mine["name"] = m_language == "ru" ? "Моя настройка" : "My setup";
      m_look = m_looks.save(mine);
      m_settings.setValue("look", m_look);
    }
    const auto data = m_looks.get(m_look);
    m_heading = data.value("heading").toMap();
    m_lookColors = data.value("colors").toMap();
    m_lookLabels = data.value("labels").toMap();
    m_lookWallpaper = data.value("wallpaper").toMap();
    m_lookModified = m_looks.modified(m_look);
    loadTheme();
    loadStrings();
    renderWallpaper();
  }
  connect(&m_powerManager, &Power::lightLevel, this, [this](double lux) {
    sampleLight(lux);
    if (m_keyLight.autoLevel() && m_keyLight.on()) m_titan.send({{"event", "light"}, {"lux", lux}});
  });
  // the keyboard backlight: titan-gestured owns it; the shell tells it the screen, the light, the settings
  connect(&m_keyLight, &KeyLight::edited, this, [this] { m_titan.send({{"event", "kbdlight"}}); });
  connect(&m_keyLight, &KeyLight::changed, this, &Shell::updateLightWanted);
  connect(&m_powerManager, &Power::screenChanged, this, &Shell::sendScreen);
  connect(&m_titan, &TitanLink::connectedChanged, this, &Shell::sendScreen);
  updateLightWanted();
  // only a slider moved by a person teaches automatic brightness (never the dimming or the lock)
  connect(&m_devices, &Devices::brightnessChosen, &m_powerManager, &Power::chooseBrightness);
  // the hardware: the battery log reads the shell's battery, rotation goes to the compositor
  m_hardware.battery = [this] { return std::pair<int, bool>{m_batteryLevel, m_charging}; };
  m_hardware.rotate = [this](const QString &transform) {
    if (!m_niri.enabled()) return;
    QProcess outputs;
    outputs.start("niri", {"msg", "--json", "outputs"});
    if (!outputs.waitForFinished(1500)) return;
    const auto names = QJsonDocument::fromJson(outputs.readAllStandardOutput()).object().keys();
    const auto output = m_device.value("display").toMap().value("output", names.value(0)).toString();
    if (!output.isEmpty()) QProcess::startDetached("niri", {"msg", "output", output, "transform", transform});
  };
  connect(&m_hardware, &Hardware::recordingFinished, this, [this](const QString &path) {
    m_notifications.Notify(trKey("screenRecording"), 0, "video", trKey("recordingSaved"), path, {}, {{"image-path", QString()}}, 8000);
  });
  if (ownSession()) m_hardware.start(phoneSession());
  // the authentication agent: the shell's own dialog; the system's agent when it cannot register
  connect(&m_polkit, &PolkitAgent::requested, this, [this] { returnToShell(); Q_EMIT raiseRequested(); });
  if (ownSession() && !m_polkit.start()) {
    for (const auto *agent : {"/usr/libexec/polkit-gnome-authentication-agent-1", "/usr/lib/polkit-gnome/polkit-gnome-authentication-agent-1",
                              "/usr/libexec/polkit-kde-authentication-agent-1", "/usr/lib/polkit-kde-authentication-agent-1"})
      if (QFileInfo(agent).isExecutable()) { QProcess::startDetached(agent, {}); break; }
  }
  // the location: the weather and the sunset follow the phone
  connect(&m_location, &Location::located, this, [this](double latitude, double longitude) {
    if (m_settings.value("weather/city").toString().isEmpty() || m_settings.value("weather/located").toBool()) {
      m_settings.setValue("weather/city", trKey("hereLocation"));
      m_settings.setValue("weather/located", true);
    }
    setPlace(latitude, longitude);
    m_weather.refresh();
  });
  // the place (a city typed, a position found) is what "Auto" shows: told even when the look in
  // force stays the same
  connect(&m_weather, &Weather::changed, this, [this] { checkAdaptive(); Q_EMIT adaptiveChanged(); });
  // a look renamed (the current one's name is shown in Settings and the label editor)
  connect(&m_looks, &Looks::changed, this, [this] { Q_EMIT appearanceChanged(); });
  const auto data =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
  QDir().mkpath(data);
  m_noteFile = data + "/field-notes.txt";
  QFile noteFile(m_noteFile);
  if (noteFile.open(QIODevice::ReadOnly))
    m_note = QString::fromUtf8(noteFile.readAll());
  m_noteStatus = "saved";
  m_noteTimer.setSingleShot(true);
  m_noteTimer.setInterval(500);
  connect(&m_noteTimer, &QTimer::timeout, this, &Shell::flushNote);
  m_appSelectPending.setSingleShot(true);
  m_appSelectPending.setInterval(AppSelectRepeatMs);
  connect(&m_appSelectPending, &QTimer::timeout, this, &Shell::appSelectTap);
  m_switchSettle.setSingleShot(true);
  m_switchSettle.setInterval(SwitchSettleMs);
  // the hotspot: the panel's mark, and a banner when it stops by itself (its VPN went down)
  connect(&m_hotspot, &Hotspot::changed, this, &Shell::statusChanged);
  connect(&m_hotspot, &Hotspot::notice, this, [this](const QString &key) { notify(trKey(key)); });
  // Bluetooth: on the phone the shell is the pairing agent (no other tray needed); a paired
  // device connecting by itself is allowed from a notification, wherever the person is
  if (deviceSession()) m_devices.becomeDefaultAgent();
  connect(&m_devices, &Devices::serviceRequested, this, &Shell::showBluetoothService);
  connect(&m_devices, &Devices::changed, this, [this] {
    if (m_btServiceNotice && m_devices.serviceRequest().isEmpty()) {   // answered, or bluetoothd gave up
      m_notifications.dismiss(m_btServiceNotice);
      m_btServiceNotice = 0;
    }
  });
  connect(&m_notifications, &Notifications::NotificationClosed, this, [this](uint id, uint) {
    if (id && id == m_btServiceNotice) { m_btServiceNotice = 0; m_devices.answerService(false); }
    if (id && id == m_portalNotice) m_portalNotice = 0;
  });
  // a network asking for a sign-in (a captive portal: a hotel's, a train's, a café's Wi-Fi): a
  // notification that opens its page, as Android and GNOME do; gone once the phone is online
  connect(&m_network, &Network::changed, this, [this] {
    const auto connectivity = m_network.state().value("connectivity").toString();
    if (connectivity == m_connectivity) return;
    m_connectivity = connectivity;
    if (connectivity == "portal")
      m_portalNotice = m_notifications.Notify(trKey("networkSettings"), m_portalNotice, "network-wireless", trKey("portalTitle"),
          trKey("portalBody"), {"default", trKey("portalLogin"), "login", trKey("portalLogin")}, {{"urgency", QVariant::fromValue(uchar(1))}}, 0);
    else if (m_portalNotice) { m_notifications.dismiss(m_portalNotice); m_portalNotice = 0; }
  });
  QTimer::singleShot(0, this, [this] { m_network.refresh(); });
  connect(&m_notifications, &Notifications::ActionInvoked, this, [this](uint id, const QString &action) {
    if (id && id == m_portalNotice) {
      m_portalNotice = 0;
      const auto url = m_network.state().value("portalUrl").toString();
      QDesktopServices::openUrl(QUrl(url.isEmpty() ? QString("http://nmcheck.gnome.org/check_network_status.txt") : url));
      return;
    }
    if (id && id == m_btServiceNotice) {
      m_btServiceNotice = 0;
      m_devices.answerService(action == "allow" || action == "always", action == "always");
      return;
    }
    if (id != m_batteryNotice || action != "saver") return;
    m_batteryNotice = 0;
    // the power section's data names the profiles it may set: read it first if it is not there
    auto saver = [this] { m_devices.perform("powerProfile", {{"id", "power-saver"}}); };
    if (m_devices.data().contains("power")) saver();
    else { m_devices.refresh("power"); QTimer::singleShot(1500, this, saver); }
  });
  connect(&m_switchSettle, &QTimer::timeout, this, [this] {
    // the switch settles: the program chosen is the most recent now
    const auto chosen = m_switchPos >= 0 && m_switchPos < m_switchOrder.size() ? m_switchOrder[m_switchPos] : QString();
    m_switchOrder.clear();
    m_switchPos = -1;
    if (!chosen.isEmpty() && chosen == currentTask()) touchTask(chosen);
    Q_EMIT taskSwitchChanged();
  });
  m_clockTimer.setSingleShot(true);
  m_clockTimer.setTimerType(Qt::PreciseTimer); // a coarse timer may fire before the minute changes
  connect(&m_clockTimer, &QTimer::timeout, this, &Shell::updateStatus);
  connect(this, &Shell::panelChanged, this, &Shell::updateStatus);
  connect(&m_powerWatch, &PowerWatch::changed, this, &Shell::updateStatus);   // a charger in or out: now
  m_messageTimer.setSingleShot(true);
  m_messageTimer.setInterval(4500);
  connect(&m_messageTimer, &QTimer::timeout, this, &Shell::dismissMessage);
  updateStatus();
  connect(&m_appWatch, &AppWatch::changed, this, [this] { loadApps(true); });
  loadApps();
  browse(QDir::homePath());
  refreshSystem();
}
Shell::~Shell() {
  stopRemote();   // first: the sources it serves are this shell's members
  flushNote();
  // members go in reverse order: m_devices outlives the phone layer and may still signal while
  // it stops its jobs — nothing may reach checkData() then
  disconnect(&m_devices, nullptr, this, nullptr);
  if (m_modem) disconnect(m_modem.get(), nullptr, this, nullptr);
}

void Shell::loadTheme() {
  // The palette (themes/palettes.json) is the light; the style (themes/<style>.json) may adjust
  // it — its own palettes and its selection rule (relay and paper select with a dark tint, the
  // others fill with the accent). A user file of the same name overrides known colors; the
  // look's own colors come last. Data only, never executable QML.
  auto mix = [](const QVariant &a, const QVariant &b, qreal t) {
    const QColor x(a.toString()), y(b.toString());
    return QColor::fromRgbF(x.redF() + (y.redF() - x.redF()) * t, x.greenF() + (y.greenF() - x.greenF()) * t,
                            x.blueF() + (y.blueF() - x.blueF()) * t).name();
  };
  auto overlay = [](QVariantMap &colors, const QVariantMap &values) {
    for (auto it = values.begin(); it != values.end(); ++it)
      if (QColor::isValidColorName(it.value().toString())) colors[it.key()] = it.value();
  };
  const auto userDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/themes/";
  auto palettes = readJson(":/themes/palettes.json").value("palettes").toMap();
  const auto userPalettes = readJson(userDir + "palettes.json");
  if (userPalettes.value("version").toInt() == 1) {
    const auto mine = userPalettes.value("palettes").toMap();
    for (auto it = mine.begin(); it != mine.end(); ++it) {
      auto colors = palettes.value(it.key()).toMap();
      if (colors.isEmpty()) continue;    // new palettes are a code change: the list is fixed
      overlay(colors, it.value().toMap());
      palettes[it.key()] = colors;
    }
  }
  m_theme = palettes.value(m_palette).toMap();
  const auto style = readJson(":/themes/" + m_style + ".json");
  overlay(m_theme, style.value("palettes").toMap().value(m_palette).toMap());
  const auto custom = readJson(userDir + m_style + ".json");
  if (custom.value("version").toInt() == 1) overlay(m_theme, custom.value("palettes").toMap().value(m_palette).toMap());
  const bool light = m_theme.value("light").toBool();
  if (style.value("selection").toString() == "tint" && !custom.value("palettes").toMap().value(m_palette).toMap().contains("selected")) {
    m_theme["selected"] = mix(m_theme["surface"], m_theme["accent"], light ? 0.16 : 0.12);
    m_theme["onSelected"] = m_theme["ink"];
  }
  overlay(m_theme, m_lookColors);
  // tokens a palette may leave out
  if (!m_theme.contains("success")) m_theme["success"] = m_theme["accent"];
  if (!m_theme.contains("warning")) m_theme["warning"] = m_theme["muted"];
  if (!m_theme.contains("info")) m_theme["info"] = m_theme["accent"];
  m_theme["focus"] = m_theme["accent"];
  m_theme["disabled"] = mix(m_theme["muted"], m_theme["bg"], 0.45);
  // the intensity tunes the palette: calm softens the contrast and the accent; night ops is its
  // own palette — dim red on black, for dark rooms and eyes adapted to them
  if (m_intensity == "calm" && !m_theme.isEmpty() && !light && m_palette != "contrast") {
    m_theme["accent"] = mix(m_theme["accent"], m_theme["muted"], 0.3);
    m_theme["selected"] = mix(m_theme["selected"], m_theme["muted"], 0.3);
    m_theme["line"] = mix(m_theme["line"], m_theme["bg"], 0.35);
    m_theme["ink"] = mix(m_theme["ink"], m_theme["muted"], 0.15);
  } else if (m_intensity == "nightops") {
    m_theme = {{"bg", "#040000"}, {"surface", "#110303"}, {"ink", "#c4382b"}, {"muted", "#7d241c"},
               {"accent", "#e8392a"}, {"line", "#3d0d09"}, {"selected", "#b52c20"},
               {"onSelected", "#040000"}, {"danger", "#ff7a3c"}, {"success", "#c4382b"}, {"warning", "#ff7a3c"},
               {"info", "#c4382b"}, {"focus", "#e8392a"}, {"disabled", "#4a150f"}, {"light", false}};
  }
  // effects as information: on a low battery (under 15 %, not charging) the accent fades
  // toward the muted ink — the whole interface quietly says "charge me"
  if (m_infoEffects && m_batteryLevel >= 0 && m_batteryLevel < 15 && !m_charging && m_intensity != "nightops") {
    m_theme["accent"] = mix(m_theme["accent"], m_theme["muted"], 0.55);
    m_theme["lowBattery"] = true;
  }
  m_theme["scrim"] = QColor(m_theme["bg"].toString()).name(QColor::HexRgb);
  m_theme["light"] = light && m_intensity != "nightops";
  m_theme["style"] = m_style;
}
const QStringList Shell::intensities{"calm", "standard", "overdrive", "nightops"};
void Shell::setIntensity(const QString &v) {
  if (v == m_intensity || !intensities.contains(v)) return;
  // night ops is quiet: do not disturb comes on with it and goes back to what it was
  if (v == "nightops") {
    m_settings.setValue("nightops/quietBefore", m_notifications.quiet());
    m_notifications.setQuiet(true);
  } else if (m_intensity == "nightops") {
    m_notifications.setQuiet(m_settings.value("nightops/quietBefore", false).toBool());
  }
  m_intensity = v;
  m_settings.setValue("intensity", v);
  loadTheme();
  renderWallpaper();
  lookChanged();
  Q_EMIT appearanceChanged();
}
// The words: the catalog (English under the language), then the plain vocabulary when chosen,
// then the look's own labels — what this look calls things
void Shell::loadStrings() {
  m_strings = readJson(":/translations/en.json");
  if (m_language != "en") {
    const auto translated = readJson(":/translations/" + m_language + ".json");
    for (auto it = translated.begin(); it != translated.end(); ++it)
      m_strings[it.key()] = it.value();
  }
  if (m_vocabulary == "plain") {
    const auto plain = readJson(":/translations/plain.json");
    const auto words = plain.value(m_language, plain.value("en")).toMap();
    for (auto it = words.begin(); it != words.end(); ++it) m_strings[it.key()] = it.value();
  }
  m_baseStrings = m_strings;
  const auto mine = m_lookLabels.value(m_language).toMap();
  for (auto it = mine.begin(); it != mine.end(); ++it)
    if (m_strings.contains(it.key())) m_strings[it.key()] = it.value();
}
// The alarm tone: pw-play in a loop, each pass at the volume the ramp has reached; the output
// raised to min_volume while it rings and given back after
void Shell::alarmSound(bool on, double volume) {
  m_alarmVolume = volume;
  if (!on) {
    m_alarmLoop = false;
    if (m_alarmSound.state() != QProcess::NotRunning) m_alarmSound.terminate();
    if (m_volumeBefore >= 0)
      QProcess::startDetached("wpctl", {"set-volume", "@DEFAULT_AUDIO_SINK@", QString::number(m_volumeBefore) + '%'});
    m_volumeBefore = -1;
    return;
  }
  if (m_alarmSound.state() != QProcess::NotRunning) return;   // the next pass takes the new volume
  if (!m_alarmLoop) {
    m_alarmLoop = true;
    const int minimum = m_alarms.settings().value("min_volume").toInt();
    QProcess get;
    get.start("wpctl", {"get-volume", "@DEFAULT_AUDIO_SINK@"});
    if (minimum > 0 && get.waitForFinished(1000)) {
      const auto m = QRegularExpression("Volume:\\s*([0-9.]+)").match(QString::fromUtf8(get.readAllStandardOutput()));
      const int current = m.hasMatch() ? qRound(m.captured(1).toDouble() * 100) : -1;
      if (current >= 0 && current < minimum) {
        m_volumeBefore = current;
        QProcess::startDetached("wpctl", {"set-volume", "@DEFAULT_AUDIO_SINK@", QString::number(minimum) + '%'});
      }
    }
  }
  auto file = m_alarms.settings().value("sound").toString();
  if (file.isEmpty() || !QFileInfo::exists(file)) file = "/usr/share/sounds/freedesktop/stereo/alarm-clock-elapsed.oga";
  m_alarmSound.start("pw-play", {"--volume", QString::number(qBound(0.05, volume, 1.0), 'f', 2), file});
}

QString Shell::trKey(const QString &key) const {
  return m_strings.value(key, key).toString();
}
void Shell::setPage(const QString &p) {
  if (!QStringList{"home", "tasks", "settings", "notes", "files", "system",
                   "apps", "favorites", "phone", "messages", "clock"}
           .contains(p) ||
      p == m_page)
    return;
  cancelSnapshot();
  if (m_page == "notes")
    flushNote();
  if (p == "tasks")
    m_overviewReturn = !m_niri.focusedTask().isEmpty() ? m_niri.focusedTask()
                       : m_tasks.contains(m_page)      ? m_page
                                                       : "home";
  const bool leavingFavorites = m_page == "favorites";
  m_page = p;
  if (m_tasks.contains(p)) {
    m_lastTask = p;
    m_overviewTask = p;
    touchTask(p);
    Q_EMIT taskSelectionChanged();
  }
  if (p == "home" || p == "favorites" || leavingFavorites)
    setQuery("");
  if (p == "system")
    refreshSystem();
  Q_EMIT pageChanged();
}
void Shell::setStyle(const QString &v) {
  if (v == m_style || !Looks::styles.contains(v))
    return;
  m_style = v;
  m_settings.setValue("style", v);
  loadTheme();
  lookChanged();
  Q_EMIT appearanceChanged();
}
void Shell::setPalette(const QString &v) {
  if (v == m_palette || !Looks::palettes.contains(v))
    return;
  m_palette = v;
  m_settings.setValue("palette", v);
  loadTheme();
  renderWallpaper();
  lookChanged();
  Q_EMIT appearanceChanged();
}
void Shell::setLanguage(const QString &v) {
  if (v == m_language || !QStringList{"en", "ru"}.contains(v))
    return;
  m_language = v;
  m_settings.setValue("language", v);
  m_looks.setLanguage(v);
  m_fingerprint.setLanguage(v);
  m_powerManager.setRussian(v == "ru");
  QLocale::setDefault(QLocale(v == "ru" ? QLocale::Russian : QLocale::English));
  loadStrings();
  Q_EMIT languageChanged();
  Q_EMIT favoritesChanged();
  filterApps();
  loadApps();
  refreshSystem();
}
// Navigation is the keys (◁ □), edge swipes and the dock: the panel carries status only
const QStringList Shell::panelItems{"clock", "media", "tray", "signal", "notifications", "battery"};
static const QStringList kPanelLeft{"clock", "media"};
static const QStringList kPanelRight{"tray", "signal", "notifications", "battery"};

void Shell::loadPanel() {
  const auto clean = [](QStringList items, QStringList &seen) {
    QStringList out;
    for (const auto &id : items)
      if (panelItems.contains(id) && !seen.contains(id)) { out << id; seen << id; }
    return out;
  };
  QStringList seen;
  m_panelLeft = clean(m_settings.value("panel/left", kPanelLeft).toStringList(), seen);
  m_panelRight = clean(m_settings.value("panel/right", kPanelRight).toStringList(), seen);
  // Layouts saved before the signal item existed get it once, first on the right
  if (m_settings.contains("panel/right") && m_settings.value("panel/version", 1).toInt() < 2) {
    if (!m_panelLeft.contains("signal") && !m_panelRight.contains("signal")) m_panelRight.prepend("signal");
    m_settings.setValue("panel/right", m_panelRight);
  }
  // …and the tray once, before the signal (version 3)
  if (m_settings.contains("panel/right") && m_settings.value("panel/version", 1).toInt() < 3) {
    if (!m_panelLeft.contains("tray") && !m_panelRight.contains("tray")) m_panelRight.prepend("tray");
    m_settings.setValue("panel/right", m_panelRight);
  }
  m_settings.setValue("panel/version", 3);
  m_panelHeight = m_settings.value("panel/height", "compact").toString() == "normal" ? "normal" : "compact";
  m_panelDate = m_settings.value("panel/date", false).toBool();
  m_panelGestures = m_settings.value("panel/gestures", true).toBool();
  // the two edges on their own (Settings → Gestures & shade); before, one switch for both
  m_edgeBack = m_settings.value("panel/edgeBack", m_panelGestures).toBool();
  m_edgeHome = m_settings.value("panel/edgeHome", m_panelGestures).toBool();
}
void Shell::savePanel() {
  m_settings.setValue("panel/left", m_panelLeft);
  m_settings.setValue("panel/right", m_panelRight);
  m_settings.setValue("panel/height", m_panelHeight);
  m_settings.setValue("panel/date", m_panelDate);
  m_settings.setValue("panel/gestures", m_panelGestures);
  m_settings.setValue("panel/edgeBack", m_edgeBack);
  m_settings.setValue("panel/edgeHome", m_edgeHome);
  Q_EMIT panelLayoutChanged();
}
QVariantMap Shell::panelLayout() const {
  QStringList hidden;
  for (const auto &id : panelItems)
    if (!m_panelLeft.contains(id) && !m_panelRight.contains(id)) hidden << id;
  return {{"left", m_panelLeft}, {"right", m_panelRight}, {"hidden", hidden},
          {"height", m_panelHeight}, {"date", m_panelDate}, {"gestures", m_edgeBack || m_edgeHome},
          {"edgeBack", m_edgeBack}, {"edgeHome", m_edgeHome}};
}
void Shell::setPanelItem(const QString &id, const QString &place) {
  if (!panelItems.contains(id) || !QStringList{"left", "right", "hidden"}.contains(place)) return;
  auto &target = place == "left" ? m_panelLeft : m_panelRight;
  if (place != "hidden" && target.contains(id)) return;
  m_panelLeft.removeAll(id);
  m_panelRight.removeAll(id);
  if (place != "hidden") target << id;
  savePanel();
}
void Shell::movePanelItem(const QString &id, int delta) {
  auto &side = m_panelLeft.contains(id) ? m_panelLeft : m_panelRight;
  const int from = side.indexOf(id), to = from + delta;
  if (from < 0 || to < 0 || to >= side.size()) return;
  side.move(from, to);
  savePanel();
}
void Shell::setPanelOption(const QString &key, const QVariant &value) {
  if (key == "height" && QStringList{"compact", "normal"}.contains(value.toString())) m_panelHeight = value.toString();
  else if (key == "date") m_panelDate = value.toBool();
  else if (key == "gestures") { m_panelGestures = m_edgeBack = m_edgeHome = value.toBool(); }
  else if (key == "edgeBack") { m_edgeBack = value.toBool(); m_panelGestures = m_edgeBack || m_edgeHome; }
  else if (key == "edgeHome") { m_edgeHome = value.toBool(); m_panelGestures = m_edgeBack || m_edgeHome; }
  else return;
  savePanel();
}
void Shell::resetPanel() {
  m_settings.remove("panel");
  loadPanel();
  Q_EMIT panelLayoutChanged();
}
void Shell::setShadeOpen(bool open) {
  if (!m_shadeAvailable) open = false;
  if (open == m_shadeOpen) return;
  m_shadeOpen = open;
  if (open)   // fresh state for the toggles and sliders
    for (const auto *section : {"network", "bluetooth", "audio", "display"}) m_devices.refresh(section);
  Q_EMIT shadeChanged();
}
QVariantMap Shell::signalStatus() const {
  if (!m_phoneEnabled || !m_modem->service()) return {};
  QVariantList slots;   // one indicator per modem (§6.1), each updated by its own modem only
  QString technology;
  for (auto *l : m_modem->lines()) {
    if (l->slot() > 2 && !l->present()) continue;
    if (technology.isEmpty()) technology = l->technology();
    slots << QVariantMap{{"slot", l->slot()}, {"tag", l->tag()}, {"bars", l->bars()},
                         {"technology", l->technology()}, {"indicator", l->indicator()},
                         {"recent", l->signalRecent()}, {"roaming", l->roaming()}, {"color", l->color()},
                         {"present", l->present()}, {"label", l->label()}};
  }
  const auto data = m_devices.data().value("network").toMap().value("mobileData").toMap();
  auto *sim1 = m_modem->lineFor(1);
  const bool connected = data.value("active").toBool() && sim1 && sim1->registered();
  int bars = 0;
  for (const auto &v : slots) bars = qMax(bars, v.toMap()["bars"].toInt());
  return {{"technology", technology}, {"operator", m_modem->operatorName()}, {"sim", m_modem->available()},
          {"bars", bars}, {"slots", slots}, {"data", connected}, {"dataStalled", m_dataStalled},
          {"airplane", m_modem->airplane()}};
}
QVariantList Shell::bluetoothStatus() const {
  QVariantList connected;
  for (const auto &v : m_devices.data().value("bluetooth").toMap().value("devices").toList()) {
    const auto d = v.toMap();
    if (!d.value("connected").toBool()) continue;
    // the kind from BlueZ's Icon (audio-headphones, audio-headset, input-keyboard, phone …)
    const auto icon = d.value("icon").toString();
    connected << QVariantMap{{"name", d.value("name")}, {"battery", d.value("battery", -1).toInt()},
                             {"kind", icon.startsWith("audio") ? "audio" : icon.startsWith("input") ? "input" : "other"}};
  }
  return connected;
}
QVariantMap Shell::wifiStatus() const {
  const auto net = m_devices.data().value("network").toMap();
  if (!net.value("wifiEnabled").toBool()) return {};
  QVariantMap active;
  for (const auto &v : net.value("networks").toList())
    if (v.toMap().value("active").toBool()) { active = v.toMap(); break; }
  bool connected = false;
  for (const auto &v : net.value("devices").toList()) {
    const auto d = v.toMap();
    if (d.value("type") == "wifi" && d.value("state") == "connected") connected = true;
  }
  if (!connected) return {{"connected", false}};
  const auto connectivity = net.value("connectivity").toString();
  return {{"connected", true}, {"signal", active.value("signal", 0).toInt()}, {"ssid", active.value("ssid").toString()},
          // NetworkManager's own check: limited or a captive portal — Wi-Fi up, no internet through it
          {"limited", connectivity == "limited" || connectivity == "portal" || connectivity == "none"}};
}
bool Shell::eventFilter(QObject *watched, QEvent *event) {
  switch (event->type()) {
  case QEvent::KeyPress:
  case QEvent::MouseButtonPress:
  case QEvent::TouchBegin:
  case QEvent::Wheel:
    m_livelyTimer.start();
    if (!m_lively) {
      m_lively = true;
      Q_EMIT livelyChanged();
    }
    break;
  default:
    break;
  }
  return QObject::eventFilter(watched, event);
}
void Shell::checkData() {
  // §7: SIM 1 on its network, data switched on by the user, no connection for 30 s
  if (!m_modem) return;
  auto *sim1 = m_modem->lineFor(1);
  if (sim1) m_devices.setDataSim(sim1->iccid());
  const auto data = m_devices.data().value("network").toMap().value("mobileData").toMap();
  const bool wanted = tomlfile::read(tomlfile::titanConfig("phone")).value("data") == "true";
  const bool waiting = m_phoneEnabled && wanted && sim1 && sim1->registered() && !data.isEmpty() &&
                       !data.value("active").toBool() && !m_modem->airplane();
  if (!waiting) {
    m_dataStall.stop();
    if (m_dataStalled) { m_dataStalled = false; Q_EMIT statusChanged(); }
  } else if (!m_dataStall.isActive() && !m_dataStalled)
    m_dataStall.start();
}
void Shell::retryData() {
  // one attempt per tap: no endless retries, no service restarts, no SIM switch (§7)
  m_dataStalled = false;
  m_dataStall.stop();
  m_devices.perform("mobileData", {{"enabled", true}});
  Q_EMIT statusChanged();
}
QVariantMap Shell::callStatus() const {
  const auto call = m_modem->activeCall();
  if (call.value("path").toString().isEmpty()) return {};
  const auto number = call.value("Number").toString();
  const auto name = m_contacts->nameFor(number);
  const bool dual = m_modem->dual() || m_modem->lines().size() > 2;
  return {{"state", call.value("stateName")}, {"number", number}, {"name", name != number ? name : QString()},
          {"since", m_telephony->activeSince()}, {"speaker", m_telephony->speaker()},
          {"speakerAvailable", m_telephony->speakerAvailable()},
          {"sim", dual ? call.value("lineTitle").toString() : QString()}, {"slot", call.value("slot")}};
}
bool Shell::callAction(const QString &action) {
  const auto path = m_modem->activeCall().value("path").toString();
  if (path.isEmpty()) return false;
  if (action == "answer") m_modem->accept(path);
  else if (action == "hangup") m_modem->hangup(path);
  else if (action == "speaker") m_telephony->setSpeaker(!m_telephony->speaker());
  else if (action == "silence") return m_telephony->silence();
  else return false;
  return true;
}
void Shell::setTextScale(qreal v) {
  v = qBound(.85, v, 2.0);
  if (qFuzzyCompare(v, m_textScale))
    return;
  m_textScale = v;
  m_settings.setValue("textScale", v);
  lookChanged();
  Q_EMIT appearanceChanged();
}
// 0: automatic — the design grid follows the output (any phone, tablet or monitor)
void Shell::setLogicalSize(int v) {
  if (v == m_logicalSize || !QList<int>{0, 480, 576, 720}.contains(v))
    return;
  m_logicalSize = v;
  m_settings.setValue("logicalSize", v);
  Q_EMIT appearanceChanged();
}
void Shell::setTexture(bool v) {
  if (v == m_texture)
    return;
  m_texture = v;
  m_settings.setValue("texture", v);
  lookChanged();
  Q_EMIT appearanceChanged();
}
void Shell::setFlicker(const QString &mode) {
  if ((mode != "always" && mode != "touch") || mode == m_flicker) return;
  m_flicker = mode;
  m_settings.setValue("flicker", mode);
  lookChanged();
  Q_EMIT appearanceChanged();
}
void Shell::rest() {
  m_livelyTimer.stop();
  if (!m_lively) return;
  m_lively = false;
  Q_EMIT livelyChanged();
}
void Shell::setMotion(bool v) {
  if (v == m_motion)
    return;
  m_motion = v;
  m_settings.setValue("motion", v);
  lookChanged();
  Q_EMIT appearanceChanged();
}

void Shell::updateStatus() {
  const auto now = QDateTime::currentDateTime();
  const auto clock = now.toString("HH:mm");
  const bool timeChanged = clock != m_clock || now.date() != m_dateTime.date()
                           || now.offsetFromUtc() != m_dateTime.offsetFromUtc();
  m_clock = clock;
  if (timeChanged) m_dateTime = now;
  const auto oldPower = m_power;
  const int oldLevel = m_batteryLevel;
  const bool oldCharging = m_charging;
  const bool oldPlugged = m_plugged;
  m_power = "AC";
  m_batteryLevel = -1;
  m_charging = false;
  m_plugged = false;
  bool fast = false, battery = false;
  int minutesToFull = -1;
  const QDir power(qEnvironmentVariable("FIELD_SIGNAL_POWER_SUPPLY", "/sys/class/power_supply"));
  auto read = [&power](const QString &entry, const char *file) {
    QFile f(power.filePath(entry + '/' + QLatin1String(file)));
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll().trimmed()) : QString();
  };
  for (const auto &entry : power.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::System)) {
    const auto type = read(entry, "type");
    if (type != "Battery") {
      // a charger: mains, USB (the port's own source too); "Fast" is the charger's word for it
      if ((type == "Mains" || type.startsWith("USB")) && read(entry, "online") == "1") m_plugged = true;
      if (read(entry, "charge_type") == "Fast") fast = true;
      continue;
    }
    if (battery) continue;      // the first battery is the phone's
    battery = true;
    const auto capacity = read(entry, "capacity");
    if (!capacity.isEmpty()) {
      m_power = capacity + "%";
      m_batteryLevel = capacity.toInt();
    }
    const auto state = read(entry, "status");
    m_charging = state == "Charging" || state == "Full";
    bool ok = false;
    const int seconds = read(entry, "time_to_full_now").toInt(&ok);
    if (ok && seconds > 0) minutesToFull = (seconds + 59) / 60;
  }
  // a charger plugged in (not the first reading): the screen wakes as on Android and shows it
  if (m_powerRead && m_plugged && !oldPlugged) {
    if (!m_powerManager.screenOn()) m_powerManager.wake();
    Q_EMIT chargeStarted({{"level", m_batteryLevel}, {"charging", m_charging}, {"fast", fast && m_charging},
                          {"minutesToFull", m_charging ? minutesToFull : -1}});
  }
  m_powerRead = true;
  // the low-battery fade crosses its line: the palette changes
  auto low = [](int level, bool charging) { return level >= 0 && level < 15 && !charging; };
  if (low(oldLevel, oldCharging) != low(m_batteryLevel, m_charging)) {
    loadTheme();
    Q_EMIT appearanceChanged();
  }
  if (oldLevel != m_batteryLevel || oldCharging != m_charging || oldPlugged != m_plugged) checkBatteryWarning();
  if (oldLevel != m_batteryLevel || oldCharging != m_charging) { Q_EMIT statusChanged(); Q_EMIT batteryChanged(); }
  if (timeChanged) Q_EMIT clockChanged();
  if (timeChanged || m_power != oldPower) Q_EMIT statusChanged();
  if (timeChanged) { checkAdaptive(now); checkQuietHours(now.time()); }
  // the Wi-Fi bars: NetworkManager's monitor tells connections, not the signal (its cached scan)
  if (timeChanged && m_wifi.value("connected").toBool() && m_powerManager.screenOn() && panelActive())
    m_devices.refresh("network");
  // The separate panel still needs time updates while the main window is hidden.
  if (m_active || panelActive())
    m_clockTimer.start(60000 - QDateTime::currentMSecsSinceEpoch() % 60000);
  else
    m_clockTimer.stop();
}
void Shell::setActive(bool active) {
  if (m_active == active) return;
  m_active = active;
  updateStatus();
}

QString Shell::taskName(const QString &id) const {
  if (id.startsWith("window:")) {
    const auto info = windowInfo(id);
    const auto title = info.value("title").toString();
    return title.isEmpty()
               ? info.value("appId", trKey("untitledWindow")).toString()
               : title;
  }
  return trKey(id);
}
QString Shell::taskDetail(const QString &id) const {
  if (id.startsWith("window:"))
    return windowInfo(id).value("appId").toString();
  if (id == "notes")
    return m_note.isEmpty() ? trKey("localNotes")
                            : m_note.section('\n', 0, 0).left(80);
  if (id == "files")
    return m_filePath;
  if (id == "system")
    return QSysInfo::machineHostName();
  if (id == "phone") {
    QStringList lines;
    for (auto *l : m_modem->lines())
      if (l->present()) lines << l->tag() + (l->registered() ? " " + l->label() : " ·");
    return lines.isEmpty() ? trKey("noModem") : lines.join(" / ");
  }
  if (id == "messages")
    return m_history->unread() ? trKey("unreadMessages").arg(m_history->unread()) : trKey("noNewMessages");
  if (id == "clock")
    return m_alarms.next() ? QDateTime::fromMSecsSinceEpoch(m_alarms.next()).toString("ddd HH:mm") : trKey("noAlarms");
  return {};
}
void Shell::openTask(const QString &id) {
  cancelSnapshot();
  if (id.startsWith("window:")) {
    if (m_niri.contains(id)) {
      flushNote();
      m_niri.focus(id);
    }
    return;
  }
  if (id == "settings") {
    openSettings();
    return;
  }
  if (id == "apps") {
    setPage(id);
    if (sessionMode())
      returnToShell();
    return;
  }
  if (id == "terminal") {
    launchTerminal();
    return;
  }
  if (!QStringList{"notes", "files", "system", "phone", "messages", "clock"}.contains(id))
    return;
  if (!m_tasks.contains(id)) {
    m_tasks.prepend(id);
    Q_EMIT tasksChanged();
  }
  setPage(id);
  if (sessionMode())
    returnToShell();
}
QVariantMap Shell::taskEntry(const QString &id) const {
  if (!id.startsWith("window:")) return {{"icon", id}, {"name", taskName(id)}};
  // the window's program: its desktop file by app id (or StartupWMClass), for the icon and name
  const auto appId = windowInfo(id).value("appId").toString();
  if (!appId.isEmpty())
    for (const auto &item : m_apps) {
      const auto row = item.toMap();
      auto desktop = row.value("id").toString().mid(8);   // desktop:<id>.desktop
      if (desktop.endsWith(".desktop")) desktop.chop(8);
      if (desktop.compare(appId, Qt::CaseInsensitive) == 0 || row.value("wmClass").toString().compare(appId, Qt::CaseInsensitive) == 0
          || desktop.section('.', -1).compare(appId, Qt::CaseInsensitive) == 0)
        return {{"icon", "app"}, {"iconName", row.value("iconName")}, {"name", row.value("name")}};
    }
  return {{"icon", "app"}, {"name", appId.isEmpty() ? taskName(id) : appId.section('.', -1)}};
}
void Shell::closeAllTasks() {
  // windows are asked (an editor may keep its window for a save dialog); sections just go
  for (const auto &id : QStringList(m_tasks)) closeTask(id);
}
void Shell::closeTask(const QString &id) {
  if (id.startsWith("window:")) {
    m_niri.close(id); // No optimistic removal: the application can refuse or
                      // show a save dialog.
    return;
  }
  if (id == "notes")
    flushNote();
  const int oldIndex = overviewIndex();
  if (!m_tasks.removeOne(id))
    return;
  if (m_overviewTask == id)
    m_overviewTask =
        m_tasks.isEmpty()
            ? QString()
            : m_tasks[qBound(0, oldIndex, int(m_tasks.size()) - 1)];
  if (m_lastTask == id)
    m_lastTask = m_overviewTask;
  if (m_overviewReturn == id)
    m_overviewReturn = "home";
  Q_EMIT tasksChanged();
  Q_EMIT taskSelectionChanged();
  if (m_page == id)
    setPage("tasks");
}

// A program opens a new window on every tap only when that is its nature: a terminal (one
// window per job). A desktop file that says it has a single main window never does.
static bool manyWindowsByDefault(GDesktopAppInfo *app) {
  if (g_desktop_app_info_get_boolean(app, "SingleMainWindow")) return false;
  const QString categories = QString::fromUtf8(g_desktop_app_info_get_categories(app));
  return categories.split(';').contains("TerminalEmulator");
}
void Shell::loadApps(bool quiet) {
  // quiet: the watcher's reload — the list stays as it is (no "loading") until the new one is ready
  if (!quiet) {
    m_appsLoading = true;
    Q_EMIT searchChanged();
  }
  const auto request = ++m_appRequest;
  const auto lang = m_language;
  auto *watcher = new QFutureWatcher<QVariantList>(this);
  connect(watcher, &QFutureWatcher<QVariantList>::finished, this,
          [this, watcher, request] {
            const auto apps = watcher->result();
            watcher->deleteLater();
            if (request != m_appRequest)
              return;
            const bool same = apps == m_apps, wasLoading = m_appsLoading;
            m_appsLoading = false;
            if (same) {        // a watched directory changed, the list did not
              if (wasLoading) Q_EMIT searchChanged();
              return;
            }
            m_apps = apps;
            filterApps();
            Q_EMIT favoritesChanged();
          });
  const auto iconThemes = iconpath::themes(QIcon::themeName());
  watcher->setFuture(QtConcurrent::run([lang, iconThemes] {
    QVariantList rows;
    GList *apps = g_app_info_get_all();
    for (GList *l = apps; l; l = l->next) {
      auto *app = G_APP_INFO(l->data);
      if (!g_app_info_should_show(app) || !G_IS_DESKTOP_APP_INFO(app))
        continue;
      const char *file =
          g_desktop_app_info_get_filename(G_DESKTOP_APP_INFO(app));
      if (!file)
        continue;
      QString name = QString::fromUtf8(g_app_info_get_display_name(app));
      GKeyFile *key = g_key_file_new();
      if (g_key_file_load_from_file(key, file, G_KEY_FILE_KEEP_TRANSLATIONS,
                                    nullptr)) {
        char *localized = g_key_file_get_locale_string(
            key, "Desktop Entry", "Name", lang.toUtf8().constData(), nullptr);
        if (localized) {
          name = QString::fromUtf8(localized);
          g_free(localized);
        }
      }
      g_key_file_unref(key);
      const char *description = g_app_info_get_description(app);
      QString iconName;
      if (GIcon *icon = g_app_info_get_icon(app)) {
        char *text = g_icon_to_string(icon);
        iconName = QString::fromUtf8(text ? text : "");
        g_free(text);
      }
      const char *desktopId = g_app_info_get_id(app);
      if (!desktopId)
        continue;
      rows.append(QVariantMap{
          {"id", "desktop:" + QString::fromUtf8(desktopId)},
          {"name", name},
          {"detail", description ? QString::fromUtf8(description) : QString()},
          {"kind", "external"},
          {"icon", "app"},
          {"wmClass", QString::fromUtf8(g_desktop_app_info_get_startup_wm_class(G_DESKTOP_APP_INFO(app)))},
          {"manyWindows", manyWindowsByDefault(G_DESKTOP_APP_INFO(app))},
          {"iconName", iconpath::find(iconName, iconThemes)}});
    }
    g_list_free_full(apps, g_object_unref);
    std::sort(
        rows.begin(), rows.end(), [](const QVariant &a, const QVariant &b) {
          return QString::localeAwareCompare(a.toMap()["name"].toString(),
                                             b.toMap()["name"].toString()) < 0;
        });
    return rows;
  }));
}
void Shell::setQuery(const QString &v) {
  if (m_query == v)
    return;
  m_query = v;
  filterApps();
}
void Shell::filterApps() {
  QVariantList all;
  QStringList tools{"clock", "notes", "files", "system", "settings", "terminal", "apps"};
  if (m_phoneEnabled)
    tools = QStringList{"phone", "messages"} + tools;
  for (const auto &id : tools)
    all.append(QVariantMap{
        {"id", id},
        {"name", trKey(id)},
        {"detail", trKey(id == "terminal" ? (sessionMode() ? "sessionWindow"
                                                           : "externalWindow")
                                          : "builtIn")},
        {"kind", "builtin"},
        {"icon", id}});
  all.append(m_apps);
  m_results.clear();
  const auto needle = m_query.trimmed();
  // the command line: actions first (a sum, a timer, wifi off, позвонить …), then programs
  m_commands = commands::parse(needle, [this](const QString &name) {
    QList<commands::Person> people;
    if (!m_phoneEnabled) return people;
    for (const auto &v : m_contacts->search(name, 5))
      for (const auto &p : v.toMap()["phones"].toList())
        people << commands::Person{v.toMap()["name"].toString(), p.toMap()["number"].toString()};
    return people;
  });
  for (int i = 0; i < m_commands.size(); ++i) {
    const auto &c = m_commands[i];
    // a conversion reads "5 km = 3.11 mi", in the shell's unit names
    const auto title = c.args.contains("unit")
        ? c.args["input"].toString() + ' ' + trKey("unit_" + c.args["fromUnit"].toString()) + " = " + c.titleArg + ' ' + trKey("unit_" + c.args["unit"].toString())
        : trKey(c.titleKey).arg(c.titleArg.isEmpty() ? QString() : trKey(c.titleArg) == c.titleArg ? c.titleArg : trKey(c.titleArg));
    m_results.append(QVariantMap{{"id", "command:" + QString::number(i)}, {"kind", "command"}, {"icon", c.glyph},
                                 {"name", title},
                                 {"detail", trKey(c.action == "copy" ? "cmdCopyHint" : "cmdHint")}});
  }
  for (const auto &v : all) {
    const auto row = v.toMap();
    if (needle.isEmpty() ||
        row["name"].toString().contains(needle, Qt::CaseInsensitive) ||
        row["detail"].toString().contains(needle, Qt::CaseInsensitive))
      m_results.append(row);
  }
  // beyond programs: people, the notes, files at home, and the settings
  if (needle.size() >= 2) {
    for (const auto &v : m_contacts->search(needle, 4)) {
      const auto person = v.toMap();
      const auto phones = person["phones"].toList();
      if (phones.isEmpty()) continue;
      const auto number = phones.first().toMap()["number"].toString();
      m_results.append(QVariantMap{{"id", "contact:" + number}, {"kind", "contact"}, {"icon", "phone"},
                                   {"name", person["name"]}, {"detail", number + " · " + trKey("searchContactHint")}});
    }
    int notes = 0;
    const auto lines = m_note.split('\n');
    for (int i = 0; i < lines.size() && notes < 3; ++i)
      if (lines[i].contains(needle, Qt::CaseInsensitive)) {
        m_results.append(QVariantMap{{"id", "note:" + QString::number(i)}, {"kind", "note"}, {"icon", "notes"},
                                     {"name", lines[i].trimmed().left(120)}, {"detail", trKey("localNotes")}});
        ++notes;
      }
    if (m_fileQuery == needle)
      for (const auto &f : m_fileHits) m_results.append(f);
    else searchFiles(needle);
  }
  if (needle.size() >= 3)
    m_results.append(QVariantMap{{"id", "settings-search:" + needle}, {"kind", "settings"}, {"icon", "settings"},
                                 {"name", trKey("searchInSettings").arg(needle)}, {"detail", trKey("settings")}});
  Q_EMIT searchChanged();
}

// file names under home (three levels, hidden folders skipped), in the background; the results
// join the list when they arrive, if the query is still the same
void Shell::searchFiles(const QString &needle) {
  m_fileQuery = needle;
  m_fileHits.clear();
  const auto request = ++m_fileSearch;
  auto *watcher = new QFutureWatcher<QVariantList>(this);
  connect(watcher, &QFutureWatcher<QVariantList>::finished, this, [this, watcher, request, needle] {
    watcher->deleteLater();
    if (request != m_fileSearch || m_query.trimmed() != needle) return;
    m_fileHits = watcher->result();
    if (!m_fileHits.isEmpty()) filterApps();
  });
  const auto home = QDir::homePath();
  watcher->setFuture(QtConcurrent::run([home, needle] {
    QVariantList hits;
    int seen = 0;
    QList<QPair<QString, int>> queue{{home, 0}};
    while (!queue.isEmpty() && seen < 4000 && hits.size() < 5) {
      const auto [dir, depth] = queue.takeFirst();
      for (const auto &info : QDir(dir).entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot, QDir::Name)) {
        if (++seen > 4000) break;
        if (info.isDir() && depth < 3 && !info.isSymLink()) queue.append({info.absoluteFilePath(), depth + 1});
        if (info.fileName().contains(needle, Qt::CaseInsensitive) && hits.size() < 5)
          hits << QVariantMap{{"id", "file:" + info.absoluteFilePath()}, {"kind", "file"}, {"icon", info.isDir() ? "files" : "notes"},
                              {"name", info.fileName()}, {"detail", "~/" + QDir(home).relativeFilePath(info.absolutePath())}};
      }
    }
    return hits;
  }));
}
void Shell::launchResult(int index) {
  if (index < 0 || index >= m_results.size())
    return;
  const auto id = m_results[index].toMap()["id"].toString();
  if (id.startsWith("command:")) { runCommand(id.mid(8).toInt()); return; }
  if (id.startsWith("contact:")) { setQuery(""); m_history->openThread(id.mid(8)); openTask("messages"); return; }
  if (id.startsWith("note:")) { setQuery(""); openTask("notes"); return; }
  if (id.startsWith("file:")) {
    const QFileInfo info(id.mid(5));
    setQuery("");
    if (info.isDir()) { browse(info.absoluteFilePath()); openTask("files"); }
    else QDesktopServices::openUrl(QUrl::fromLocalFile(info.absoluteFilePath()));
    return;
  }
  if (id.startsWith("settings-search:")) {
    const auto text = id.mid(16);
    setQuery("");
    openSettings("search:" + text);
    return;
  }
  launchApp(id);
}
// What a command of the home search does (src/commands.cpp parses it)
void Shell::runCommand(int index) {
  if (index < 0 || index >= m_commands.size()) return;
  const auto c = m_commands[index];
  const auto &a = c.args;
  auto done = [this](const QString &key, const QString &arg = {}) { setQuery(""); notify(trKey(key).arg(arg)); };
  const auto net = m_devices.data().value("network").toMap();
  const auto adapters = m_devices.data().value("bluetooth").toMap().value("adapters").toList();
  const auto bt = adapters.isEmpty() ? QVariantMap() : adapters.first().toMap();
  if (c.action == "copy") {
    if (auto *clip = QGuiApplication::clipboard()) clip->setText(a["text"].toString());
    done("cmdCopied", a["text"].toString());
  } else if (c.action == "timer") {
    m_alarms.startTimer(a["seconds"].toInt());
    done("cmdTimerStarted", c.titleArg);
  } else if (c.action == "alarm") {
    m_alarms.addAlarm(a["time"].toString(), {}, QString());
    done("cmdAlarmSet", a["time"].toString());
  } else if (c.action == "radio") {
    const auto radio = a["radio"].toString();
    const bool current = radio == "wifi" ? net["wifiEnabled"].toBool() : radio == "data" ? net["mobileEnabled"].toBool() : bt["powered"].toBool();
    const bool on = a.contains("on") ? a["on"].toBool() : !current;
    if (radio == "wifi") m_devices.perform("wifiPower", {{"enabled", on}});
    else if (radio == "data") m_devices.perform("mobilePower", {{"enabled", on}});
    else if (!bt.isEmpty()) m_devices.perform("bluetoothPower", {{"id", bt["path"]}, {"enabled", on}});
    done(on ? "cmdRadioOnDone" : "cmdRadioOffDone", radio == "data" ? trKey("mobileData") : radio == "wifi" ? "Wi-Fi" : "Bluetooth");
  } else if (c.action == "airplane") {
    const bool off = !net["wifiEnabled"].toBool() && !net["mobileEnabled"].toBool();
    m_devices.perform("wifiPower", {{"enabled", off}});
    m_devices.perform("mobilePower", {{"enabled", off}});
    if (!off && !bt.isEmpty()) m_devices.perform("bluetoothPower", {{"id", bt["path"]}, {"enabled", false}});
    done(off ? "cmdAirplaneOff" : "cmdAirplaneOn");
  } else if (c.action == "dnd") {
    m_notifications.setQuiet(!m_notifications.quiet());
    done(m_notifications.quiet() ? "cmdDndOn" : "cmdDndOff");
  } else if (c.action == "ringer") {
    m_notifications.setPreference("ringer", a["mode"]);
    done("cmdRingerDone", trKey("ringer_" + a["mode"].toString()));
  } else if (c.action == "intensity") {
    setIntensity(a["mode"].toString());
    done("cmdIntensityDone", trKey("intensity_" + a["mode"].toString()));
  } else if (c.action == "lock") {
    setQuery("");
    m_devices.perform("lock");
  } else if (c.action == "screenshot") {
    setQuery("");
    QTimer::singleShot(500, this, [this] { m_devices.perform("screenshot"); });   // the search line gone first
  } else if (c.action == "call") {
    setQuery("");
    if (m_phoneEnabled) { presentPage("phone"); m_telephony->call(a["number"].toString()); }
  } else if (c.action == "sms") {
    setQuery("");
    // the page first (the loader makes it now), then the draft for its reply line
    if (m_phoneEnabled) { m_history->openThread(a["number"].toString()); presentPage("messages"); Q_EMIT messageDraftRequested(a["number"].toString(), a["text"].toString()); }
  } else if (c.action == "settings") {
    setQuery("");
    const auto text = a["search"].toString();
    openSettings(text.isEmpty() ? QString() : "search:" + text);
  }
}
QString Shell::windowForApp(const QString &desktopEntry, const QString &name) const {
  const auto all = windowsForApp(desktopEntry, name);
  return all.isEmpty() ? QString() : all.first();
}
QStringList Shell::windowsForApp(const QString &desktopEntry, const QString &name) const {
  // "org.telegram.desktop" is an id that ends in ".desktop" itself: both readings are tried
  QStringList entries;
  if (!desktopEntry.isEmpty()) entries << desktopEntry;
  if (desktopEntry.endsWith(".desktop")) entries << desktopEntry.chopped(8);
  QStringList wmClasses;
  for (const auto &item : m_apps)
    for (const auto &entry : entries)
      if (item.toMap().value("id").toString() == "desktop:" + entry + ".desktop")
        wmClasses << item.toMap().value("wmClass").toString();
  QStringList found;
  for (const auto &row : windowTasks()) {
    const auto w = row.toMap();
    const auto appId = w.value("appId").toString();
    if (appId.isEmpty()) continue;
    const auto same = [&appId](const QString &other) { return !other.isEmpty() && other.compare(appId, Qt::CaseInsensitive) == 0; };
    const bool byEntry = std::any_of(entries.begin(), entries.end(), [&](const QString &e) { return same(e) || same(e.section('.', -1)); });
    if (byEntry || std::any_of(wmClasses.begin(), wmClasses.end(), same) || same(name) ||
        (!name.isEmpty() && taskEntry(w.value("id").toString()).value("name").toString().compare(name, Qt::CaseInsensitive) == 0))
      found << w.value("id").toString();
  }
  // the most recently used first (the recents' order)
  std::stable_sort(found.begin(), found.end(), [this](const QString &a, const QString &b) {
    const auto at = [this](const QString &id) { const int i = m_tasks.indexOf(id); return i < 0 ? INT_MAX : i; };
    return at(a) < at(b);
  });
  return found;
}
bool Shell::appManyWindows(const QString &id) const {
  const auto key = "windows/" + id.mid(8);
  if (m_settings.contains(key)) return m_settings.value(key).toBool();
  return appInfo(id).value("manyWindows").toBool();
}
void Shell::setAppManyWindows(const QString &id, bool many) {
  if (!id.startsWith("desktop:")) return;
  const auto key = "windows/" + id.mid(8);
  if (many == appInfo(id).value("manyWindows").toBool()) m_settings.remove(key);   // back to the default
  else m_settings.setValue(key, many);
}
QVariantMap Shell::appWindows(const QString &id) const {
  const auto row = appInfo(id);
  const bool external = row.value("kind") == "external" && id.startsWith("desktop:");
  const auto windows = external ? windowsForApp(id.mid(8), row.value("name").toString()) : QStringList();
  return {{"count", windows.size()}, {"windows", windows}, {"many", external && appManyWindows(id)},
          {"external", external && row.value("available").toBool()}, {"name", row.value("name")}};
}
void Shell::launchNewWindow(const QString &id) {
  if (appInfo(id).value("kind") == "external") startApp(id);
  else launchApp(id);
}
void Shell::updateRingHold() {
  // a call ringing in keeps the screen on (no dimming, no blanking) until it is answered or gone
  const bool ringing = m_telephony->ringing();
  if (ringing == m_ringHold) return;
  m_ringHold = ringing;
  m_powerManager.hold(m_alarmHold || m_ringHold);
}
void Shell::updateProximity() {
  const auto state = m_modem->activeCall().value("stateName").toString();
  const bool call = !state.isEmpty() && state != "ringing-in" && state != "waiting" && state != "terminated";
  // the sensor at the ear only: not on the speaker, a wired or a Bluetooth headset (§4.4)
  m_proximity.setWanted(m_phoneEnabled && call && m_telephony->atEar());
}
void Shell::showBluetoothService() {
  const auto request = m_devices.serviceRequest();
  if (request.isEmpty()) return;
  const auto name = request.value("name").toString().isEmpty() ? trKey("bluetoothDevice") : request.value("name").toString();
  m_btServiceNotice = m_notifications.Notify("Bluetooth", m_btServiceNotice, "bluetooth", trKey("bluetoothWantsTitle").arg(name),
      trKey("bluetoothWantsBody"), {"allow", trKey("bluetoothAllowOnce"), "always", trKey("bluetoothAllowAlways"), "deny", trKey("bluetoothDeny")},
      {{"urgency", QVariant::fromValue(uchar(1))}}, 0);
}
void Shell::checkBatteryWarning() {
  const int level = m_batteryLevel;
  if (level < 0 || m_charging || m_plugged || level >= 20) {
    m_batteryWarned = 100;
    if (m_batteryNotice) { m_notifications.dismiss(m_batteryNotice); m_batteryNotice = 0; }
    return;
  }
  const int threshold = level <= 5 ? 5 : level <= 15 ? 15 : 100;
  if (threshold >= m_batteryWarned) return;
  m_batteryWarned = threshold;
  const bool critical = threshold == 5;
  m_batteryNotice = m_notifications.Notify(trKey("battery"), m_batteryNotice, "battery-low",
      trKey("batteryLowTitle").arg(level), trKey(critical ? "batteryCriticalBody" : "batteryLowBody"),
      {"saver", trKey("batterySaverOn")}, {{"urgency", QVariant::fromValue(uchar(critical ? 2 : 1))}}, 0);
}
void Shell::screenshotFromMenu() {
  const bool window = !m_menuReturn.isEmpty() && m_niri.contains(m_menuReturn);
  if (window) openTask(m_menuReturn);
  m_menuReturn.clear();
  // the menu closes and the window comes back (its first frame) before the capture
  QTimer::singleShot(window ? 700 : 450, this, [this] { m_devices.perform("screenshot"); });
}
bool Shell::activateNotification(uint id) {
  const auto n = m_notifications.entry(id);
  if (n.isEmpty()) return false;
  bool action = false;
  for (const auto &a : n.value("actions").toList()) action = action || a.toMap().value("id") == "default";
  const auto window = windowForApp(n.value("desktopEntry").toString(), n.value("app").toString());
  if (action) m_notifications.invoke(id, "default");
  if (!window.isEmpty()) { openTask(window); return true; }
  if (action) return true;                         // the program opens a window of its own
  auto desktop = n.value("desktopEntry").toString();
  if (!desktop.isEmpty() && !desktop.endsWith(".desktop")) desktop += ".desktop";
  if (!desktop.isEmpty() && canLaunch("desktop:" + desktop)) {
    m_notifications.dismiss(id);
    launchApp("desktop:" + desktop);
    return true;
  }
  return false;
}
void Shell::launchApp(const QString &id) {
  const auto row = appInfo(id);
  if (!row.value("available").toBool()) {
    notify(trKey(m_appsLoading ? "loadingApps" : "appUnavailable"));
    return;
  }
  if (row["kind"] == "builtin") {
    openTask(row["id"].toString());
    return;
  }
  // as on Android: the program is open — its window comes back (a second copy is not wanted;
  // a single-instance program asked again over D-Bus could not even raise itself)
  if (!appManyWindows(id)) {
    if (const auto window = windowForApp(id.mid(8), row.value("name").toString()); !window.isEmpty()) {
      setQuery("");
      openTask(window);
      return;
    }
  }
  startApp(id);
}
void Shell::startApp(const QString &id) {
  const auto row = appInfo(id);
  auto *app = g_desktop_app_info_new(id.mid(8).toUtf8().constData());
  if (!app) {
    notify(trKey("launchFailed"));
    return;
  }
  GError *error = nullptr;
  // the proxy of Settings → Network, for programs that read only the environment
  auto *context = g_app_launch_context_new();
  const auto proxy = m_network.proxyEnvironment();
  for (auto it = proxy.begin(); it != proxy.end(); ++it)
    g_app_launch_context_setenv(context, it.key().toUtf8().constData(), it.value().toUtf8().constData());
  const bool ok = g_app_info_launch(G_APP_INFO(app), nullptr, context, &error);
  g_object_unref(context);
  g_object_unref(app);
  if (error) {
    notify(QString::fromUtf8(error->message));
    g_error_free(error);
  } else
    notify(trKey(ok ? (sessionMode() ? "openedSession" : "openedExternal")
                    : "launchFailed"));
  if (!ok || !m_niri.connected()) return;
  // A running program started again is asked over D-Bus (or by its own single-instance check)
  // and opens or presents a window — without an activation token it cannot raise it on Wayland.
  // If the shell is still in front a moment later, it brings the program's window itself: a new
  // one if it appeared, else the one it had.
  const auto name = row.value("name").toString();
  const auto before = windowsForApp(id.mid(8), name);
  // (a slow start must not be mistaken for that: the old window comes only after a longer wait)
  for (const int wait : {1500, 4000})
    QTimer::singleShot(wait, this, [this, id, name, before, last = wait == 4000] {
      if (!m_niri.shellFocused()) return;          // something came up, or the person went on
      const auto now = windowsForApp(id.mid(8), name);
      for (const auto &window : now)
        if (!before.contains(window)) { openTask(window); return; }
      if (last && !now.isEmpty()) openTask(now.first());
    });
}
void Shell::launchTerminal() {
  for (const auto &name :
       QStringList{"foot", "kgx", "konsole", "gnome-terminal", "xterm"}) {
    const auto binary = QStandardPaths::findExecutable(name);
    if (!binary.isEmpty() && QProcess::startDetached(binary, {})) {
      notify(trKey(sessionMode() ? "openedSession" : "openedExternal"));
      return;
    }
  }
  notify(trKey("noTerminal"));
}

void Shell::setNote(const QString &v) {
  if (v == m_note)
    return;
  m_note = v;
  m_noteStatus = "saving";
  m_noteTimer.start();
  Q_EMIT noteChanged();
}
void Shell::flushNote() {
  if (m_noteStatus != "saving")
    return;
  m_noteTimer.stop();
  QSaveFile f(m_noteFile);
  const auto bytes = m_note.toUtf8();
  bool ok = f.open(QIODevice::WriteOnly);
  if (ok)
    ok = f.write(bytes) == bytes.size() && f.commit();
  m_noteStatus = ok ? "saved" : "saveFailed";
  Q_EMIT noteChanged();
  if (!ok)
    notify(trKey("saveFailed"));
}
void Shell::browse(const QString &requested) {
  // "~": the home folder (the storage page's internal memory: the user's files, not the system)
  const QString path = requested == "~" ? QDir::homePath() : QDir::cleanPath(QFileInfo(requested).absoluteFilePath());
  if (!QFileInfo(path).isDir() || !QFileInfo(path).isReadable()) {
    notify(trKey("folderUnavailable"));
    return;
  }
  m_filePath = path;
  m_files.clear();
  m_filesLoading = true;
  Q_EMIT filesChanged();
  const auto request = ++m_fileRequest;
  auto *watcher = new QFutureWatcher<QVariantList>(this);
  connect(watcher, &QFutureWatcher<QVariantList>::finished, this,
          [this, watcher, request] {
            const auto entries = watcher->result();
            watcher->deleteLater();
            if (request != m_fileRequest)
              return;
            m_files = entries;
            m_filesLoading = false;
            Q_EMIT filesChanged();
          });
  watcher->setFuture(QtConcurrent::run([path] {
    QVariantList list;
    const auto entries = QDir(path).entryInfoList(
        QDir::AllEntries | QDir::NoDotAndDotDot,
        QDir::DirsFirst | QDir::Name | QDir::IgnoreCase);
    for (const auto &f : entries)
      list.append(QVariantMap{{"name", f.fileName()},
                              {"path", f.absoluteFilePath()},
                              {"directory", f.isDir()},
                              {"size", QLocale().formattedDataSize(f.size())}});
    return list;
  }));
}
void Shell::openFile(int index) {
  if (m_filesLoading || index < 0 || index >= m_files.size())
    return;
  const auto row = m_files[index].toMap();
  if (row["directory"].toBool())
    browse(row["path"].toString());
  else if (!QDesktopServices::openUrl(
               QUrl::fromLocalFile(row["path"].toString())))
    notify(trKey("launchFailed"));
}
void Shell::parentFolder() {
  QDir dir(m_filePath);
  if (dir.cdUp())
    browse(dir.absolutePath());
}
void Shell::homeFolder() { browse(QDir::homePath()); }
void Shell::setRenderer(const QString &v) { m_renderer = v; }
void Shell::refreshSystem() {
  auto row = [](const QString &label, const QString &value) {
    return QVariantMap{{"label", label}, {"value", value}};
  };
  QFile stat("/proc/self/statm");
  QString memory = "—";
  if (stat.open(QIODevice::ReadOnly)) {
    const auto values = stat.readAll().simplified().split(' ');
    if (values.size() > 1)
      memory = QLocale().formattedDataSize(values[1].toLongLong() *
                                           sysconf(_SC_PAGESIZE));
  }
  m_systemInfo = {
      row(trKey("host"), QSysInfo::machineHostName()),
      row(trKey("os"), QSysInfo::prettyProductName()),
      row(trKey("architecture"), QSysInfo::currentCpuArchitecture()),
      row("Qt", qVersion()),
      row(trKey("renderer"), m_renderer),
      row(trKey("memory"), memory),
      row(trKey("dataFolder"), QFileInfo(m_noteFile).absolutePath())};
  Q_EMIT systemChanged();
}
void Shell::notify(const QString &v) {
  m_message = v;
  Q_EMIT messageChanged();
  m_messageTimer.start();
}
void Shell::dismissMessage() {
  m_message.clear();
  Q_EMIT messageChanged();
}

QVariantList Shell::lockNotifications() const {
  QVariantList out;
  const auto blocked = m_notifications.blocked();
  for (const auto &v : m_notifications.history()) {
    const auto n = v.toMap();
    if (!n["active"].toBool() || blocked.contains(n["app"].toString())) continue;
    out << QVariantMap{{"id", n["id"]}, {"app", n["app"]}, {"summary", n["summary"]}, {"body", n["body"]}, {"time", n["time"]}};
    if (out.size() == 5) break;
  }
  return out;
}
bool Shell::emergencyCall() {
  if (!m_phoneEnabled || !m_modem->available()) return false;
  return m_telephony->call("112");   // any SIM that can, no choice (§4.1)
}

void Shell::updateLightWanted() {
  m_powerManager.setLightWanted(m_adaptSun || (m_keyLight.autoLevel() && m_keyLight.on()));
}
void Shell::sendScreen() {
  m_titan.send({{"event", "screen"}, {"on", m_powerManager.screenOn()}});
}
