#include "polkitagent.h"
#include <unistd.h>
#ifdef FIELD_SIGNAL_POLKIT
#include <PolkitQt1/Agent/Listener>
#include <PolkitQt1/Agent/Session>
#include <PolkitQt1/Identity>
#include <PolkitQt1/Subject>
#include <pwd.h>

// polkit's listener: one authentication at a time, as every agent does
class Listener : public PolkitQt1::Agent::Listener {
public:
  explicit Listener(PolkitAgent *agent) : m_agent(agent) {
    QObject::connect(agent, &PolkitAgent::responded, this, [this](const QString &text) {
      if (m_session) m_session->setResponse(text);
    });
    QObject::connect(agent, &PolkitAgent::cancelled, this, [this] { cancelAuthentication(); });
  }
  void initiateAuthentication(const QString &, const QString &message, const QString &, const PolkitQt1::Details &,
                              const QString &cookie, const PolkitQt1::Identity::List &identities,
                              PolkitQt1::Agent::AsyncResult *result) override {
    if (m_session || identities.isEmpty()) {
      result->setError("Another authentication is in progress");
      result->setCompleted();
      return;
    }
    // the session's own user when they may authorise, else the first administrator offered
    PolkitQt1::Identity chosen = identities.first();
    const auto self = PolkitQt1::UnixUserIdentity(getuid());
    for (const auto &id : identities)
      if (id.toString() == self.toString()) chosen = id;
    m_result = result;
    m_cookie = cookie;
    m_identity = chosen;
    auto name = chosen.toString();
    if (name.startsWith("unix-user:")) name = name.mid(10);
    m_agent->begin(message, name);
    open();
  }
  bool initiateAuthenticationFinish() override { return true; }
  void cancelAuthentication() override {
    if (m_session) m_session->cancel();
    finish(false);
  }
private:
  void open() {
    m_session = new PolkitQt1::Agent::Session(m_identity, m_cookie, m_result, this);
    connect(m_session, &PolkitQt1::Agent::Session::request, this, [this](const QString &prompt, bool echo) { m_agent->ask(prompt, echo); });
    connect(m_session, &PolkitQt1::Agent::Session::showError, this, [this](const QString &text) { m_agent->fail(text); });
    connect(m_session, &PolkitQt1::Agent::Session::completed, this, [this](bool granted) {
      if (!granted && m_tries++ < 2) {
        // a wrong password: the same session again, as polkit's own agents do
        m_agent->fail(QStringLiteral("✕"));
        m_session->deleteLater();
        m_session = nullptr;
        open();
        return;
      }
      finish(granted);
    });
    m_session->initiate();
  }
  void finish(bool) {
    if (m_session) { m_session->deleteLater(); m_session = nullptr; }
    if (m_result) { m_result->setCompleted(); m_result = nullptr; }
    m_tries = 0;
    m_agent->end();
  }
  PolkitAgent *m_agent;
  QPointer<PolkitQt1::Agent::Session> m_session;
  PolkitQt1::Agent::AsyncResult *m_result = nullptr;
  PolkitQt1::Identity m_identity;
  QString m_cookie;
  int m_tries = 0;
};
struct PolkitAgent::Backend { Listener listener; explicit Backend(PolkitAgent *a) : listener(a) {} };
#else
struct PolkitAgent::Backend {};
#endif

PolkitAgent::PolkitAgent(QObject *parent) : QObject(parent) {}
PolkitAgent::~PolkitAgent() { delete d; }

bool PolkitAgent::start() {
#ifdef FIELD_SIGNAL_POLKIT
  if (m_registered) return true;
  d = new Backend(this);
  m_registered = d->listener.registerListener(PolkitQt1::UnixSessionSubject(getpid()), "/org/fieldsignal/PolkitAgent");
  if (!m_registered) { delete d; d = nullptr; }
  Q_EMIT changed();
  return m_registered;
#else
  return false;
#endif
}

void PolkitAgent::respond(const QString &text) {
  m_error.clear();
  m_prompt.clear();
  Q_EMIT changed();
  Q_EMIT responded(text);
}
void PolkitAgent::cancel() { Q_EMIT cancelled(); }
void PolkitAgent::begin(const QString &message, const QString &user) {
  m_active = true;
  m_message = message;
  m_user = user;
  m_error.clear();
  m_prompt.clear();
  Q_EMIT changed();
  Q_EMIT requested();
}
void PolkitAgent::ask(const QString &prompt, bool echo) { m_prompt = prompt; m_echo = echo; Q_EMIT changed(); }
void PolkitAgent::fail(const QString &text) { m_error = text; Q_EMIT changed(); }
void PolkitAgent::end() { m_active = false; m_prompt.clear(); Q_EMIT changed(); }
