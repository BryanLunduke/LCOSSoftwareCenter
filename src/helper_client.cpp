// SPDX-License-Identifier: GPL-3.0-or-later

#include "helper_client.hpp"

#include "safety.hpp"

#include <glib.h>
#include <glibmm/spawn.h>

#include <cerrno>
#include <cstring>

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

namespace lcos {
namespace sc {

namespace {

std::string one_line(std::string text) {
  for (char& c : text) {
    if (c == '\n' || c == '\r') {
      c = ' ';
    }
  }
  return text;
}

}  // namespace

std::string sanitize_helper_line(const std::string& raw) {
  if (raw.empty()) {
    return {};
  }
  std::string no_nul;
  no_nul.reserve(raw.size());
  for (char ch : raw) {
    if (ch != '\0') {
      no_nul.push_back(ch);
    }
  }
  if (no_nul.empty()) {
    return {};
  }
  gchar* valid = g_utf8_make_valid(no_nul.data(), static_cast<gssize>(no_nul.size()));
  std::string out = valid != nullptr ? std::string(valid) : std::string();
  g_free(valid);
  return out;
}

std::string helper_executable() {
  char buf[4096];
  const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof buf - 1);
  if (n > 0) {
    buf[n] = '\0';
    const std::string exe(buf);
    const auto slash = exe.rfind('/');
    if (slash != std::string::npos) {
      const std::string sibling = exe.substr(0, slash) + "/lcos-software-center-priv";
      if (g_file_test(sibling.c_str(), G_FILE_TEST_IS_EXECUTABLE)) {
        return sibling;
      }
    }
  }
  return std::string(LCOS_SC_LIBEXECDIR) + "/lcos-software-center-priv";
}

HelperClient::HelperClient(HelperCallbacks callbacks) : cb_(std::move(callbacks)) {}

HelperClient::~HelperClient() {
  io_conn_.disconnect();
  child_conn_.disconnect();
  if (pid_ != 0 && !child_exited_ && !started_work_) {
    ::kill(pid_, SIGTERM);
  }
  if (pid_ != 0 && !child_exited_) {
    int status = 0;
    ::waitpid(pid_, &status, WNOHANG);
  }
  if (cancel_fd_ >= 0) {
    ::close(cancel_fd_);
    cancel_fd_ = -1;
  }
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
}

bool HelperClient::start(const std::string& verb, const std::string& app_id, std::string* error,
                         bool autoremove) {
  if (verb != "install" && verb != "remove" && verb != "recover" && verb != "update") {
    if (error != nullptr) {
      *error = "Internal error.";
    }
    return false;
  }
  if (verb != "recover" && verb != "update" && !valid_app_id(app_id)) {
    if (error != nullptr) {
      *error = "That program is not in the catalog.";
    }
    return false;
  }
  const std::string helper = helper_executable();
  if (!g_file_test(helper.c_str(), G_FILE_TEST_IS_EXECUTABLE)) {
    if (error != nullptr) {
      *error = "The privileged helper is not installed (" + helper + ").";
    }
    return false;
  }
  if (!g_file_test("/usr/bin/pkexec", G_FILE_TEST_IS_EXECUTABLE)) {
    if (error != nullptr) {
      *error = "pkexec is not installed, so Software Install-inator cannot ask for permission.";
    }
    return false;
  }
  std::vector<std::string> argv = {"pkexec", helper};
  if (verb == "recover" || verb == "update") {
    argv.push_back(verb);
  } else {
    argv.push_back(verb);
    argv.push_back(app_id);
    if (verb == "remove" && !autoremove) {
      argv.push_back("no-autoremove");
    }
  }
  int in_fd = -1;
  int out_fd = -1;
  Glib::Pid pid = 0;
  try {
    Glib::spawn_async_with_pipes(
        "", argv, Glib::SPAWN_DO_NOT_REAP_CHILD | Glib::SPAWN_SEARCH_PATH,
        sigc::slot<void>([] { ::dup2(STDOUT_FILENO, STDERR_FILENO); }), &pid, &in_fd, &out_fd,
        nullptr);
  } catch (const Glib::Error& ex) {
    if (error != nullptr) {
      *error = ex.what();
    }
    return false;
  }
  cancel_fd_ = in_fd;
  if (cancel_fd_ >= 0) {
    const int cflags = ::fcntl(cancel_fd_, F_GETFD, 0);
    if (cflags >= 0) {
      ::fcntl(cancel_fd_, F_SETFD, cflags | FD_CLOEXEC);
    }
  }
  fd_ = out_fd;
  pid_ = pid;
  const int flags = ::fcntl(fd_, F_GETFL, 0);
  ::fcntl(fd_, F_SETFL, flags | O_NONBLOCK);
  auto self = shared_from_this();
  io_conn_ = Glib::signal_io().connect(
      [self](Glib::IOCondition cond) { return self->on_io(cond); }, fd_,
      Glib::IO_IN | Glib::IO_HUP | Glib::IO_ERR);
  child_conn_ = Glib::signal_child_watch().connect(
      [self](GPid, int status) {
        if (WIFEXITED(status)) {
          self->exit_code_ = WEXITSTATUS(status);
        } else if (WIFSIGNALED(status)) {
          self->exit_code_ = 128 + WTERMSIG(status);
        } else {
          self->exit_code_ = 1;
        }
        self->child_exited_ = true;
        Glib::spawn_close_pid(self->pid_);
        self->maybe_finish();
      },
      pid);
  return true;
}

void HelperClient::cancel() {
  if (dpkg_phase_ || pid_ == 0 || child_exited_) {
    return;
  }
  cancelled_ = true;
  if (cancel_fd_ >= 0) {
    ::close(cancel_fd_);
    cancel_fd_ = -1;
  }
  ::kill(pid_, SIGTERM);
}

bool HelperClient::on_io(Glib::IOCondition cond) {
  char buf[4096];
  while (fd_ >= 0) {
    const ssize_t n = ::read(fd_, buf, sizeof buf);
    if (n > 0) {
      pending_.append(buf, buf + n);
      continue;
    }
    if (n == 0) {
      eof_ = true;
      break;
    }
    if (errno == EINTR) {
      continue;
    }
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      break;
    }
    eof_ = true;
    break;
  }
  if ((cond & (Glib::IO_HUP | Glib::IO_ERR)) != 0) {
    // One more non-blocking read, then treat the pipe as finished if empty.
    if (fd_ >= 0) {
      const ssize_t n = ::read(fd_, buf, sizeof buf);
      if (n > 0) {
        pending_.append(buf, buf + n);
      } else if (n == 0 || (n < 0 && errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)) {
        eof_ = true;
      }
    }
  }
  size_t pos = 0;
  while ((pos = pending_.find('\n')) != std::string::npos) {
    handle_line(pending_.substr(0, pos));
    pending_.erase(0, pos + 1);
  }
  if (eof_ && !pending_.empty()) {
    handle_line(pending_);
    pending_.clear();
  }
  maybe_finish();
  return !eof_;
}

void HelperClient::handle_line(const std::string& raw) {
  const std::string clean = sanitize_helper_line(raw);
  const HelperLine event = parse_helper_line(clean);
  if (event.kind == HelperLineKind::Step) {
    started_work_ = true;
    if (cb_.on_step) {
      cb_.on_step(event.step, event.total, event.text);
    }
    return;
  }
  if (event.kind == HelperLineKind::Progress) {
    started_work_ = true;
    if (cb_.on_progress) {
      cb_.on_progress(event.progress);
    }
    return;
  }
  if (event.kind == HelperLineKind::Error) {
    started_work_ = true;
    error_ = hide_base_codename(one_line(event.text));
    if (cb_.on_log) {
      cb_.on_log(error_);
    }
    return;
  }
  if (event.kind == HelperLineKind::Ok) {
    started_work_ = true;
    return;
  }
  if (event.kind == HelperLineKind::Phase) {
    started_work_ = true;
    if (event.text == "dpkg") {
      dpkg_phase_ = true;
    }
    if (cb_.on_phase) {
      cb_.on_phase(event.text);
    }
    return;
  }
  if (event.kind == HelperLineKind::Rate) {
    started_work_ = true;
    if (cb_.on_rate) {
      cb_.on_rate(event.rate_bps, event.eta_sec);
    }
    return;
  }
  if (!event.text.empty()) {
    started_work_ = true;
    if (cb_.on_log) {
      cb_.on_log(hide_base_codename(event.text));
    }
  }
}

void HelperClient::maybe_finish() {
  if (finished_ || !eof_ || !child_exited_) {
    return;
  }
  finished_ = true;
  io_conn_.disconnect();
  if (cancel_fd_ >= 0) {
    ::close(cancel_fd_);
    cancel_fd_ = -1;
  }
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
  if (cancelled_ && error_.empty()) {
    error_ = "Cancelled.";
  } else if (exit_code_ != 0 && error_.empty()) {
    if (exit_code_ == 126) {
      error_ = "Authentication was cancelled.";
    } else if (exit_code_ == 127) {
      error_ = "No authentication agent is running, or the request was not authorized.";
    } else {
      error_ = "Could not finish (the helper exited with status " + std::to_string(exit_code_) +
               ").";
    }
  }
  if (cb_.on_done) {
    cb_.on_done(exit_code_, error_);
  }
}

}  // namespace sc
}  // namespace lcos
