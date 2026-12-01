#pragma once
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <functional>

// PipeWire's graph as its own tool shows it: dump() is one `pw-dump` (the JSON array), and while
// someone watches, `pw-dump --monitor` runs and every change it prints (a profile, a node coming
// or going, a node's state) becomes one changed() a moment later. Events only: nothing runs
// while nobody watches, and no timer polls. Without pw-dump (a desktop without PipeWire) the
// dumps are empty and changed() never comes.
class PwMonitor : public QObject {
  Q_OBJECT
public:
  explicit PwMonitor(QObject *parent = nullptr) : QObject(parent) {
    m_settle.setSingleShot(true);
    m_settle.setInterval(350);
    connect(&m_settle, &QTimer::timeout, this, &PwMonitor::changed);
    m_again.setSingleShot(true);
    m_again.setInterval(3000);
    connect(&m_again, &QTimer::timeout, this, &PwMonitor::run);
    connect(&m_process, &QProcess::readyReadStandardOutput, this, [this] {
      m_process.readAllStandardOutput();
      m_settle.start();
    });
    connect(&m_process, &QProcess::finished, this, [this] { if (m_watchers > 0) m_again.start(); });
  }
  ~PwMonitor() override { stop(); }
  // watch(true) from each user that needs events, watch(false) when it no longer does
  void watch(bool on) {
    m_watchers = qMax(0, m_watchers + (on ? 1 : -1));
    if (m_watchers > 0 && m_process.state() == QProcess::NotRunning) run();
    if (m_watchers == 0) stop();
  }
  bool watching() const { return m_watchers > 0; }
  // one snapshot of the graph; done gets "" when pw-dump is not there or fails
  static void dump(QObject *context, std::function<void(const QByteArray &)> done) {
    auto *process = new QProcess(context);
    QPointer<QObject> alive(context);
    QObject::connect(process, &QProcess::finished, context, [process, done, alive] {
      const auto out = process->exitStatus() == QProcess::NormalExit ? process->readAllStandardOutput() : QByteArray();
      process->deleteLater();
      if (alive) done(out);
    });
    QObject::connect(process, &QProcess::errorOccurred, context, [process, done, alive](QProcess::ProcessError e) {
      if (e != QProcess::FailedToStart) return;
      process->deleteLater();
      if (alive) done({});
    });
    process->start("pw-dump", {"--no-colors"});
  }
Q_SIGNALS:
  void changed();
private:
  void run() {
    if (m_watchers <= 0 || m_process.state() != QProcess::NotRunning) return;
    m_process.start("pw-dump", {"--monitor", "--no-colors"});
  }
  void stop() {
    m_again.stop();
    m_settle.stop();
    if (m_process.state() == QProcess::NotRunning) return;
    m_process.terminate();
    if (!m_process.waitForFinished(500)) m_process.kill();
  }
  QProcess m_process;
  QTimer m_settle, m_again;
  int m_watchers = 0;
};
