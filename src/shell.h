#pragma once
#include "niri.h"
#include "devices.h"
#include "keyboard.h"
#include "power.h"
#include "media.h"
#include "titanlink.h"
#include "clock.h"
#include "commands.h"
#include <QProcess>
#include "monitor.h"
#include "weather.h"
#include "phone/telephony.h"
#include "notifications.h"
#include "snapshots.h"
#include "looks.h"
#include "hardware.h"
#include "location.h"
#include "updates.h"
#include "polkitagent.h"
#include "fingerprint.h"
#include "appwatch.h"
#include "keylight.h"
#include "powerwatch.h"
#include "hotspot.h"
#include "proximity.h"
#include "privacy.h"
#include "gnss.h"
#include "btaudio.h"
#include "network.h"
#include <QElapsedTimer>
class QRemoteObjectHost;
#include <functional>
#include <QDateTime>
#include <QObject>
#include <QSettings>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

class Shell : public QObject {
  Q_OBJECT
  // its own type name for the settings program's remote copies (Qt Remote Objects
  // otherwise gives every nested class the same empty name, and mixes them up)
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Shell")
  Q_PROPERTY(QObject *notifications READ notifications CONSTANT)
  Q_PROPERTY(bool panelActive READ panelActive NOTIFY panelChanged)
  Q_PROPERTY(QObject *devices READ devices CONSTANT)
  Q_PROPERTY(QObject *titan READ titan CONSTANT)   // titan-gestured / titan-keyboard (titan-shell.sock)
  Q_PROPERTY(QObject *alarms READ alarmClock CONSTANT)   // alarms and the timer (titan-clock's files)
  Q_PROPERTY(QObject *keyboard READ keyboard CONSTANT)
  Q_PROPERTY(QObject *powerManager READ powerManager CONSTANT)
  // The pull-down shade (a layer-shell window of this process, when LayerShellQt is there)
  Q_PROPERTY(bool shadeOpen READ shadeOpen WRITE setShadeOpen NOTIFY shadeChanged)
  Q_PROPERTY(bool shadeAvailable READ shadeAvailable CONSTANT)
  Q_PROPERTY(QObject *monitor READ monitor CONSTANT)
  Q_PROPERTY(QObject *weather READ weather CONSTANT)
  Q_PROPERTY(QVariantMap media READ media NOTIFY statusChanged)
  Q_PROPERTY(QVariantMap signalStatus READ signalStatus NOTIFY statusChanged)
  // the user touched or typed in the last few seconds: idle animation (the texture) runs only
  // then, so the GPU sleeps between frames otherwise (zero frames at rest)
  Q_PROPERTY(bool lively READ lively NOTIFY livelyChanged)
  // the texture's flicker (moving grain and bands): "always" — continuously (~8 Hz), "touch" —
  // a few seconds after input, still at rest (no frames: the GPU sleeps). Calm and night ops
  // keep it still either way.
  Q_PROPERTY(QString flicker READ flicker WRITE setFlicker NOTIFY appearanceChanged)
  // Phone: the modem only in the phone session; call log, messages and contacts always
  Q_PROPERTY(bool phoneEnabled READ phoneEnabled CONSTANT)
  // the phone's own session (device-session), not a nested one on a computer
  Q_PROPERTY(bool deviceSession READ deviceSession CONSTANT)
  Q_PROPERTY(QObject *modem READ modem CONSTANT)
  Q_PROPERTY(QObject *telephony READ telephony CONSTANT)
  Q_PROPERTY(QObject *history READ history CONSTANT)
  Q_PROPERTY(QObject *contacts READ contacts CONSTANT)
  Q_PROPERTY(QString page READ page WRITE setPage NOTIFY pageChanged)
  Q_PROPERTY(
      bool navigationBlocked READ navigationBlocked WRITE setNavigationBlocked)
  Q_PROPERTY(QString style READ style WRITE setStyle NOTIFY appearanceChanged)
  Q_PROPERTY(
      QString palette READ palette WRITE setPalette NOTIFY appearanceChanged)
  Q_PROPERTY(
      QString language READ language WRITE setLanguage NOTIFY languageChanged)
  Q_PROPERTY(qreal textScale READ textScale WRITE setTextScale NOTIFY
                 appearanceChanged)
  Q_PROPERTY(int logicalSize READ logicalSize WRITE setLogicalSize NOTIFY
                 appearanceChanged)
  Q_PROPERTY(
      bool texture READ texture WRITE setTexture NOTIFY appearanceChanged)
  Q_PROPERTY(bool motion READ motion WRITE setMotion NOTIFY appearanceChanged)
  // how loud the interface is: calm (no glitches, soft contrast), standard (glitches for
  // events, quiet navigation), overdrive (everything), nightops (red on black, quiet, DND)
  Q_PROPERTY(QString intensity READ intensity WRITE setIntensity NOTIFY appearanceChanged)
  Q_PROPERTY(QVariantMap theme READ theme NOTIFY appearanceChanged)
  // Looks (src/looks.h): the chosen whole theme, and whether it was changed since it was picked
  Q_PROPERTY(QObject *looks READ looks CONSTANT)
  Q_PROPERTY(QString look READ look NOTIFY appearanceChanged)
  Q_PROPERTY(QString lookName READ lookName NOTIFY appearanceChanged)
  Q_PROPERTY(bool lookModified READ lookModified NOTIFY appearanceChanged)
  Q_PROPERTY(bool lookBuiltin READ lookBuiltin NOTIFY appearanceChanged)
  // the words: "field" (the deck's own) or "plain", and the look's labels on top
  Q_PROPERTY(QString vocabulary READ vocabulary WRITE setVocabulary NOTIFY appearanceChanged)
  Q_PROPERTY(QVariantMap labels READ labels NOTIFY languageChanged)
  // captions: {case: asis|upper|title|lower, decor: auto|none|slashes|brackets|…, spacing}
  Q_PROPERTY(QVariantMap heading READ heading NOTIFY appearanceChanged)
  // the look's photo, treated in the palette: {source (file URL), strength, home, lock, path,
  // treatment, accentFromPhoto}; source "" without one
  Q_PROPERTY(QVariantMap wallpaper READ wallpaper NOTIFY wallpaperChanged)
  // adaptive looks: {sun, night (rules on), sunLook, nightLook, active ("" | sun | night),
  // lux, sunrise, sunset ("HH:mm" or ""), located (coordinates known)}
  Q_PROPERTY(QVariantMap adaptive READ adaptive NOTIFY adaptiveChanged)
  // effects as information: the low battery fades the accent, a weak signal shows as noise
  Q_PROPERTY(bool infoEffects READ infoEffects WRITE setInfoEffects NOTIFY appearanceChanged)
  Q_PROPERTY(int batteryLevel READ batteryLevel NOTIFY statusChanged)       // %, −1 without a battery
  // the hardware (src/deviceprofile.h): keys, physical keyboard, PIN letters, square display
  Q_PROPERTY(QVariantMap device READ device CONSTANT)
  Q_PROPERTY(QObject *hardware READ hardware CONSTANT)     // torch, rotation, charge limit, recording
  Q_PROPERTY(QObject *location READ location CONSTANT)     // GeoClue2: weather and sunset follow the phone
  Q_PROPERTY(QObject *updates READ updates CONSTANT)       // PackageKit / Flatpak / the software center
  Q_PROPERTY(QObject *polkit READ polkit CONSTANT)         // the authentication agent's dialog
  // the keyboard backlight's settings (titan-gestured owns the light: KEYBOARD-BACKLIGHT-spec)
  Q_PROPERTY(QObject *keyLight READ keyLight CONSTANT)
  // a call held to the ear: the screen is dark and takes no touch (the cheek)
  Q_PROPERTY(bool proximityNear READ proximityNear NOTIFY proximityChanged)
  Q_PROPERTY(QObject *network READ network CONSTANT)     // profiles in full, 802.1X, WireGuard, proxy
  Q_PROPERTY(QObject *gnss READ gnss CONSTANT)        // the satellite receiver (the device's GNSS service)
  Q_PROPERTY(QObject *btAudio READ btAudio CONSTANT)  // Bluetooth headsets' music codecs
  Q_PROPERTY(QObject *hotspot READ hotspot CONSTANT)     // the Wi-Fi hotspot (NetworkManager), its VPN mode
  Q_PROPERTY(QObject *fingerprint READ fingerprint CONSTANT)   // fprintd: the enrolled fingers, enrollment
  // accessibility: bigger touch targets, a mark (✓) on everything switched on, the screen reader
  Q_PROPERTY(bool largeTargets READ largeTargets WRITE setLargeTargets NOTIFY appearanceChanged)
  Q_PROPERTY(bool stateMarks READ stateMarks WRITE setStateMarks NOTIFY appearanceChanged)
  Q_PROPERTY(bool screenReader READ screenReader WRITE setScreenReader NOTIFY appearanceChanged)
  Q_PROPERTY(bool screenReaderAvailable READ screenReaderAvailable CONSTANT)
  // quiet hours: {on, from "22:00", to "07:00"} — do not disturb switches itself at the edges
  Q_PROPERTY(QVariantMap dndSchedule READ dndSchedule NOTIFY dndScheduleChanged)
  // the first start of the shell's own session: the welcome guide runs over everything
  Q_PROPERTY(bool firstRun READ firstRun NOTIFY firstRunChanged)
  Q_PROPERTY(bool charging READ charging NOTIFY statusChanged)
  Q_PROPERTY(QVariantMap panelLayout READ panelLayout NOTIFY panelLayoutChanged)
  Q_PROPERTY(QVariantMap strings READ strings NOTIFY languageChanged)
  Q_PROPERTY(QString clock READ clock NOTIFY clockChanged)
  Q_PROPERTY(QDateTime dateTime READ dateTime NOTIFY clockChanged)
  Q_PROPERTY(QString power READ power NOTIFY statusChanged)
  Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY searchChanged)
  Q_PROPERTY(QVariantList results READ results NOTIFY searchChanged)
  Q_PROPERTY(bool appsLoading READ appsLoading NOTIFY searchChanged)
  Q_PROPERTY(QStringList tasks READ tasks NOTIFY tasksChanged)
  Q_PROPERTY(int overviewIndex READ overviewIndex WRITE setOverviewIndex NOTIFY
                 taskSelectionChanged)
  // the quick switch in progress (cycleTask): {active, index, items [{id, name, appId}]} — the OSD's strip
  Q_PROPERTY(QVariantMap taskSwitch READ taskSwitch NOTIFY taskSwitchChanged)
  Q_PROPERTY(QVariantList favorites READ favorites NOTIFY favoritesChanged)
  Q_PROPERTY(int favoriteSlot READ favoriteSlot WRITE setFavoriteSlot NOTIFY
                 favoriteSlotChanged)
  Q_PROPERTY(QString note READ note WRITE setNote NOTIFY noteChanged)
  Q_PROPERTY(QString noteStatus READ noteStatus NOTIFY noteChanged)
  Q_PROPERTY(QString filePath READ filePath NOTIFY filesChanged)
  Q_PROPERTY(QVariantList files READ files NOTIFY filesChanged)
  Q_PROPERTY(bool filesLoading READ filesLoading NOTIFY filesChanged)
  Q_PROPERTY(QVariantList systemInfo READ systemInfo NOTIFY systemChanged)
  Q_PROPERTY(QString message READ message NOTIFY messageChanged)
  Q_PROPERTY(
      QVariantList windowTasks READ windowTasks NOTIFY windowTasksChanged)
  Q_PROPERTY(
      QString compositorState READ compositorState NOTIFY windowTasksChanged)
  Q_PROPERTY(bool sessionMode READ sessionMode NOTIFY windowTasksChanged)
public:
  explicit Shell(QObject *parent = nullptr, const QString &deviceToolDirectory = {});
  ~Shell() override;
  QObject *notifications() { return &m_notifications; }
  void showNotifications();
  bool panelActive() const { return m_panelClients > 0; }
  void attachPanel() { ++m_panelClients; Q_EMIT panelChanged(); }
  void detachPanel() { m_panelClients = qMax(0, m_panelClients - 1); Q_EMIT panelChanged(); }
  Q_INVOKABLE void showFieldControls();
  Q_INVOKABLE bool activatePanel(const QString &action);
  QVariantMap panelStatus() const;
  // Top panel items, as cacode's status bar: each item left, right or hidden, in order
  static const QStringList panelItems;
  QVariantMap panelLayout() const;
  Q_INVOKABLE void setPanelItem(const QString &id, const QString &place);   // left | right | hidden
  Q_INVOKABLE void movePanelItem(const QString &id, int delta);
  Q_INVOKABLE void setPanelOption(const QString &key, const QVariant &value); // height, date
  Q_INVOKABLE void resetPanel();
  QObject *devices() { return &m_devices; }
  TitanLink *titan() { return &m_titan; }
  Clock *alarmClock() { return &m_alarms; }
  // the shell shows notification banners itself (Banner.qml): the panel's GTK banner keeps only
  // its own messages (reconnecting, a failed action, a waiting dialog)
  void setOwnBanner(bool on) { m_ownBanner = on; }
  QObject *keyboard() { return &m_keyboard; }
  QObject *powerManager() { return &m_powerManager; }
  QObject *monitor() { return &m_monitor; }
  bool shadeOpen() const { return m_shadeOpen; }
  void setShadeOpen(bool open);
  bool shadeAvailable() const { return m_shadeAvailable; }
  void setShadeAvailable(bool available) { m_shadeAvailable = available; }
  Q_INVOKABLE void openSettingsSection(const QString &section) { openSettings(section); }
  // Settings, a program of its own (field-signal-settings; its own window): a section
  // ("network", "appearance/personal"), "search:text", or "" (the list). Its window already
  // open: brought forward, told the target (settingsRequested). Built without Qt Remote
  // Objects or without that program: the shell's own settings page, as before.
  Q_INVOKABLE void openSettings(const QString &target = {});
  bool separateSettings() const;
  // A call whose answer is wanted, for the settings program (a remote method cannot return a
  // value to its QML): target "" (the shell) or one of its objects by property name ("looks",
  // "hotspot", "hardware", "fingerprint"); the answer comes as replied(token, value).
  Q_INVOKABLE void request(const QString &target, const QString &method, const QVariantList &args, const QString &token);
  // Shell and its objects for the settings program over Qt Remote Objects; the address goes to
  // the programs the shell starts as FIELD_SIGNAL_REMOTE
  void startRemote();
  void stopRemote();
  QObject *weather() { return &m_weather; }
  Weather *weatherControl() { return &m_weather; }
  QVariantMap media() const { return m_media.current(); }
  Q_INVOKABLE bool mediaAction(const QString &name) { return m_media.action(name); }
  // Mobile signal for the panel: {} without ModemManager, else {slots: [{slot, tag, bars, technology,
  // indicator, recent, roaming, color}], data (SIM 1's data connected), dataStalled, airplane}
  QVariantMap signalStatus() const;
  // the panel's Wi-Fi: {connected, signal 0…100, ssid, limited (no internet)}; empty while off
  QVariantMap wifiStatus() const;
  bool lively() const { return m_lively; }
  QString flicker() const { return m_flicker; }
  void setFlicker(const QString &mode);
  void rest();   // as after the idle delay: no input lately (tests, a blanked screen)
  bool eventFilter(QObject *watched, QEvent *event) override;   // installed on the application
  Q_INVOKABLE void retryData();
  static bool deviceSession() { return qEnvironmentVariable("FIELD_SIGNAL_SESSION") == "device"; }
  static bool phoneSession() {
    return qEnvironmentVariable("FIELD_SIGNAL_SESSION") == "device" || qEnvironmentVariable("FIELD_SIGNAL_PHONE") == "1";
  }
  bool phoneEnabled() const { return m_phoneEnabled; }
  // The call for the lock screen (watch-call): {} or {state, number, name, since, speaker, speakerAvailable}
  QVariantMap callStatus() const;
  bool callAction(const QString &action);   // answer | hangup | speaker
  QObject *modem() { return m_modem.get(); }
  QObject *telephony() { return m_telephony.get(); }
  QObject *history() { return m_history.get(); }
  QObject *contacts() { return m_contacts.get(); }
  phone::Telephony *telephonyControl() { return m_telephony.get(); }
  Power *powerControl() { return &m_powerManager; }
  // The shell owns this session (nested development or the phone's own), as
  // opposed to a UI preview on a foreign desktop: panel, notifications, capture.
  static bool ownSession() {
    return qEnvironmentVariable("FIELD_SIGNAL_NESTED") == "1" || qEnvironmentVariable("FIELD_SIGNAL_SESSION") == "device";
  }
  // ◁ (the key, the side edge swipe): in an application, back inside it — titan-gestured sends
  // the program's own back key (Esc, Alt+←; Android Back in ATL); without titan-gestured, back to
  // the shell. In the shell: Escape (dialog, section, search).
  void goBack();
  // □ (XF86AppSelect): a press — the recents (again — back to the program); held — home.
  // niri gives a bind no release, only its key repeat: the press at once, then after the repeat
  // delay (600 ms) one every 40 ms; two of those close together are a hold.
  void appSelectKey();
  static constexpr int AppSelectNewPressMs = 900, AppSelectRepeatMs = 150, AppSelectDelayMs = 450;
  QString page() const { return m_page; }
  bool navigationBlocked() const { return m_navigationBlocked; }
  void setNavigationBlocked(bool value) {
    if (m_navigationBlocked == value) return;
    m_navigationBlocked = value;
    Q_EMIT statusChanged();
  }
  QString style() const { return m_style; }
  QString palette() const { return m_palette; }
  QString language() const { return m_language; }
  qreal textScale() const { return m_textScale; }
  int logicalSize() const { return m_logicalSize; }
  bool texture() const { return m_texture; }
  bool motion() const { return m_motion; }
  QString intensity() const { return m_intensity; }
  void setIntensity(const QString &v);
  static const QStringList intensities;
  QVariantMap theme() const { return m_theme; }
  QObject *looks() { return &m_looks; }
  Looks *looksControl() { return &m_looks; }
  QString look() const { return m_look; }
  QString lookName() const;
  bool lookModified() const { return m_lookModified; }
  bool lookBuiltin() const { return m_looks.builtin(m_look); }
  QString vocabulary() const { return m_vocabulary; }
  void setVocabulary(const QString &v);
  QVariantMap labels() const;
  QVariantMap heading() const { return m_heading; }
  QVariantMap wallpaper() const { return m_wallpaper; }
  QVariantMap adaptive() const;
  bool infoEffects() const { return m_infoEffects; }
  void setInfoEffects(bool on);
  int batteryLevel() const { return m_batteryLevel; }
  QVariantMap device() const { return m_device; }
  QObject *hardware() { return &m_hardware; }
  Hardware *hardwareControl() { return &m_hardware; }
  QObject *location() { return &m_location; }
  QObject *updates() { return &m_updates; }
  QObject *polkit() { return &m_polkit; }
  QObject *fingerprint() { return &m_fingerprint; }
  KeyLight *keyLight() { return &m_keyLight; }
  Hotspot *hotspot() { return &m_hotspot; }
  Gnss *gnss() { return &m_gnss; }
  BtAudio *btAudio() { return &m_btAudio; }
  Network *network() { return &m_network; }
  bool largeTargets() const { return m_largeTargets; }
  void setLargeTargets(bool on);
  bool stateMarks() const { return m_stateMarks; }
  void setStateMarks(bool on);
  bool screenReader() const { return m_screenReader; }
  void setScreenReader(bool on);
  bool screenReaderAvailable() const;
  // a backup of everything that is the person's (src/backup.h) into Documents; the path or ""
  Q_INVOKABLE QString exportBackup();
  Q_INVOKABLE QVariantList backupFiles() const;     // .fsbackup files in Documents and Downloads
  // writes a backup back; the shell restarts to read it (its supervisor starts it again)
  Q_INVOKABLE bool importBackup(const QString &path);
  Q_INVOKABLE void restartShell();
  Q_INVOKABLE void openApp(const QString &desktopId) { launchApp("desktop:" + desktopId); }
  // A tap on a notification: its "default" action goes to the program, and the shell raises the
  // program's window itself (on Wayland a program cannot raise itself without an activation
  // token, which a notification server does not give); without the action and a window, the
  // program is started from its desktop file. False: nothing to open (the caller shows the shade).
  Q_INVOKABLE bool activateNotification(uint id);
  // the power menu's "Screenshot": of what was on screen before the menu, not of the menu
  Q_INVOKABLE void screenshotFromMenu();
  Q_INVOKABLE QString takePhoneTab() { return std::exchange(m_phoneTab, QString()); }
  // a window of the program named by a desktop id (with or without .desktop) or by its name;
  // all its windows, the most recently used first
  QString windowForApp(const QString &desktopEntry, const QString &name) const;
  QStringList windowsForApp(const QString &desktopEntry, const QString &name) const;
  // Programs as on Android: a tap on a program that has a window brings that window back. A
  // program set to "many windows" (terminals by default: Categories=TerminalEmulator) opens a
  // new one on every tap. The choice is the person's, per program (held tile → menu).
  Q_INVOKABLE QVariantMap appWindows(const QString &id) const;   // {count, windows, many, external, name}
  Q_INVOKABLE bool appManyWindows(const QString &id) const;
  Q_INVOKABLE void setAppManyWindows(const QString &id, bool many);
  Q_INVOKABLE void launchNewWindow(const QString &id);           // whatever the setting
  // a tray item's menu (com.canonical.dbusmenu), and choosing an entry of it
  Q_INVOKABLE QVariantList trayMenu(const QString &key) const;
  Q_INVOKABLE void trayMenuEvent(const QString &key, int id);
  // an application window onto the other screen (a monitor through USB-C, a dock)
  Q_INVOKABLE void moveToOtherScreen(const QString &task);
  QVariantMap dndSchedule() const;
  Q_INVOKABLE void setDndSchedule(const QString &key, const QVariant &value);   // on | from | to
  static bool inQuietHours(const QTime &now, const QTime &from, const QTime &to);
  bool firstRun() const { return m_firstRun; }
  Q_INVOKABLE void finishSetup();
  Q_INVOKABLE void showWelcome();   // Settings → Session: the guide again
  bool charging() const { return m_charging; }
  // pick a look by id: every axis, the words, the captions and the wallpaper at once
  Q_INVOKABLE bool applyLook(const QString &id);
  // the current appearance as an own look (named); returns its id
  Q_INVOKABLE QString saveLookAs(const QString &name);
  Q_INVOKABLE bool deleteLook(const QString &id);
  Q_INVOKABLE QString importLook(const QString &path);
  // into $XDG_DOCUMENTS_DIR (else home) as <name>.fstheme; the path written, or ""
  Q_INVOKABLE QString exportLook(const QString &id);
  // the look's own name for any string of the shell, in the current language ("" restores it)
  Q_INVOKABLE void setLabel(const QString &key, const QString &text);
  Q_INVOKABLE void resetLabels();
  Q_INVOKABLE QString originalText(const QString &key) const;   // without the look's labels
  // the keys a person may rename: the visible names first, then every string matching a search
  Q_INVOKABLE QVariantList labelCandidates(const QString &search) const;
  Q_INVOKABLE void setHeading(const QString &key, const QVariant &value);
  Q_INVOKABLE void setLookColor(const QString &token, const QString &color);   // "" removes it
  Q_INVOKABLE void setWallpaper(const QString &path);                         // "" removes it
  Q_INVOKABLE void setWallpaperOption(const QString &key, const QVariant &value);
  // pictures a person may choose from: Pictures, Downloads, the camera's folder (newest first)
  Q_INVOKABLE QVariantList wallpaperCandidates() const;
  Q_INVOKABLE void setAdaptive(const QString &key, const QVariant &value);   // sun night sunLook nightLook
  // the colors a look would show (its palette, style rule, own colors, intensity): for its card
  Q_INVOKABLE QVariantMap previewColors(const QString &lookId) const;
  // .fstheme files a person may import: Documents, Downloads (newest first)
  Q_INVOKABLE QVariantList lookFiles() const;
  // the boot splash in the current look's colors (Plymouth + pbsplash files); the folder or ""
  Q_INVOKABLE QString exportBootSplash();
  void sampleLight(double lux, qint64 nowMs = -1);   // the light sensor (tests call it directly)
  void checkAdaptive(const QDateTime &now = QDateTime::currentDateTime());
  void setPlace(double latitude, double longitude);   // coordinates for sunset (tests, the location)
  QVariantMap strings() const { return m_strings; }
  QString clock() const { return m_clock; }
  QDateTime dateTime() const { return m_dateTime; }
  QString power() const { return m_power; }
  QString query() const { return m_query; }
  QVariantList results() const { return m_results; }
  bool appsLoading() const { return m_appsLoading; }
  QStringList tasks() const { return m_tasks; }
  int overviewIndex() const;
  QVariantList favorites() const;
  int favoriteSlot() const { return m_favoriteSlot; }
  void setOverviewIndex(int index);
  void setFavoriteSlot(int slot);
  // The quick switch (Alt+Tab): +1 the previous program, again within a moment — the one before
  // it; −1 back toward the newest. The order holds still while switching; the program chosen
  // comes to the front when the switch settles (SwitchSettleMs without another step).
  Q_INVOKABLE void cycleTask(int delta);
  QVariantMap taskSwitch() const;
  static constexpr int SwitchSettleMs = 1400;
  Q_INVOKABLE void closeAllTasks();
  // a recents card's program: {icon (a glyph), iconName (a file, if any), name}
  Q_INVOKABLE QVariantMap taskEntry(const QString &id) const;
  Q_INVOKABLE void leaveOverview();
  Q_INVOKABLE void editFavorite(int slot);
  Q_INVOKABLE bool assignFavorite(int slot, const QString &id);
  Q_INVOKABLE void resetFavorite(int slot);
  Q_INVOKABLE void launchFavorite(int slot);
  Q_INVOKABLE void launchApp(const QString &id);
  void startApp(const QString &id);
  QString note() const { return m_note; }
  QString noteStatus() const { return m_noteStatus; }
  QString filePath() const { return m_filePath; }
  QVariantList files() const { return m_files; }
  bool filesLoading() const { return m_filesLoading; }
  QVariantList systemInfo() const { return m_systemInfo; }
  QString message() const { return m_message; }
  void setPage(const QString &);
  void setStyle(const QString &);
  void setPalette(const QString &);
  void setLanguage(const QString &);
  void setTextScale(qreal);
  void setLogicalSize(int);
  void setTexture(bool);
  void setMotion(bool);
  void setQuery(const QString &);
  void setNote(const QString &);
  Q_INVOKABLE QString trKey(const QString &) const;
  Q_INVOKABLE QString taskName(const QString &) const;
  Q_INVOKABLE QString taskDetail(const QString &) const;
  Q_INVOKABLE void openTask(const QString &);
  Q_INVOKABLE void closeTask(const QString &);
  Q_INVOKABLE void launchResult(int index);
  void runCommand(int index);
  Q_INVOKABLE void launchTerminal();
  Q_INVOKABLE void browse(const QString &path);
  Q_INVOKABLE void openFile(int index);
  Q_INVOKABLE void parentFolder();
  Q_INVOKABLE void homeFolder();
  Q_INVOKABLE void refreshSystem();
  Q_INVOKABLE void flushNote();
  Q_INVOKABLE void dismissMessage();
  Q_INVOKABLE void setActive(bool active);
  void setRenderer(const QString &name);
  void connectCompositor(const QString &path);
  QVariantList windowTasks() const { return m_niri.windows(); }
  QString compositorState() const { return m_niri.state(); }
  bool sessionMode() const { return m_niri.enabled(); }
  Q_INVOKABLE void presentPage(const QString &page);   // show a page and bring the shell forward
  // the volume keys: in a call, the call's own volume (never the default output: §5.4)
  void stepVolume(int direction) {
    if (m_telephony && m_telephony->inCall()) m_telephony->stepCallVolume(direction);
    else m_devices.stepVolume(direction * 5);
  }
  void requestSearch() { presentPage("home"); Q_EMIT searchRequested(); }     // long □: the search line
  QVariantList lockNotifications() const;   // the latest active notifications, newest first (≤ 5)
  bool emergencyCall();                     // dials 112 (the lock screen's SOS)
  void triggerFavorite(int slot);
  bool canLaunch(const QString &id) const {
    return appInfo(id).value("available").toBool();
  }
  QVariantMap sessionStatus() const;
  Q_INVOKABLE QVariantMap windowInfo(const QString &id) const;
  Q_INVOKABLE QString windowPreview(const QString &id) const {
    return m_snapshots->url(id);
  }
  void enableNestedSnapshots(const QString &display) {
    m_capture.start(display);
  }
  QQuickImageProvider *snapshotProvider() {
    return new SnapshotProvider(m_snapshots);
  }
Q_SIGNALS:
  void settingsSearchRequested(const QString &text);     // "настройки яркость": settings, searched
  void messageDraftRequested(const QString &number, const QString &text);   // "смс саша привет"
  void shadeExpandRequested();   // F4, the deck button: the shade, every tile
  void searchRequested();
  void pageChanged();
  void windowTasksChanged();
  void snapshotsChanged();
  void raiseRequested();
  void phoneTabRequested(const QString &tab);
  void proximityChanged();     // the phone section opens on this tab (dial, log, contacts)
  void backRequested();
  void fieldControlsRequested();
  void settingsSectionRequested(const QString &section);
  void settingsRequested(const QString &target);     // to the settings program: show this
  void replied(const QString &token, const QVariant &value);
  void shadeChanged();
  void panelChanged();
  void panelLayoutChanged();
  void appearanceChanged();
  void languageChanged();
  void wallpaperChanged();
  void firstRunChanged();
  void dndScheduleChanged();
  void trayMenuRequested(const QString &key);
  void adaptiveChanged();
  void statusChanged();
  // a charger was plugged in: {level, charging, fast, minutesToFull (−1 unknown)} (the OSD's splash)
  void chargeStarted(const QVariantMap &info);
  void batteryChanged();     // the level or charging changed (the lock screen's line)
  void livelyChanged();
  void clockChanged();
  void searchChanged();
  void tasksChanged();
  void taskSelectionChanged();
  void taskSwitchChanged();
  void favoritesChanged();
  void favoriteSlotChanged();
  void noteChanged();
  void filesChanged();
  void systemChanged();
  void messageChanged();

private:
  QVariantMap appInfo(const QString &id) const;
  bool builtinTool(const QString &id) const;
  void saveFavorites();
  void syncWindows();
  Niri m_niri;
  Devices m_devices;
  Keyboard m_keyboard;
  Power m_powerManager;
  Notifications m_notifications;
  QTimer m_appThemeTimer;
  AppWatch m_appWatch;         // installed / removed programs and shortcuts: the list reloads itself
  Media m_media;
  TitanLink m_titan;
  Clock m_alarms{&m_notifications};
  bool m_ownBanner = false;
  QProcess m_alarmSound;            // the rising alarm tone, looped while it rings
  double m_alarmVolume = 1;
  bool m_alarmLoop = false;
  int m_volumeBefore = -1;          // the output volume before an alarm raised it (min_volume)
  void alarmSound(bool on, double volume);
  bool m_shadeOpen = false, m_shadeAvailable = false;
  SystemMonitor m_monitor;
  Weather m_weather;     // other applications follow the palette (own session only)
  bool m_phoneEnabled = phoneSession();
  std::unique_ptr<phone::Modems> m_modem;
  QTimer m_livelyTimer;
  bool m_lively = true;
  QString m_flicker = "touch";
  QTimer m_dataStall;          // SIM 1 registered, data wanted, not connected: 30 s, then "retry"
  bool m_dataStalled = false;
  void checkData();
  std::unique_ptr<phone::History> m_history;
  std::unique_ptr<phone::Contacts> m_contacts;
  std::unique_ptr<phone::Telephony> m_telephony;
  void returnToShell();
  void cancelSnapshot();
  SnapshotCapture m_capture;
  std::shared_ptr<SnapshotCache> m_snapshots =
      std::make_shared<SnapshotCache>();
  QString m_captureTask, m_previousFocus;
  QElapsedTimer m_focusAge;
  void loadTheme();
  void lookChanged();          // an axis moved by hand: an own look keeps it, a built-in one is "modified"
  void saveCurrentLook();
  QVariantMap currentLookData() const;
  void renderWallpaper();
  Looks m_looks;
  QString m_look, m_vocabulary = "plain";
  bool m_lookModified = false, m_applyingLook = false;
  bool switchLook(const QString &id);   // applyLook without touching the adaptive rules
  QString m_adaptHold = "-", m_adaptDesired;
  bool m_bright = false;
  QVariantMap m_heading, m_lookColors, m_lookWallpaper, m_lookLabels, m_wallpaper;
  QVariantMap m_baseStrings;   // the catalog and the vocabulary, before the look's labels
  bool m_adaptSun = false, m_adaptNight = false;
  QString m_sunLook = "sun", m_nightLook = "night", m_adaptActive, m_adaptReturn;
  double m_lux = -1;
  qint64 m_brightSince = 0, m_dimSince = 0;
  bool m_infoEffects = true;
  int m_batteryLevel = -1;
  QVariantMap m_device;
  Hardware m_hardware;
  Location m_location;
  Updates m_updates;
  PolkitAgent m_polkit;
  Fingerprint m_fingerprint;
  KeyLight m_keyLight;
  void updateLightWanted();   // the sensor: for the adaptive look and the key light's automatic level
  void sendScreen();          // titan-gestured: the screen went on or off
  bool m_largeTargets = false, m_stateMarks = false, m_screenReader = false;
  int m_quietWindow = -1;          // last quiet-hours state seen (−1 unknown): switches only at edges
  void checkQuietHours(const QTime &now);
  // a notification at 15 % and again at 5 % (critical: through do not disturb) while on battery;
  // gone when charging; its button turns the power saver on
  void checkBatteryWarning();
  int m_batteryWarned = 100;           // the last threshold warned about (100: none)
  uint m_batteryNotice = 0;
  uint m_btServiceNotice = 0;
  uint m_portalNotice = 0;      // "the network needs a sign-in": opens its page
  QString m_connectivity;   // "<headphones> wants to connect": allow, always, refuse
  void showBluetoothService();
  bool m_firstRun = false;
  bool m_charging = false;
  bool m_plugged = false, m_powerRead = false;   // a charger online; the first reading is done
  PowerWatch m_powerWatch;
  Hotspot m_hotspot;
  Proximity m_proximity;
  void updateProximity();              // wanted while a call is up, not ringing in, not on the speaker
  void updateRingHold();
  bool m_alarmHold = false, m_ringHold = false;   // the screen held on: an alarm, a call ringing in
public:
  bool proximityNear() const { return m_proximity.near(); }
private:
  QVariantMap m_wifi;      // the last wifiStatus() the panel got
  QVariantList m_bluetooth;   // the connected Bluetooth devices the panel shows (name, battery, kind)
  QVariantList bluetoothStatus() const;
  QRemoteObjectHost *m_remote = nullptr;
  QSet<const QObject *> m_remoteLines;    // SIM lines already given to the settings program
  QElapsedTimer m_settingsStarted;    // the settings program asked to start (its window not yet there)
  Network m_network;
  Gnss m_gnss;             // before m_privacy: it feeds the receiver mark
  BtAudio m_btAudio;
  QStringList m_callPaused;   // players a call paused: they play again once its output is back
  QString m_callPausedSink;
  Privacy m_privacy;       // the panel's marks: a camera in use, the satellite receiver on
  void loadStrings();
  void loadApps(bool quiet = false);
  void filterApps();
  void searchFiles(const QString &needle);
  QString m_fileQuery;
  QVariantList m_fileHits;
  quint64 m_fileSearch = 0;
  void updateStatus();
  void notify(const QString &);
  QSettings m_settings;
  QString m_page = "home", m_style, m_palette, m_language;
  qreal m_textScale = 1.;
  int m_logicalSize = 720;
  int m_panelClients = 0;
  QStringList m_panelLeft, m_panelRight;
  QString m_panelHeight = "compact";
  bool m_panelDate = false, m_panelGestures = true, m_edgeBack = true, m_edgeHome = true;
  void loadPanel();
  void savePanel();
  bool m_navigationBlocked = false;
  bool m_texture = true, m_motion = true, m_active = true;
  QString m_intensity = "standard";
  QVariantMap m_theme, m_strings;
  QString m_clock, m_power, m_query, m_message;
  QDateTime m_dateTime;
  QVariantList m_apps, m_results;
  QList<commands::Command> m_commands;      // the actions among the results (the command line)
  bool m_appsLoading = true;
  // the recents, most recently used first: windows and the shell's own sections that were opened
  QStringList m_tasks;
  QString m_lastTask, m_overviewTask, m_overviewReturn = "home";
  QStringList m_switchOrder;   // the order frozen for a quick switch
  int m_switchPos = -1;
  QTimer m_switchSettle;
  QString m_phoneTab;
  QString m_menuReturn;                // the window under the power menu                  // asked for before the phone section was built
  QElapsedTimer m_appSelectClock;
  qint64 m_appSelectLast = -1;
  bool m_appSelectHeld = false;
  QTimer m_appSelectPending;           // the first repeat, or a second press: the next event tells
  void appSelectTap();
  void touchTask(const QString &id);   // used now: to the front (not during a quick switch)
  QString currentTask() const;         // the focused window, or the shell's section on screen
  void captureThen(std::function<void()> next);   // the window on screen into its card, then go
  const QStringList m_defaultFavorites{"terminal", "files",  "notes",
                                       "apps",     "system", "settings"};
  QStringList m_favoriteIds = m_defaultFavorites;
  int m_favoriteSlot = 0;
  QString m_note, m_noteStatus, m_noteFile;
  QTimer m_noteTimer, m_clockTimer, m_messageTimer;
  QString m_filePath;
  QVariantList m_files, m_systemInfo;
  bool m_filesLoading = false;
  quint64 m_fileRequest = 0, m_appRequest = 0;
  QString m_renderer = "pending";
};
