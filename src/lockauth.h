// The PAM helper of the lock screen and the settings (LOCK-AUTH-spec.md §3–§5): a separate
// process, as kcheckpass or unix_chkpwd, so the UI never blocks, the helper can be killed and
// its crash never takes the lock screen down. The secret comes on stdin only (never in the
// arguments or the environment) and is wiped after the call.
//   field-signal-lock --pam-helper auth SERVICE    stdin: the PIN / password (empty: fingerprint)
//   field-signal-lock --pam-helper passwd          stdin: the current one, then the new one
//     The change runs the setuid /usr/bin/passwd on a pseudo-terminal, as GNOME Settings does:
//     pam_chauthtok in an unprivileged process cannot write /etc/shadow (titan2-fp README.pam).
//     passwd's PAM stack (pam_unix, pam_t2fp) does the change and the sensor's PIN follows.
// stdout: lockproto's lines (info / error / result).
#pragma once
#include "lockproto.h"
#include <security/pam_appl.h>
#include <cerrno>
#include <poll.h>
#include <pty.h>
#include <sys/wait.h>
#include <termios.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <pwd.h>
#include <string>
#include <unistd.h>

namespace lockauth {
using namespace lockproto;

inline QString runtimePath(const QString &name) {
  return qEnvironmentVariable("XDG_RUNTIME_DIR", QDir::tempPath()) + '/' + name;
}

namespace detail {
struct Conversation {
  std::string current, fresh;     // auth: current is the secret; passwd: current, then new
  bool passwd = false, usedCurrent = false;
  int prompts = 0;
};
inline void say(const char *kind, const char *text) {
  std::string clean = text ? text : "";
  for (auto &c : clean)
    if (c == '\n' || c == '\t' || c == '\r') c = ' ';
  std::printf("%s\t%s\n", kind, clean.c_str());
  std::fflush(stdout);
}
inline int converse(int n, const pam_message **msg, pam_response **resp, void *data) {
  auto *c = static_cast<Conversation *>(data);
  auto *answers = static_cast<pam_response *>(calloc(size_t(n), sizeof(pam_response)));
  if (!answers) return PAM_BUF_ERR;
  for (int i = 0; i < n; ++i) {
    switch (msg[i]->msg_style) {
    case PAM_PROMPT_ECHO_OFF:
    case PAM_PROMPT_ECHO_ON: {
      const std::string *answer = &c->current;
      if (c->passwd) {
        // the current password first (asked by name, or the first prompt of a user), then the new
        const bool current = lockproto::asksCurrent(QString::fromUtf8(msg[i]->msg ? msg[i]->msg : ""))
                             || (!c->usedCurrent && c->prompts == 0 && getuid() != 0);
        answer = current ? &c->current : &c->fresh;
        if (current) c->usedCurrent = true;
      }
      ++c->prompts;
      say("prompt", "");
      answers[i].resp = strdup(answer->c_str());
      break;
    }
    case PAM_TEXT_INFO: say("info", msg[i]->msg); break;
    case PAM_ERROR_MSG: say("error", msg[i]->msg); break;
    default: break;
    }
  }
  *resp = answers;
  return PAM_SUCCESS;
}
inline void wipe(std::string &s) {
  if (!s.empty()) explicit_bzero(s.data(), s.size());
  s.clear();
}
inline std::string readLine() {
  std::string line;
  for (int c; (c = std::getchar()) != EOF && c != '\n' && line.size() < 512;) line += char(c);
  return line;
}
}  // namespace detail

inline QString passwdProgram() { return qEnvironmentVariable("FIELD_SIGNAL_PASSWD", "/usr/bin/passwd"); }

// passwd on a pty: its prompts are answered (the current password first, then the new one
// twice), everything else it says goes out as info / error lines; the result is its exit
namespace detail {
inline int changeWithPasswd(std::string &current, std::string &fresh) {
  const auto program = passwdProgram().toLocal8Bit();
  int master = -1;
  termios mode{};
  cfmakeraw(&mode);
  mode.c_lflag &= ~tcflag_t(ECHO);
  const pid_t child = forkpty(&master, nullptr, &mode, nullptr);
  if (child < 0) { std::printf("result\t%d\tforkpty failed\n", PAM_SYSTEM_ERR); std::fflush(stdout); return 1; }
  if (child == 0) {
    // English prompts whatever the session's language (they are matched below)
    setenv("LC_ALL", "C", 1);
    setenv("LANG", "C", 1);
    execl(program.constData(), program.constData(), static_cast<char *>(nullptr));
    _exit(127);
  }
  std::string pending;
  bool usedCurrent = false, failedAuth = false;
  int prompts = 0;
  auto flushLines = [&](bool all) {
    for (size_t at; (at = pending.find_first_of("\r\n")) != std::string::npos || (all && !pending.empty());) {
      std::string line = at == std::string::npos ? pending : pending.substr(0, at);
      pending.erase(0, at == std::string::npos ? pending.size() : at + 1);
      while (!line.empty() && (line.back() == ' ' || line.back() == '\r')) line.pop_back();
      if (line.empty() || line.rfind("Changing password for", 0) == 0) continue;
      const auto text = QString::fromUtf8(line.c_str());
      if (text.contains("Authentication failure", Qt::CaseInsensitive) || text.contains("incorrect", Qt::CaseInsensitive)) failedAuth = true;
      const bool bad = text.contains("BAD PASSWORD", Qt::CaseInsensitive) || text.contains("error", Qt::CaseInsensitive)
                       || text.contains("fail", Qt::CaseInsensitive) || text.contains("not ", Qt::CaseInsensitive);
      say(bad ? "error" : "info", line.c_str());
    }
  };
  for (;;) {
    pollfd pfd{master, POLLIN, 0};
    const int ready = poll(&pfd, 1, 400);
    if (ready < 0 && errno == EINTR) continue;
    if (ready > 0) {
      char buf[512];
      const ssize_t n = read(master, buf, sizeof buf);
      if (n <= 0) break;   // EIO: the child closed the terminal
      pending.append(buf, size_t(n));
      flushLines(false);
      continue;
    }
    // quiet: a prompt waits without a newline ("Current password: ")
    std::string prompt = pending;
    while (!prompt.empty() && prompt.back() == ' ') prompt.pop_back();
    if (prompt.empty() || prompt.back() != ':') {
      if (waitpid(child, nullptr, WNOHANG) == child) { pending.clear(); break; }
      continue;
    }
    pending.clear();
    const bool asksOld = lockproto::asksCurrent(QString::fromUtf8(prompt.c_str())) || (!usedCurrent && prompts == 0 && getuid() != 0);
    if (++prompts > 6) { kill(child, SIGTERM); break; }   // asked again and again: something is wrong
    std::string answer = (asksOld ? current : fresh) + '\n';
    if (asksOld) usedCurrent = true;
    (void)!write(master, answer.data(), answer.size());
    wipe(answer);
  }
  flushLines(true);
  close(master);
  int status = 0;
  waitpid(child, &status, 0);
  const bool ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
  const int code = ok ? PAM_SUCCESS : failedAuth ? PAM_AUTH_ERR : PAM_AUTHTOK_ERR;
  std::printf("result\t%d\t%s\n", code, ok ? "Success" : "passwd failed");
  std::fflush(stdout);
  return ok ? 0 : 1;
}
}  // namespace detail

// returns the process's exit code (0: PAM_SUCCESS)
inline int runHelper(const QString &mode, const QString &service) {
  detail::Conversation conv;
  conv.passwd = mode == "passwd";
  if (mode != "auth" && !conv.passwd) return 2;
  const auto name = (conv.passwd ? QStringLiteral("passwd") : service).toUtf8();
  if (name.isEmpty() || name.contains('/')) { std::printf("result\t%d\tno service\n", PAM_AUTHINFO_UNAVAIL); std::fflush(stdout); return 1; }
  conv.current = detail::readLine();
  if (conv.passwd) {
    conv.fresh = detail::readLine();
    const int rc = detail::changeWithPasswd(conv.current, conv.fresh);
    detail::wipe(conv.current);
    detail::wipe(conv.fresh);
    return rc;
  }
  const passwd *user = getpwuid(getuid());
  pam_conv pc{detail::converse, &conv};
  pam_handle_t *handle = nullptr;
  int rc = user ? pam_start(name.constData(), user->pw_name, &pc, &handle) : PAM_USER_UNKNOWN;
  if (rc == PAM_SUCCESS) {
    if (conv.passwd) rc = pam_chauthtok(handle, 0);
    else {
      rc = pam_authenticate(handle, 0);
      if (rc == PAM_SUCCESS) rc = pam_acct_mgmt(handle, 0);   // an expired account and the like
      if (rc == PAM_SUCCESS) pam_setcred(handle, PAM_REFRESH_CRED);
    }
  }
  const char *why = handle ? pam_strerror(handle, rc) : "pam_start failed";
  std::printf("result\t%d\t%s\n", rc, why ? why : "");
  std::fflush(stdout);
  if (handle) pam_end(handle, rc);
  detail::wipe(conv.current);
  detail::wipe(conv.fresh);
  return rc == PAM_SUCCESS ? 0 : 1;
}
}  // namespace lockauth
