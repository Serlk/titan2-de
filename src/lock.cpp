// Field / Signal lock screen: ext-session-lock through GTK 4 (gtk4-layer-shell's
// session lock), so the compositor itself keeps the session hidden until unlock,
// also if this process dies. As every other desktop's lock screen it keeps and checks no
// secret itself (LOCK-AUTH-spec.md): the PIN is the account password made of digits, checked
// by PAM (service titan-lock) in a helper process; the fingerprint is a second PAM
// conversation (titan-lock-fingerprint, pam_fprintd) running in parallel while the screen is
// on; pauses after failures are PAM's (pam_faillock), shown as PAM says them.
// ~/.config/titan/lock.toml keeps the method (none | pin | password). Colors follow the shell.
//   field-signal-lock [--daemonize]   (--daemonize: return once the screen is locked)
//   field-signal-lock --pam-helper auth SERVICE | passwd     (the helper, see lockauth.h)
//   field-signal-lock --set-method none | pin | password      (the settings, after PAM said yes)
#include <QFileInfo>
#include "lockauth.h"
#include "haptics.h"
#include "tomlfile.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QLocale>
#include <QElapsedTimer>
#include <QProcess>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <cmath>
#include <gtk4-session-lock.h>
#include <gtk/gtk.h>
#include <cstring>
#include <fcntl.h>
#include <pwd.h>
#include <csignal>
#include <sys/file.h>
#include <unistd.h>

using namespace lockauth;

namespace {
// GtkText "insert-text": a PIN field keeps digits only, Titan letters become their digits
void insertDigits(GtkEditable *editable, const char *text, int length, int *position, gpointer) {
  QByteArray digits;
  for (const char *c = text; *c && (length < 0 || c < text + length); c = g_utf8_next_char(c))
    if (const char d = titanDigit(g_utf8_get_char(c))) digits += d;
  if (digits == QByteArray(text, length < 0 ? int(strlen(text)) : length)) return;
  g_signal_stop_emission_by_name(editable, "insert-text");
  g_signal_handlers_block_by_func(editable, reinterpret_cast<gpointer>(insertDigits), nullptr);
  if (!digits.isEmpty()) gtk_editable_insert_text(editable, digits.constData(), int(digits.size()), position);
  g_signal_handlers_unblock_by_func(editable, reinterpret_cast<gpointer>(insertDigits), nullptr);
}

// the desktops' own settings (GNOME's, which Phosh shares): the lock screen's clock, date,
// notifications and picture follow them, as another desktop's lock screen would
GSettings *desktopSettings(const char *schema) {
  auto *source = g_settings_schema_source_get_default();
  if (!source) return nullptr;
  auto *found = g_settings_schema_source_lookup(source, schema, TRUE);
  if (!found) return nullptr;
  auto *settings = g_settings_new_full(found, nullptr, nullptr);
  g_settings_schema_unref(found);
  return settings;
}
bool settingOn(GSettings *settings, const char *key, bool fallback) {
  if (!settings) return fallback;
  GSettingsSchema *schema = nullptr;
  g_object_get(settings, "settings-schema", &schema, nullptr);
  const bool has = schema && g_settings_schema_has_key(schema, key);
  if (schema) g_settings_schema_unref(schema);
  return has ? bool(g_settings_get_boolean(settings, key)) : fallback;
}
QString settingText(GSettings *settings, const char *key) {
  if (!settings) return {};
  GSettingsSchema *schema = nullptr;
  g_object_get(settings, "settings-schema", &schema, nullptr);
  const bool has = schema && g_settings_schema_has_key(schema, key);
  if (schema) g_settings_schema_unref(schema);
  if (!has) return {};
  char *v = g_settings_get_string(settings, key);
  const QString out = QString::fromUtf8(v ? v : "");
  g_free(v);
  return out;
}

} // namespace

class Lock : public QObject {
public:
  GtkSessionLockInstance *lock = gtk_session_lock_instance_new();
  GtkCssProvider *css = gtk_css_provider_new();
  QList<GtkWidget *> clocks, dates, charges;
  GtkWidget *entry = nullptr, *prompt = nullptr, *status = nullptr;
  Protection cfg = loadProtection();
  QJsonObject appearance;
  QLocalSocket stream;
  QTimer retry, tick, pauseTimer;
  // A call while locked: the shell streams it (watch-call), the card answers through it
  QLocalSocket callStream;
  QTimer callRetry;
  QByteArray callBuffer;
  QJsonObject call, alarm;
  GtkWidget *callBox = nullptr, *callTitle = nullptr, *callState = nullptr;
  GtkWidget *alarmBox = nullptr, *alarmTitle = nullptr, *alarmLabel = nullptr, *snoozeButton = nullptr, *dismissButton = nullptr;
  // the latest notifications (their text only if lock.toml privacy = false) and what plays
  QJsonArray notes;
  QJsonObject media;
  GtkWidget *feed = nullptr, *mediaBox = nullptr, *mediaTitle = nullptr, *mediaArtist = nullptr, *mediaPlay = nullptr;
  // SOS: one press arms it (4 s), the second dials 112 through the shell
  GtkWidget *sosButton = nullptr;
  QTimer sosArmed;
  GtkWidget *answerButton = nullptr, *declineButton = nullptr, *speakerButton = nullptr, *hangupButton = nullptr;
  // Two stages: idle (the clock, what came, the fingerprint listening — no PIN, no hints) and the
  // PIN. Any key (after the power button woke the panel) or a swipe up reveals the PIN: the lock
  // lifts with the finger, the field shows from under it, a few glitch tears at its edge.
  bool pinStage = false;
  QString pinInput = "both";                  // keyboard | screen | both (Settings → Security)
  GtkWidget *idleBox = nullptr, *pinBox = nullptr, *keypad = nullptr, *glitch = nullptr, *overlay = nullptr, *okKey = nullptr;
  double up = 0, upTarget = 0, lastUp = 0, velocityUp = 0;
  QElapsedTimer dragClock;
  QTimer slide, pinIdle;
  int glitchSeed = 0;
  GSettings *interfaceSettings = desktopSettings("org.gnome.desktop.interface");
  GSettings *notificationSettings = desktopSettings("org.gnome.desktop.notifications");
  GSettings *screensaverSettings = desktopSettings("org.gnome.desktop.screensaver");
  QByteArray buffer;
  bool checking = false;
  int readyFd = -1;
  // the PIN: one helper at a time; what PAM said last (faillock's pause, …)
  QProcess *pinHelper = nullptr;
  QString pinLine;
  // the fingerprint: its own helper while the screen is shown and on (§4)
  enum class Fp { Off, Waiting, Scanning, Matched, Failed, Paused, NeedsPin, Hidden };
  Fp fp = Fp::Off;
  QProcess *fpHelper = nullptr;
  QString fpLine, fpLastInfo;
  bool isLocked = false, screenOn = true, fpStopping = false;
  qint64 fpPausedUntil = 0;
  QElapsedTimer fpStarted;
  QTimer fpRestart, fpTick, fpPulse;
  double fpPhase = 0;
  GtkWidget *fpArea = nullptr, *fpLabel = nullptr;
  Haptics haptics;              // the motor: fp-ok on a match, fp-fail on a miss (§9.3)
  int fpQuickEnds = 0;          // conversations that ended at once in a row: back off, then hide
  bool pinPrompted = false;     // PAM asked for the PIN (faillock's pause refuses before asking)
  QTimer pinPause;              // the PIN field rests while faillock's pause runs
  guint lockoutSubscription = 0;
  GDBusConnection *systemBus = nullptr;

  explicit Lock(int ready) : readyFd(ready) {
    QFile::remove(runtimePath("titan-lock.fails"));   // the old own failure counter: PAM counts now
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(css),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_signal_connect(lock, "monitor", G_CALLBACK(+[](GtkSessionLockInstance *, GdkMonitor *monitor, gpointer self) {
      static_cast<Lock *>(self)->addMonitor(monitor);
    }), this);
    g_signal_connect(lock, "locked", G_CALLBACK(+[](GtkSessionLockInstance *, gpointer self) {
      static_cast<Lock *>(self)->locked();
    }), this);
    g_signal_connect(lock, "failed", G_CALLBACK(+[](GtkSessionLockInstance *, gpointer) {
      qCritical("The compositor refused the lock (another lock screen?)");
      QCoreApplication::exit(1);
    }), nullptr);
    g_signal_connect(lock, "unlocked", G_CALLBACK(+[](GtkSessionLockInstance *, gpointer) {
      QFile::remove(runtimePath("titan-lock.state"));
      // a moment for the motor's pulse (the kernel stops an effect when its file closes)
      QTimer::singleShot(150, qApp, &QCoreApplication::quit);
    }), nullptr);
    pinPause.setSingleShot(true);
    connect(&pinPause, &QTimer::timeout, this, [this] {
      if (entry) { gtk_widget_set_sensitive(entry, TRUE); gtk_widget_grab_focus(entry); }
      texts();
    });
    // The shell may start after the lock (session start): keep trying quietly.
    retry.setSingleShot(true);
    connect(&retry, &QTimer::timeout, this, [this] { buffer.clear(); stream.connectToServer(qEnvironmentVariable("FIELD_SIGNAL_CONTROL")); });
    connect(&stream, &QLocalSocket::connected, this, [this] { stream.write("{\"command\":\"watch-appearance\"}\n"); });
    auto lost = [this] { if (!retry.isActive() && !qEnvironmentVariable("FIELD_SIGNAL_CONTROL").isEmpty()) retry.start(2000); };
    connect(&stream, &QLocalSocket::disconnected, this, lost);
    connect(&stream, &QLocalSocket::errorOccurred, this, [lost](auto) { lost(); });
    connect(&stream, &QLocalSocket::readyRead, this, [this] {
      buffer += stream.readAll();
      if (buffer.size() > 256 * 1024) { stream.abort(); return; }
      while (buffer.contains('\n')) {
        const auto message = QJsonDocument::fromJson(buffer.left(buffer.indexOf('\n')));
        buffer.remove(0, buffer.indexOf('\n') + 1);
        if (message.isObject() && message.object()["theme"].isObject()) { appearance = message.object(); style(); texts(); showStage(); }
      }
    });
    if (!qEnvironmentVariable("FIELD_SIGNAL_CONTROL").isEmpty()) retry.start(0);
    callRetry.setSingleShot(true);
    connect(&callRetry, &QTimer::timeout, this, [this] { callBuffer.clear(); callStream.connectToServer(qEnvironmentVariable("FIELD_SIGNAL_CONTROL")); });
    connect(&callStream, &QLocalSocket::connected, this, [this] { callStream.write("{\"command\":\"watch-call\"}\n"); });
    auto callLost = [this] {
      call = {}; alarm = {}; notes = {}; media = {};
      showCall(); showAlarm(); showFeed();
      if (!callRetry.isActive() && !qEnvironmentVariable("FIELD_SIGNAL_CONTROL").isEmpty()) callRetry.start(2000);
    };
    connect(&callStream, &QLocalSocket::disconnected, this, callLost);
    connect(&callStream, &QLocalSocket::errorOccurred, this, [callLost](auto) { callLost(); });
    connect(&callStream, &QLocalSocket::readyRead, this, [this] {
      callBuffer += callStream.readAll();
      if (callBuffer.size() > 64 * 1024) { callStream.abort(); return; }
      while (callBuffer.contains('\n')) {
        const auto message = QJsonDocument::fromJson(callBuffer.left(callBuffer.indexOf('\n')));
        callBuffer.remove(0, callBuffer.indexOf('\n') + 1);
        if (message.isObject()) {
          // the panel on or off (the shell's power state): the fingerprint scans only while on
          if (message.object().contains("screen")) {
            const bool on = message.object()["screen"].toString() != "off";
            if (on != screenOn) { screenOn = on; if (!on) toIdle(false); texts(); }
          }
          call = message.object()["call"].toObject(); showCall();
          alarm = message.object()["alarm"].toObject(); showAlarm();
          notes = message.object()["notifications"].toArray();
          media = message.object()["media"].toObject();
          showFeed();
        }
      }
    });
    if (!qEnvironmentVariable("FIELD_SIGNAL_CONTROL").isEmpty()) callRetry.start(0);
    connect(&tick, &QTimer::timeout, this, [this] { texts(); tick.start(60000 - QTime::currentTime().msecsSinceStartOfDay() % 60000); });
    tick.setSingleShot(true);
    tick.start(0);
    sosArmed.setSingleShot(true);
    connect(&sosArmed, &QTimer::timeout, this, [this] { sosText(); });   // disarmed: back to "SOS"
    fpRestart.setSingleShot(true);
    // the timer starts the next conversation itself (updateFingerprint only arms it)
    connect(&fpRestart, &QTimer::timeout, this, [this] {
      if (!fpHelper && fingerprintWanted()) startFingerprint();
      texts();
    });
    fpTick.setInterval(1000);
    connect(&fpTick, &QTimer::timeout, this, [this] {
      if (QDateTime::currentSecsSinceEpoch() >= fpPausedUntil) { fpTick.stop(); if (fp == Fp::Paused) fp = Fp::Off; updateFingerprint(); }
      texts();
    });
    // the scanning mark breathes (a few frames a second, only while a scan runs)
    fpPulse.setInterval(80);
    connect(&fpPulse, &QTimer::timeout, this, [this] { fpPhase += 0.12; if (fpArea) gtk_widget_queue_draw(fpArea); });
    subscribeLockout();
    readInput();
    for (auto *s : {interfaceSettings, notificationSettings, screensaverSettings})
      if (s) g_signal_connect(s, "changed", G_CALLBACK(+[](GSettings *, const char *, gpointer self) {
        auto *lock = static_cast<Lock *>(self);
        lock->texts(); lock->showFeed(); lock->style();
      }), this);
    style();
  }
  ~Lock() override {
    stopFingerprint();
    if (systemBus && lockoutSubscription) g_dbus_connection_signal_unsubscribe(systemBus, lockoutSubscription);
    if (systemBus) g_object_unref(systemBus);
    for (auto *s : {interfaceSettings, notificationSettings, screensaverSettings})
      if (s) { g_signal_handlers_disconnect_by_data(s, this); g_object_unref(s); }
    g_object_unref(lock); g_object_unref(css);
  }

  bool russian() const {
    const auto lang = appearance["language"].toString();
    return lang.isEmpty() ? QLocale().language() == QLocale::Russian : lang == "ru";
  }
  QString tr(const char *en, const char *ru) const { return QString::fromUtf8(russian() ? ru : en); }
  // a PIN of digits (Titan letters type them); the old scrypt PIN asks for the account password
  bool digitsOnly() const { return cfg.method == "pin" && !cfg.legacyPin; }

  void addMonitor(GdkMonitor *monitor) {
    auto *window = gtk_window_new();
    gtk_widget_set_name(window, "field-lock");
    auto *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_valign(box, GTK_ALIGN_FILL);
    auto *head = gtk_label_new("FIELD / SIGNAL");
    gtk_widget_add_css_class(head, "head");
    gtk_label_set_xalign(GTK_LABEL(head), 0);
    auto *clock = gtk_label_new(nullptr), *date = gtk_label_new(nullptr);
    gtk_widget_add_css_class(clock, "clock");
    gtk_widget_add_css_class(date, "date");
    for (auto *l : {clock, date}) gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_widget_set_vexpand(date, TRUE);
    gtk_widget_set_valign(date, GTK_ALIGN_START);
    // charging: a line under the date (the shell streams the battery with the appearance)
    auto *charge = gtk_label_new(nullptr);
    gtk_widget_add_css_class(charge, "charge");
    gtk_label_set_xalign(GTK_LABEL(charge), 0);
    gtk_widget_set_visible(charge, FALSE);
    for (auto *w : {head, clock, date, charge}) gtk_box_append(GTK_BOX(box), w);
    clocks << clock; dates << date; charges << charge;
    if (!callBox) {          // the media card and the notifications, under the date (first monitor)
      gtk_widget_set_vexpand(date, FALSE);
      mediaBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
      gtk_widget_add_css_class(mediaBox, "media");
      mediaTitle = gtk_label_new(nullptr); mediaArtist = gtk_label_new(nullptr);
      gtk_widget_add_css_class(mediaTitle, "note-title");
      gtk_widget_add_css_class(mediaArtist, "note-body");
      for (auto *l : {mediaTitle, mediaArtist}) { gtk_label_set_xalign(GTK_LABEL(l), 0); gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END); gtk_box_append(GTK_BOX(mediaBox), l); }
      auto *mediaRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
      gtk_box_set_homogeneous(GTK_BOX(mediaRow), TRUE);
      for (auto [label, action] : {std::pair{"⏮", "previous"}, {"⏯", "playpause"}, {"⏭", "next"}}) {
        auto *button = gtk_button_new_with_label(label);
        if (!strcmp(action, "playpause")) mediaPlay = button;
        g_object_set_data(G_OBJECT(button), "action", const_cast<char *>(action));
        g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton *b, gpointer self) {
          static_cast<Lock *>(self)->command("media", static_cast<const char *>(g_object_get_data(G_OBJECT(b), "action")));
        }), this);
        gtk_box_append(GTK_BOX(mediaRow), button);
      }
      gtk_box_append(GTK_BOX(mediaBox), mediaRow);
      gtk_box_append(GTK_BOX(box), mediaBox);
      gtk_widget_set_visible(mediaBox, FALSE);
      feed = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
      gtk_box_append(GTK_BOX(box), feed);
      auto *spacer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
      gtk_widget_set_vexpand(spacer, TRUE);
      gtk_box_append(GTK_BOX(box), spacer);
    }
    if (!callBox) {          // the call card, on the first monitor
      callBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
      gtk_widget_add_css_class(callBox, "call");
      callTitle = gtk_label_new(nullptr); callState = gtk_label_new(nullptr);
      gtk_widget_add_css_class(callTitle, "call-title");
      gtk_widget_add_css_class(callState, "call-state");
      for (auto *l : {callTitle, callState}) { gtk_label_set_xalign(GTK_LABEL(l), 0); gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END); gtk_box_append(GTK_BOX(callBox), l); }
      auto *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
      gtk_box_set_homogeneous(GTK_BOX(row), TRUE);
      for (auto [button, action] : {std::pair{&answerButton, "answer"}, {&declineButton, "hangup"}, {&speakerButton, "speaker"}, {&hangupButton, "hangup"}}) {
        *button = gtk_button_new_with_label("");
        g_object_set_data(G_OBJECT(*button), "action", const_cast<char *>(action));
        g_signal_connect(*button, "clicked", G_CALLBACK(+[](GtkButton *b, gpointer self) {
          static_cast<Lock *>(self)->callCommand(static_cast<const char *>(g_object_get_data(G_OBJECT(b), "action")));
        }), this);
        gtk_box_append(GTK_BOX(row), *button);
      }
      gtk_widget_add_css_class(declineButton, "danger");
      gtk_widget_add_css_class(hangupButton, "danger");
      gtk_box_append(GTK_BOX(callBox), row);
      gtk_box_append(GTK_BOX(box), callBox);
      gtk_widget_set_visible(callBox, FALSE);
      // a ringing alarm: snooze or dismiss without unlocking (the power and volume keys snooze too)
      alarmBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
      gtk_widget_add_css_class(alarmBox, "call");
      alarmTitle = gtk_label_new(nullptr); alarmLabel = gtk_label_new(nullptr);
      gtk_widget_add_css_class(alarmTitle, "call-title");
      gtk_widget_add_css_class(alarmLabel, "call-state");
      for (auto *l : {alarmTitle, alarmLabel}) { gtk_label_set_xalign(GTK_LABEL(l), 0); gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END); gtk_box_append(GTK_BOX(alarmBox), l); }
      auto *alarmRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
      gtk_box_set_homogeneous(GTK_BOX(alarmRow), TRUE);
      for (auto [button, action] : {std::pair{&snoozeButton, "snooze"}, {&dismissButton, "dismiss"}}) {
        *button = gtk_button_new_with_label("");
        g_object_set_data(G_OBJECT(*button), "action", const_cast<char *>(action));
        g_signal_connect(*button, "clicked", G_CALLBACK(+[](GtkButton *b, gpointer self) {
          static_cast<Lock *>(self)->command("alarm", static_cast<const char *>(g_object_get_data(G_OBJECT(b), "action")));
        }), this);
        gtk_box_append(GTK_BOX(alarmRow), *button);
      }
      gtk_widget_add_css_class(dismissButton, "danger");
      gtk_box_append(GTK_BOX(alarmBox), alarmRow);
      gtk_box_append(GTK_BOX(box), alarmBox);
      gtk_widget_set_visible(alarmBox, FALSE);
    }
    if (!entry) {            // the idle stage's fingerprint mark and the PIN stage: the first monitor
      // the fingerprint: a drawn mark in the look's colors; its line only says what went wrong
      auto *fpRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
      gtk_widget_add_css_class(fpRow, "fp-row");
      fpArea = gtk_drawing_area_new();
      gtk_widget_set_size_request(fpArea, 44, 44);
      gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(fpArea), +[](GtkDrawingArea *, cairo_t *cr, int w, int h, gpointer self) {
        static_cast<Lock *>(self)->drawFingerprint(cr, w, h);
      }, this, nullptr);
      fpLabel = gtk_label_new(nullptr);
      gtk_widget_add_css_class(fpLabel, "fp");
      gtk_label_set_xalign(GTK_LABEL(fpLabel), 0);
      gtk_label_set_wrap(GTK_LABEL(fpLabel), TRUE);
      gtk_widget_set_hexpand(fpLabel, TRUE);
      gtk_box_append(GTK_BOX(fpRow), fpArea);
      gtk_box_append(GTK_BOX(fpRow), fpLabel);
      gtk_box_append(GTK_BOX(box), fpRow);
      idleBox = box;
      gtk_widget_set_name(idleBox, "lock-idle");
      // the PIN stage: the field, the keypad (unless the keyboard alone types), what PAM said, SOS
      pinBox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
      gtk_widget_set_name(pinBox, "lock-pin");
      gtk_widget_set_valign(pinBox, GTK_ALIGN_END);
      prompt = gtk_label_new(nullptr);
      gtk_widget_add_css_class(prompt, "prompt");
      gtk_label_set_xalign(GTK_LABEL(prompt), 0);
      gtk_box_append(GTK_BOX(pinBox), prompt);
      entry = gtk_password_entry_new();
      if (digitsOnly()) {
        gtk_text_set_input_purpose(GTK_TEXT(gtk_editable_get_delegate(GTK_EDITABLE(entry))), GTK_INPUT_PURPOSE_PIN);
        g_signal_connect(gtk_editable_get_delegate(GTK_EDITABLE(entry)), "insert-text", G_CALLBACK(insertDigits), nullptr);
      }
      g_signal_connect(entry, "activate", G_CALLBACK(+[](GtkPasswordEntry *, gpointer self) { static_cast<Lock *>(self)->submit(); }), this);
      g_signal_connect(entry, "changed", G_CALLBACK(+[](GtkEditable *, gpointer self) { static_cast<Lock *>(self)->pinIdle.start(); }), this);
      gtk_box_append(GTK_BOX(pinBox), entry);
      status = gtk_label_new(nullptr);
      gtk_widget_add_css_class(status, "status");
      gtk_label_set_xalign(GTK_LABEL(status), 0);
      gtk_label_set_wrap(GTK_LABEL(status), TRUE);
      gtk_box_append(GTK_BOX(pinBox), status);
      keypad = gtk_grid_new();
      gtk_grid_set_row_homogeneous(GTK_GRID(keypad), TRUE);
      gtk_grid_set_column_homogeneous(GTK_GRID(keypad), TRUE);
      gtk_grid_set_row_spacing(GTK_GRID(keypad), 6);
      gtk_grid_set_column_spacing(GTK_GRID(keypad), 6);
      const char *keys[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "⌫", "0", "✓"};
      for (int k = 0; k < 12; ++k) {
        auto *key = gtk_button_new_with_label(keys[k]);
        gtk_widget_add_css_class(key, "key");
        gtk_widget_set_focusable(key, FALSE);
        g_object_set_data(G_OBJECT(key), "key", const_cast<char *>(keys[k]));
        g_signal_connect(key, "clicked", G_CALLBACK(+[](GtkButton *b, gpointer self) {
          static_cast<Lock *>(self)->keypadPressed(static_cast<const char *>(g_object_get_data(G_OBJECT(b), "key")));
        }), this);
        if (k == 11) okKey = key;
        gtk_grid_attach(GTK_GRID(keypad), key, k % 3, k / 3, 1, 1);
      }
      gtk_box_append(GTK_BOX(pinBox), keypad);
      auto *bottom = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
      gtk_box_set_homogeneous(GTK_BOX(bottom), TRUE);
      auto *back = gtk_button_new_with_label("↓");
      gtk_widget_add_css_class(back, "quiet");
      gtk_widget_set_focusable(back, FALSE);
      g_signal_connect(back, "clicked", G_CALLBACK(+[](GtkButton *, gpointer self) { static_cast<Lock *>(self)->toIdle(true); }), this);
      sosButton = gtk_button_new();
      gtk_widget_add_css_class(sosButton, "sos");
      gtk_widget_set_focusable(sosButton, FALSE);
      g_signal_connect(sosButton, "clicked", G_CALLBACK(+[](GtkButton *, gpointer self) { static_cast<Lock *>(self)->sos(); }), this);
      gtk_box_append(GTK_BOX(bottom), back);
      gtk_box_append(GTK_BOX(bottom), sosButton);
      gtk_box_append(GTK_BOX(pinBox), bottom);
      // the lock lifts over the PIN stage: idle on top (moved by get-child-position), the tears over all
      glitch = gtk_drawing_area_new();
      gtk_widget_set_can_target(glitch, FALSE);
      gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(glitch), +[](GtkDrawingArea *, cairo_t *cr, int w, int h, gpointer self) {
        static_cast<Lock *>(self)->drawGlitch(cr, w, h);
      }, this, nullptr);
      overlay = gtk_overlay_new();
      gtk_overlay_set_child(GTK_OVERLAY(overlay), pinBox);
      gtk_overlay_add_overlay(GTK_OVERLAY(overlay), idleBox);
      gtk_overlay_add_overlay(GTK_OVERLAY(overlay), glitch);
      g_signal_connect(overlay, "get-child-position", G_CALLBACK(+[](GtkOverlay *o, GtkWidget *child, GdkRectangle *a, gpointer self) -> gboolean {
        auto *lock = static_cast<Lock *>(self);
        a->x = 0;
        a->width = gtk_widget_get_width(GTK_WIDGET(o));
        a->height = gtk_widget_get_height(GTK_WIDGET(o));
        a->y = child == lock->idleBox ? -int(std::lround(lock->up)) : 0;
        return TRUE;
      }), this);
      // the swipe: up lifts the lock (the PIN), down on the PIN stage puts it back
      auto *drag = gtk_gesture_drag_new();
      g_signal_connect(drag, "drag-begin", G_CALLBACK(+[](GtkGestureDrag *, double, double, gpointer self) {
        auto *lock = static_cast<Lock *>(self);
        lock->slide.stop();
        lock->lastUp = lock->up;
        lock->velocityUp = 0;
        lock->dragClock.start();
      }), this);
      g_signal_connect(drag, "drag-update", G_CALLBACK(+[](GtkGestureDrag *, double, double dy, gpointer self) {
        static_cast<Lock *>(self)->dragged(-dy);
      }), this);
      g_signal_connect(drag, "drag-end", G_CALLBACK(+[](GtkGestureDrag *, double, double dy, gpointer self) {
        static_cast<Lock *>(self)->released(-dy);
      }), this);
      gtk_widget_add_controller(window, GTK_EVENT_CONTROLLER(drag));
      // keys: any key on the idle stage brings the PIN (typing its first digit when the keys type)
      auto *keysController = gtk_event_controller_key_new();
      gtk_event_controller_set_propagation_phase(keysController, GTK_PHASE_CAPTURE);
      g_signal_connect(keysController, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey *, guint key, guint, GdkModifierType, gpointer self) -> gboolean {
        return static_cast<Lock *>(self)->keyPressed(key);
      }), this);
      gtk_widget_add_controller(window, keysController);
      slide.setInterval(16);
      connect(&slide, &QTimer::timeout, this, [this] { slideStep(); });
      pinIdle.setSingleShot(true);
      pinIdle.setInterval(30000);
      connect(&pinIdle, &QTimer::timeout, this, [this] { if (!checking) toIdle(true); });
      box = overlay;
      showStage();
    }
    gtk_window_set_child(GTK_WINDOW(window), box);
    gtk_session_lock_instance_assign_window_to_monitor(lock, GTK_WINDOW(window), monitor);
    texts();
    if (entry && pinStage) gtk_widget_grab_focus(entry);
  }

  // ---------------------------------------------------------------- the two stages
  bool motion() const { return !appearance.contains("motion") || appearance["motion"].toBool(); }
  bool quiet() const { const auto i = appearance["intensity"].toString(); return i == "calm" || i == "nightops"; }
  double stageHeight() const { return overlay ? std::max(1, gtk_widget_get_height(overlay)) : 1; }
  void readInput() {
    QSettings settings("FieldSignal", "Prototype");
    pinInput = lockproto::pinInputMode(settings.value("lock/pinInput").toString());
  }
  // what each stage shows; the keypad only when the screen types
  void showStage() {
    if (!overlay) return;
    const bool protectedLock = cfg.method != "none";
    gtk_widget_set_visible(idleBox, !pinStage || up < stageHeight());
    gtk_widget_set_visible(pinBox, protectedLock && (pinStage || up > 0));
    gtk_widget_set_visible(keypad, lockproto::keypadShown(pinInput) && digitsOnly());
    gtk_widget_set_focusable(entry, lockproto::keysType(pinInput) || !digitsOnly());
    const double progress = lockproto::swipeProgress(up, stageHeight());
    gtk_widget_set_opacity(idleBox, pinStage ? 0 : 1.0 - 0.8 * progress);
    gtk_widget_set_opacity(pinBox, pinStage ? 1 : progress);
    gtk_widget_set_visible(glitch, !pinStage && up > 0 && motion());
    gtk_widget_queue_allocate(overlay);
    if (glitch) gtk_widget_queue_draw(glitch);
  }
  void dragged(double lifted) {
    if (checking) return;
    if (pinStage) return;                                   // the PIN stage: a swipe down only (released)
    up = std::max(0.0, lifted);
    if (dragClock.isValid() && dragClock.elapsed() > 0) {
      velocityUp = (up - lastUp) * 1000.0 / std::max<qint64>(1, dragClock.restart());
      lastUp = up;
    }
    ++glitchSeed;
    showStage();
  }
  void released(double lifted) {
    if (pinStage) { if (lifted < -stageHeight() * 0.18) toIdle(true); return; }
    if (lockproto::swipeReveals(std::max(0.0, lifted), stageHeight(), velocityUp)) revealPin(true);
    else slideTo(0);
  }
  void slideTo(double target) {
    upTarget = target;
    if (!motion()) { up = target; slideDone(); return; }
    slide.start();
  }
  void slideStep() {
    up += (upTarget - up) * 0.32;
    ++glitchSeed;
    if (std::abs(upTarget - up) < 1.5) { up = upTarget; slide.stop(); slideDone(); return; }
    showStage();
  }
  void slideDone() {
    if (up >= stageHeight() - 1 && !pinStage) {
      if (cfg.method == "none") { unlock(); return; }
      pinStage = true;
      if (lockproto::keysType(pinInput) || !digitsOnly()) gtk_widget_grab_focus(entry);
      pinIdle.start();
    }
    showStage();
    texts();
  }
  // the PIN, from a swipe (animated) or a key (at once, the key may be its first digit)
  void revealPin(bool animated) {
    if (pinStage) return;
    readInput();
    pinLine.clear();
    if (animated) { slideTo(stageHeight()); return; }
    up = stageHeight();
    slideDone();
  }
  void toIdle(bool animated) {
    pinIdle.stop();
    if (entry) gtk_editable_set_text(GTK_EDITABLE(entry), "");
    if (!pinStage && up == 0) return;
    pinStage = false;
    if (animated && motion()) { up = stageHeight(); showStage(); slideTo(0); }
    else { up = 0; showStage(); }
    texts();
  }
  gboolean keyPressed(guint key) {
    if (cfg.method == "none") {
      // nothing to type: any key opens, as a swipe does
      if (key == GDK_KEY_Escape) return FALSE;
      submit();
      return TRUE;
    }
    if (!pinStage) {
      revealPin(false);
      // the key that woke it is the PIN's first digit when the keys type
      const gunichar c = gdk_keyval_to_unicode(key);
      if (lockproto::keysType(pinInput) || !digitsOnly()) {
        const char d = digitsOnly() ? titanDigit(c) : char(0);
        if (d) { int at = -1; gtk_editable_insert_text(GTK_EDITABLE(entry), &d, 1, &at); gtk_editable_set_position(GTK_EDITABLE(entry), -1); }
        else if (!digitsOnly() && g_unichar_isprint(c)) {
          char utf8[8] = {};
          const int n = g_unichar_to_utf8(c, utf8);
          int at = -1;
          gtk_editable_insert_text(GTK_EDITABLE(entry), utf8, n, &at);
          gtk_editable_set_position(GTK_EDITABLE(entry), -1);
        }
      }
      return TRUE;
    }
    pinIdle.start();
    if (key == GDK_KEY_Escape) { toIdle(true); return TRUE; }
    // the screen alone types: the keys do not (but Enter still checks what the keypad typed)
    if (!lockproto::keysType(pinInput) && digitsOnly()) {
      if (key == GDK_KEY_Return || key == GDK_KEY_KP_Enter) submit();
      if (key == GDK_KEY_BackSpace) keypadPressed("⌫");
      return TRUE;
    }
    return FALSE;
  }
  void keypadPressed(const char *key) {
    if (checking || !entry) return;
    pinIdle.start();
    if (!strcmp(key, "✓")) { submit(); return; }
    const QString text = QString::fromUtf8(gtk_editable_get_text(GTK_EDITABLE(entry)));
    if (!strcmp(key, "⌫")) { gtk_editable_set_text(GTK_EDITABLE(entry), text.left(std::max<qsizetype>(0, text.size() - 1)).toUtf8().constData()); return; }
    if (text.size() >= 16) return;
    int at = -1;
    gtk_editable_insert_text(GTK_EDITABLE(entry), key, -1, &at);
  }
  // a few torn bands in the accent, at the lifting edge and here and there — not more
  void drawGlitch(cairo_t *cr, int w, int h) {
    GdkRGBA accent;
    if (!gdk_rgba_parse(&accent, appearance["theme"].toObject()["accent"].toString("#c1e77b").toUtf8().constData())) gdk_rgba_parse(&accent, "#c1e77b");
    const double progress = lockproto::swipeProgress(up, h);
    for (const auto &band : lockproto::glitchBands(progress, glitchSeed, w, h - up, motion(), quiet())) {
      cairo_set_source_rgba(cr, accent.red, accent.green, accent.blue, band.alpha);
      cairo_rectangle(cr, band.shift, band.y, w, band.height);
      cairo_fill(cr);
    }
    // the edge the lock lifts by: a scanline
    cairo_set_source_rgba(cr, accent.red, accent.green, accent.blue, std::min(0.55, 0.15 + progress * 0.4));
    cairo_rectangle(cr, 0, h - up - 1, w, quiet() ? 1 : 2);
    cairo_fill(cr);
  }

  void locked() {
    QFile state(runtimePath("titan-lock.state"));
    if (state.open(QIODevice::WriteOnly)) state.write(QByteArray::number(getpid()));
    if (readyFd >= 0) { (void)!write(readyFd, "L", 1); close(readyFd); readyFd = -1; }
    isLocked = true;
    updateFingerprint();
  }

  void submit() {
    if (checking) return;
    if (cfg.method == "none") { unlock(); return; }
    const auto secret = QByteArray(gtk_editable_get_text(GTK_EDITABLE(entry)));
    if (secret.isEmpty()) return;
    const auto service = authService();
    if (service.isEmpty()) { pinLine = tr("No PAM service to check it", "Нет службы PAM для проверки"); texts(); return; }
    checking = true;
    pinLine.clear();
    pinPrompted = false;
    gtk_widget_set_sensitive(entry, FALSE);
    texts();
    // PAM in a helper process: the UI never waits, the helper may die without taking us down
    pinHelper = new QProcess(this);
    auto *result = new int(Killed);
    connect(pinHelper, &QProcess::readyReadStandardOutput, this, [this, result] {
      while (pinHelper && pinHelper->canReadLine()) {
        const auto e = parseLine(pinHelper->readLine());
        // faillock speaks in two messages ("locked due to N…", "(M minutes left…)"): keep both
        if (e.kind == "info" || e.kind == "error") { pinLine = (pinLine.isEmpty() ? "" : pinLine + ' ') + e.text; texts(); }
        else if (e.kind == "prompt") pinPrompted = true;
        else if (e.kind == "result") *result = e.code;
      }
    });
    connect(pinHelper, &QProcess::finished, this, [this, result] {
      const int code = *result;
      delete result;
      pinHelper->deleteLater();
      pinHelper = nullptr;
      checked(code);
    });
    pinHelper->start(QCoreApplication::applicationFilePath(), {"--pam-helper", "auth", service});
    auto bytes = secret + '\n';
    pinHelper->write(bytes);
    explicit_bzero(bytes.data(), size_t(bytes.size()));
    pinHelper->closeWriteChannel();
    gtk_editable_set_text(GTK_EDITABLE(entry), "");
  }

  void checked(int code) {
    checking = false;
    gtk_widget_set_sensitive(entry, TRUE);
    if (code == Success) { unlock(); return; }
    // faillock's pause: PAM refused before asking (§8.2) — the field rests, PAM's text stays
    if (!pinPrompted && code != Success && !pinLine.isEmpty()) {
      const int pause = pauseSeconds(pinLine);
      if (pause > 0) {
        gtk_widget_set_sensitive(entry, FALSE);
        pinPause.start(pause * 1000);
      }
    }
    // PAM's own words when it gave some (faillock: "locked, N seconds left"), else ours
    if (code == AuthErr && pinLine.isEmpty()) pinLine = digitsOnly() ? tr("Wrong PIN", "Неверный PIN") : tr("Wrong password", "Неверный пароль");
    else if (code == MaxTries && pinLine.isEmpty()) pinLine = tr("Too many attempts", "Слишком много попыток");
    else if (code != AuthErr && code != MaxTries) {
      qWarning("lock: PAM check ended with %d", code);
      if (pinLine.isEmpty()) pinLine = tr("The check failed", "Ошибка проверки");
    }
    texts();
    gtk_widget_grab_focus(entry);
  }

  void unlock() {
    stopFingerprint();
    gtk_session_lock_instance_unlock(lock);
  }

  // ---------------------------------------------------------------- the fingerprint (§4)
  // §9.2: the conversation runs all the time the lock shows, with the panel off too (a touch
  // wakes the phone); it stops only on unlock, during the sensor's lockout, or without a print
  bool fingerprintWanted() const {
    return isLocked && cfg.method != "none" && fp != Fp::Hidden && fp != Fp::NeedsPin
           && QDateTime::currentSecsSinceEpoch() >= fpPausedUntil && !fingerprintService().isEmpty();
  }
  void updateFingerprint() {
    const bool wanted = fingerprintWanted();
    if (!wanted) {
      stopFingerprint();
      if (fp == Fp::Scanning || fp == Fp::Waiting) fp = Fp::Off;
    } else if (!fpHelper && !fpRestart.isActive()) {
      // §9.2.2: the next conversation at once (t2-fprintd parks the sensor's session 3 s between
      // them); only a conversation that keeps ending at once backs off to 2 s
      const qint64 since = fpStarted.isValid() ? fpStarted.elapsed() : 2000;
      const int wait = fpQuickEnds >= 3 ? int(std::max<qint64>(0, 2000 - since)) : 150;
      fpRestart.start(wait);
    }
    if (fpArea) gtk_widget_set_visible(gtk_widget_get_parent(fpArea), cfg.method != "none" && fp != Fp::Hidden && !fingerprintService().isEmpty());
    texts();
  }
  void startFingerprint() {
    fpStarted.restart();
    fpLastInfo.clear();
    fp = Fp::Scanning;
    if (fpLine.isEmpty()) fpLine = tr("Touch the fingerprint sensor", "Приложите палец к сканеру");
    fpHelper = new QProcess(this);
    auto *result = new int(Killed);
    connect(fpHelper, &QProcess::readyReadStandardOutput, this, [this, result] {
      while (fpHelper && fpHelper->canReadLine()) {
        const auto e = parseLine(fpHelper->readLine());
        if (e.kind == "info" || e.kind == "error") {
          fpLastInfo = e.text;
          // §9.3: the verdict "no match" vibrates (panel on or off); hints only show on a lit panel
          const bool miss = e.text.contains("failed to match", Qt::CaseInsensitive) || e.text.contains("no match", Qt::CaseInsensitive);
          if (miss) haptics.buzz("fp-fail");
          if (screenOn) {
            fpLine = fingerprintText(e.text, russian());
            if (miss || e.text.contains("try again", Qt::CaseInsensitive)) flashMiss();
            texts();
          }
        } else if (e.kind == "result") *result = e.code;
      }
    });
    connect(fpHelper, &QProcess::finished, this, [this, result] {
      const int code = *result;
      delete result;
      fpHelper->deleteLater();
      fpHelper = nullptr;
      fpPulse.stop();
      if (fpStopping) { fpStopping = false; return; }
      fingerprintEnded(code);
    });
    fpHelper->start(QCoreApplication::applicationFilePath(), {"--pam-helper", "auth", fingerprintService()});
    fpHelper->closeWriteChannel();
    fpPulse.start();
  }
  void stopFingerprint() {
    fpRestart.stop();
    if (!fpHelper) return;
    fpStopping = true;
    ::kill(pid_t(fpHelper->processId()), SIGTERM);   // the system releases the sensor when we leave the bus
    fpPulse.stop();
  }
  void fingerprintEnded(int code) {
    if (code == Success) {
      // §9.2.4: unlock exactly as after the PIN, then light the panel, then the short pulse
      fp = Fp::Matched;
      texts();
      unlock();
      if (!screenOn) {
        QProcess::startDetached("niri", {"msg", "action", "power-on-monitors"});
        command("power", "wake");   // the shell's power state follows
      }
      haptics.buzz("fp-ok");
      return;
    }
    fpQuickEnds = fpStarted.isValid() && fpStarted.elapsed() < 1500 ? fpQuickEnds + 1 : 0;
    const bool timedOut = fpLastInfo.contains("timed out", Qt::CaseInsensitive) || fpLastInfo.contains("timeout", Qt::CaseInsensitive);
    if (code == MaxTries || code == AuthErr || (code == AuthInfoUnavail && timedOut)) {
      // out of tries or timed out: a new conversation at once (no vibration: §9.3)
      fp = Fp::Scanning;
      if (code != AuthInfoUnavail && screenOn)
        fpLine = tr("Not recognized. Enter the PIN or try again", "Не распознано. Введите PIN или попробуйте ещё раз");
    } else if (code == AuthInfoUnavail && fpQuickEnds < 4) {
      // the sensor's driver restarts for a second or two after a PIN cleared a lockout (§8.4)
      fp = Fp::Scanning;
    } else {
      // no sensor or no prints (or anything else): no mark until the next lock
      if (code != AuthInfoUnavail) qWarning("lock: fingerprint ended with %d (%s)", code, qPrintable(fpLastInfo));
      fp = Fp::Hidden;
    }
    updateFingerprint();
  }
  void flashMiss() {
    fp = Fp::Failed;
    if (fpArea) gtk_widget_queue_draw(fpArea);
    QTimer::singleShot(700, this, [this] { if (fp == Fp::Failed && fpHelper) fp = Fp::Scanning; if (fpArea) gtk_widget_queue_draw(fpArea); });
  }
  // io.github.Serlk.Titan2.Fprint.Lockout(s kind, u seconds): the sensor locked itself (§4.4)
  void subscribeLockout() {
    systemBus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
    if (!systemBus) return;
    lockoutSubscription = g_dbus_connection_signal_subscribe(
        systemBus, "net.reactivated.Fprint", "io.github.Serlk.Titan2.Fprint", "Lockout", nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        +[](GDBusConnection *, const char *, const char *, const char *, const char *, GVariant *params, gpointer self) {
          if (!g_variant_is_of_type(params, G_VARIANT_TYPE("(su)"))) return;
          const char *kind = nullptr;
          guint32 seconds = 0;
          g_variant_get(params, "(&su)", &kind, &seconds);
          static_cast<Lock *>(self)->lockedOut(QString::fromUtf8(kind), int(seconds));
        },
        this, nullptr);
  }
  void lockedOut(const QString &kind, int seconds) {
    if (kind == "timed" && seconds > 0) {
      fpPausedUntil = QDateTime::currentSecsSinceEpoch() + seconds;
      fp = Fp::Paused;
      fpTick.start();
    } else if (kind == "pin") {
      fp = Fp::NeedsPin;
    } else return;
    stopFingerprint();
    updateFingerprint();
  }
  // the mark: ridges of a print, in the look's colors; it breathes while scanning, turns to
  // the danger color on a miss, fills with the accent on a match
  void drawFingerprint(cairo_t *cr, int w, int h) {
    const auto t = appearance["theme"].toObject();
    auto rgba = [&t](const char *key, const char *fallback) {
      GdkRGBA c;
      if (!gdk_rgba_parse(&c, t[key].toString(fallback).toUtf8().constData())) gdk_rgba_parse(&c, fallback);
      return c;
    };
    const GdkRGBA accent = rgba("accent", "#c1e77b"), line = rgba("line", "#53643a"), danger = rgba("danger", "#f19c81"),
                  muted = rgba("muted", "#a6b293");
    const GdkRGBA ink = fp == Fp::Failed ? danger : fp == Fp::Matched || fp == Fp::Scanning ? accent
                      : fp == Fp::Paused || fp == Fp::NeedsPin ? muted : line;
    const double cx = w / 2.0, cy = h / 2.0 + 2;
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_width(cr, 1.8);
    for (int i = 0; i < 6; ++i) {
      const double r = 4 + i * 4.0;
      // while scanning one ridge after another burns brighter, outward
      const double glow = fp == Fp::Scanning ? 0.35 + 0.65 * std::max(0.0, std::cos(fpPhase * 2 - i * 0.9)) : 1.0;
      cairo_set_source_rgba(cr, ink.red, ink.green, ink.blue, ink.alpha * glow);
      // each ridge an open loop with its gap turning, as on a real print
      const double gap = 0.55 + 0.12 * i;
      cairo_save(cr);
      cairo_translate(cr, cx, cy);
      cairo_scale(cr, 1.0, 1.22);
      cairo_new_sub_path(cr);
      cairo_arc(cr, 0, 0, r, M_PI * 0.5 + gap, M_PI * 2.5 - gap * (i % 2 ? 0.4 : 1.0));
      cairo_restore(cr);
      cairo_stroke(cr);
    }
  }

  void callCommand(const QString &action) { command("call", action); }
  void command(const QString &name, const QString &action) {
    auto *socket = new QLocalSocket(this);
    connect(socket, &QLocalSocket::connected, socket, [socket, name, action] {
      socket->write(QJsonDocument(QJsonObject{{"command", name}, {"argument", action}}).toJson(QJsonDocument::Compact) + '\n');
    });
    connect(socket, &QLocalSocket::readyRead, socket, [socket] { socket->disconnectFromServer(); });
    connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
    connect(socket, &QLocalSocket::errorOccurred, socket, [socket](auto) { socket->deleteLater(); });
    QTimer::singleShot(3000, socket, &QObject::deleteLater);
    socket->connectToServer(qEnvironmentVariable("FIELD_SIGNAL_CONTROL"));
  }
  // SOS: armed by the first press, the second within 4 s dials 112 (the call card follows)
  void sos() {
    if (sosArmed.isActive()) { sosArmed.stop(); command("call", "emergency"); }
    else sosArmed.start(4000);
    sosText();
  }
  void sosText() {
    if (!sosButton) return;
    gtk_button_set_label(GTK_BUTTON(sosButton), (sosArmed.isActive() ? tr("CALL 112?  PRESS AGAIN", "ПОЗВОНИТЬ 112?  ЕЩЁ РАЗ")
                                                                     : tr("SOS · 112", "SOS · 112")).toUtf8().constData());
  }
  // the media card and the notifications: lock.toml decides how much shows
  void showFeed() {
    if (!feed) return;
    const auto lockToml = tomlfile::read(tomlfile::titanConfig("lock"));
    const bool privacy = lockToml.value("privacy", "true").trimmed() != "false";
    const bool showMedia = lockToml.value("show_media", "true").trimmed() != "false";
    const bool playing = showMedia && !media["title"].toString().isEmpty();
    gtk_widget_set_visible(mediaBox, playing);
    if (playing) {
      gtk_label_set_text(GTK_LABEL(mediaTitle), media["title"].toString().toUtf8().constData());
      gtk_label_set_text(GTK_LABEL(mediaArtist), media["artist"].toString().toUtf8().constData());
      gtk_widget_set_visible(mediaArtist, !media["artist"].toString().isEmpty());
      gtk_button_set_label(GTK_BUTTON(mediaPlay), media["playing"].toBool() ? "⏸" : "▶");
    }
    while (auto *child = gtk_widget_get_first_child(feed)) gtk_box_remove(GTK_BOX(feed), child);
    // notifications on the lock screen at all: the desktops' own switch
    if (!settingOn(notificationSettings, "show-in-lock-screen", true)) return;
    auto line = [](const QString &text, const char *cls) {
      auto *l = gtk_label_new(text.toUtf8().constData());
      gtk_widget_add_css_class(l, cls);
      gtk_label_set_xalign(GTK_LABEL(l), 0);
      gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
      return l;
    };
    if (privacy) {
      // only who wrote and how many: "TELEGRAM · 3"
      QStringList order;
      QHash<QString, int> counts;
      for (const auto &v : notes) {
        const auto app = v.toObject()["app"].toString();
        if (!counts.contains(app)) order << app;
        ++counts[app];
      }
      for (const auto &app : order) {
        auto *row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_add_css_class(row, "note");
        gtk_box_append(GTK_BOX(row), line(app.toUpper() + "  ·  " + QString::number(counts[app]), "note-app"));
        gtk_box_append(GTK_BOX(feed), row);
      }
      return;
    }
    for (const auto &v : notes) {
      const auto n = v.toObject();
      auto *row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
      gtk_widget_add_css_class(row, "note");
      gtk_box_append(GTK_BOX(row), line(n["app"].toString().toUpper() + "  " + n["time"].toString(), "note-app"));
      gtk_box_append(GTK_BOX(row), line(n["summary"].toString(), "note-title"));
      if (!n["body"].toString().isEmpty()) gtk_box_append(GTK_BOX(row), line(n["body"].toString().simplified(), "note-body"));
      gtk_box_append(GTK_BOX(feed), row);
    }
  }
  void showAlarm() {
    if (!alarmBox) return;
    gtk_widget_set_visible(alarmBox, !alarm.isEmpty());
    if (alarm.isEmpty()) return;
    const bool timer = alarm["timer"].toBool();
    gtk_label_set_text(GTK_LABEL(alarmTitle), (timer ? tr("TIMER", "ТАЙМЕР") : alarm["time"].toString()).toUtf8().constData());
    const auto label = alarm["label"].toString();
    gtk_label_set_text(GTK_LABEL(alarmLabel), (label.isEmpty() ? tr("Alarm", "Будильник") : label).toUtf8().constData());
    gtk_button_set_label(GTK_BUTTON(snoozeButton), tr("SNOOZE", "ОТЛОЖИТЬ").toUtf8().constData());
    gtk_button_set_label(GTK_BUTTON(dismissButton), tr("DISMISS", "ВЫКЛЮЧИТЬ").toUtf8().constData());
  }
  void showCall() {
    if (!callBox) return;
    const auto state = call["state"].toString();
    gtk_widget_set_visible(callBox, !state.isEmpty());
    if (state.isEmpty()) return;
    const bool ringing = state == "ringing-in" || state == "waiting";
    const auto title = call["name"].toString().isEmpty() ? call["number"].toString() : call["name"].toString();
    gtk_label_set_text(GTK_LABEL(callTitle), (title.isEmpty() ? tr("Unknown number", "Неизвестный номер") : title).toUtf8().constData());
    const QString stateText = ringing ? tr("Incoming call", "Входящий звонок") : state == "active" ? tr("In call", "Разговор")
                              : state == "dialing" || state == "ringing-out" ? tr("Calling…", "Вызов…") : tr("Call", "Звонок");
    // two SIMs: which one is called ("Incoming call · SIM 2 · МегаФон")
    const auto sim = call["sim"].toString();
    gtk_label_set_text(GTK_LABEL(callState), (sim.isEmpty() ? stateText : stateText + " · " + sim).toUtf8().constData());
    gtk_button_set_label(GTK_BUTTON(answerButton), tr("ANSWER", "ОТВЕТИТЬ").toUtf8().constData());
    gtk_button_set_label(GTK_BUTTON(declineButton), tr("DECLINE", "ОТКЛОНИТЬ").toUtf8().constData());
    gtk_button_set_label(GTK_BUTTON(speakerButton), (tr("SPEAKER", "ГРОМКАЯ") + (call["speaker"].toBool() ? " ●" : "")).toUtf8().constData());
    gtk_button_set_label(GTK_BUTTON(hangupButton), tr("HANG UP", "ЗАВЕРШИТЬ").toUtf8().constData());
    gtk_widget_set_visible(answerButton, ringing);
    gtk_widget_set_visible(declineButton, ringing);
    gtk_widget_set_visible(speakerButton, !ringing && call["speakerAvailable"].toBool());
    gtk_widget_set_visible(hangupButton, !ringing);
  }
  void texts() {
    sosText();
    const auto now = QDateTime::currentDateTime();
    const QLocale locale(russian() ? QLocale::Russian : QLocale::English);
    // the desktops' clock settings: 24/12 hours, the date, the day of the week
    const bool clock24 = settingText(interfaceSettings, "clock-format") != "12h";
    const bool showDate = settingOn(interfaceSettings, "clock-show-date", true);
    const bool showWeekday = settingOn(interfaceSettings, "clock-show-weekday", true);
    const auto clockText = clock24 ? now.toString("HH:mm") : locale.toString(now.time(), "h:mm AP");
    for (auto *l : clocks) gtk_label_set_text(GTK_LABEL(l), clockText.toUtf8().constData());
    for (auto *l : dates) {
      gtk_widget_set_visible(l, showDate || showWeekday);
      const QString format = showDate && showWeekday ? "dddd · d MMMM" : showDate ? "d MMMM" : "dddd";
      gtk_label_set_text(GTK_LABEL(l), locale.toString(now.date(), format).toUpper().toUtf8().constData());
    }
    const auto battery = appearance["battery"].toObject();
    const bool charging = battery["charging"].toBool() && battery["level"].toInt(-1) >= 0;
    const auto chargeText = (QStringLiteral("⚡ ") + tr("CHARGING", "ЗАРЯДКА") + QStringLiteral(" · %1%").arg(battery["level"].toInt())).toUtf8();
    for (auto *l : charges) {
      gtk_widget_set_visible(l, charging);
      if (charging) gtk_label_set_text(GTK_LABEL(l), chargeText.constData());
    }
    if (!prompt) return;
    // the PIN stage's title only: no hints on the lock screen
    const QString ask = digitsOnly() ? QStringLiteral("PIN")
                        : cfg.legacyPin ? tr("Account password (set the PIN again in Settings)", "Пароль учётной записи (PIN нужно задать заново в настройках)")
                                        : tr("Password", "Пароль");
    gtk_label_set_text(GTK_LABEL(prompt), ask.toUtf8().constData());
    QString line;
    if (cfg.method != "none" && authService().isEmpty()) line = tr("No PAM service to check it", "Нет службы PAM для проверки");
    else if (checking) line = tr("Checking…", "Проверка…");
    else line = pinLine;
    gtk_label_set_text(GTK_LABEL(status), pamText(line, russian()).toUtf8().constData());
    if (okKey) gtk_widget_set_sensitive(okKey, !checking && !pinPause.isActive());
    if (fpLabel) {
      QString fpText = fpLine;
      if (fp == Fp::Paused)
        fpText = tr("Too many attempts. Fingerprint again in %1 s", "Слишком много попыток. Отпечаток снова через %1 с")
                     .arg(std::max<qint64>(0, fpPausedUntil - QDateTime::currentSecsSinceEpoch()));
      else if (fp == Fp::NeedsPin) fpText = tr("Enter the PIN to use the fingerprint again", "Введите PIN, чтобы снова пользоваться отпечатком");
      else if (!screenOn || fp != Fp::Failed) fpText.clear();     // no hints: only what went wrong
      gtk_label_set_text(GTK_LABEL(fpLabel), fpText.toUtf8().constData());
      if (fpArea) gtk_widget_queue_draw(fpArea);
    }
  }

  void style() {
    const auto t = appearance["theme"].toObject();
    auto color = [&t](const char *key, const char *fallback) {
      GdkRGBA parsed;
      const auto s = t[key].toString(fallback).toUtf8();
      if (!gdk_rgba_parse(&parsed, s.constData())) gdk_rgba_parse(&parsed, fallback);
      char *out = gdk_rgba_to_string(&parsed);
      const QString result = QString::fromUtf8(out);
      g_free(out);
      return result;
    };
    const QString mono = "'DejaVu Sans Mono'";
    const QString body = appearance["style"].toString() == "raster" ? mono : "'DejaVu Sans'";
    const QString sheet = QString(
      "#field-lock { background: %1; color: %2; padding: 28px; border: 2px solid %3; }"
      "#field-lock label { color: %2; font-family: %7; }"
      "#field-lock .head { font-family: %6; font-size: 13px; color: %4; letter-spacing: 2px; border-bottom: 1px solid %5; padding-bottom: 6px; }"
      "#field-lock .clock { font-family: %6; font-size: 96px; font-weight: bold; color: %3; }"
      "#field-lock .date { font-family: %6; font-size: 15px; color: %4; }"
      "#field-lock .charge { font-family: %6; font-size: 15px; font-weight: bold; color: %3; letter-spacing: 1px; }"
      "#field-lock .prompt { font-size: 15px; }"
      "#field-lock .status { font-size: 14px; color: %8; min-height: 20px; }"
      "#field-lock .fp-row { border-top: 1px solid %5; border-bottom: 1px solid %5; padding: 8px 0; margin: 4px 0; }"
      "#field-lock .fp { font-family: %6; font-size: 14px; color: %4; letter-spacing: 1px; }"
      "#field-lock text, #field-lock passwordentry { background: %9; color: %2; border-radius: 0; caret-color: %3; font-family: %6; font-size: 22px; }"
      "#field-lock passwordentry { border: 1px solid %3; padding: 8px 10px; box-shadow: none; }"
      "#field-lock button { background: %3; color: %1; border-radius: 0; border: none; box-shadow: none; padding: 10px; font-family: %6; font-weight: bold; }"
      "#field-lock button label { color: %1; }"
      "#field-lock button:disabled { opacity: .45; }"
      "#field-lock .call { border: 1px solid %3; padding: 12px; margin: 6px 0; background: %9; }"
      "#field-lock .call-title { font-family: %6; font-size: 24px; font-weight: bold; }"
      "#field-lock .call-state { font-family: %6; color: %3; }"
      "#field-lock button.danger { background: %8; }"
      "#field-lock .media { border: 1px solid %5; padding: 10px; margin: 4px 0; background: %9; }"
      "#field-lock .media button { padding: 6px; font-size: 18px; }"
      "#field-lock .note { border-left: 2px solid %3; padding: 5px 10px; background: %9; }"
      "#field-lock .note-app { font-family: %6; font-size: 11px; color: %3; letter-spacing: 1px; }"
      "#field-lock .note-title { font-weight: bold; font-size: 15px; }"
      "#field-lock .note-body { color: %4; font-size: 13px; }"
      "#field-lock button.sos { background: transparent; border: 1px solid %8; padding: 6px; }"
      "#field-lock button.sos label { color: %8; font-size: 12px; letter-spacing: 1px; }"
      "#field-lock #lock-pin { padding-bottom: 6px; }"
      "#field-lock #lock-pin .prompt { font-family: %6; font-size: 18px; letter-spacing: 3px; color: %4; }"
      "#field-lock button.key { background: %9; border: 1px solid %5; min-height: 56px; padding: 0; }"
      "#field-lock button.key label { color: %2; font-family: %6; font-size: 24px; font-weight: normal; }"
      "#field-lock button.key:active { background: %3; }"
      "#field-lock button.key:active label { color: %1; }"
      "#field-lock button.quiet { background: transparent; border: 1px solid %5; padding: 6px; }"
      "#field-lock button.quiet label { color: %4; }")
      .arg(color("bg", "#080c07"), color("ink", "#e1e9cd"), color("accent", "#c1e77b"), color("muted", "#a6b293"), color("line", "#53643a"))
      .arg(mono, body, color("danger", "#f19c81"), color("surface", "#161e10"));
    // the look's wallpaper (already treated in its palette by the shell): behind the card
    QString extra;
    // a picture of its own for the lock screen (the desktops' setting), else the look's wallpaper
    GVariant *set = screensaverSettings && !settingText(screensaverSettings, "picture-uri").isEmpty()
                        ? g_settings_get_user_value(screensaverSettings, "picture-uri") : nullptr;
    if (set) g_variant_unref(set);
    const auto ownPath = lockproto::ownLockPicture(settingText(screensaverSettings, "picture-uri"), set != nullptr);
    const auto wallpaper = !ownPath.isEmpty() ? ownPath : appearance["wallpaper"].toString();
    if (wallpaper.startsWith('/') && QFileInfo(wallpaper).isFile() && !wallpaper.contains('"') && !wallpaper.contains('\\'))
      extra = QString("#field-lock { background-color: %2; background-image: linear-gradient(alpha(%2, 0.45), alpha(%2, 0.45)), url(\"file://%1\");"
                      " background-size: cover; background-position: center; }")
                  .arg(wallpaper, color("bg", "#080c07"));
    gtk_css_provider_load_from_string(css, (sheet + extra).toUtf8().constData());
  }
};

// --set-method none | pin | password: the settings write the method here once PAM agreed
// (the shell checked the current PIN, or changed the account password). The fields of the old
// scrypt PIN go with the first new PIN: nothing secret stays in lock.toml.
static int setMethod(const QByteArray &method) {
  if (method != "none" && method != "pin" && method != "password") return 2;
  const auto path = lockproto::configPath();
  if (method != "none") {
    QFile in(path);
    if (in.open(QIODevice::ReadOnly | QIODevice::Text)) {
      QStringList kept;
      for (const auto &line : QString::fromUtf8(in.readAll()).split('\n'))
        if (!line.trimmed().startsWith("pin_")) kept << line;
      in.close();
      QFile out(path);
      if (out.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) out.write(kept.join('\n').toUtf8());
    }
  }
  return tomlfile::write(path, "method", '"' + QString(method) + '"', true) ? 0 : 1;
}

int main(int argc, char **argv) {
  if (argc >= 3 && QByteArray(argv[1]) == "--pam-helper")
    return lockauth::runHelper(QString::fromLatin1(argv[2]), argc >= 4 ? QString::fromLatin1(argv[3]) : QString());
  if (argc == 3 && QByteArray(argv[1]) == "--set-method") return setMethod(argv[2]);
  const bool daemonize = argc > 1 && QByteArray(argv[1]) == "--daemonize";
  // One lock screen per session
  const auto pidPath = runtimePath("field-signal-lock.pid").toLocal8Bit();
  const int pidFd = open(pidPath.constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (pidFd < 0 || flock(pidFd, LOCK_EX | LOCK_NB) != 0) {
    qInfo("Already locked");
    return 0;
  }
  int ready[2] = {-1, -1};
  if (daemonize) {
    if (pipe(ready) != 0) return 1;
    const pid_t child = fork();
    if (child < 0) return 1;
    if (child > 0) {               // wait for "locked", then return like swaylock --daemonize
      close(ready[1]);
      char c = 0;
      return read(ready[0], &c, 1) == 1 && c == 'L' ? 0 : 1;
    }
    close(ready[0]);
    setsid();
  }
  if (ftruncate(pidFd, 0) == 0) { const auto pid = QByteArray::number(getpid()) + '\n'; (void)!write(pidFd, pid.constData(), pid.size()); }
  QCoreApplication app(argc, argv);
  if (!gtk_init_check() || !gtk_session_lock_is_supported()) {
    qCritical("The compositor does not offer ext-session-lock");
    return 2;
  }
  if (!QString(app.eventDispatcher()->metaObject()->className()).contains("Glib")) {
    qCritical("Lock requires Qt's GLib event dispatcher");
    return 1;
  }
  Lock lock(daemonize ? ready[1] : -1);
  if (!gtk_session_lock_instance_lock(lock.lock)) return 1;
  return app.exec();
}
