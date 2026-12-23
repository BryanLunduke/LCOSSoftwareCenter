// SPDX-License-Identifier: GPL-3.0-or-later

#include "process.hpp"

#include "safety.hpp"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <utility>

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

namespace lcos {
namespace sc {
namespace {

struct Pipe {
  int read_fd = -1;
  int write_fd = -1;

  bool open() {
    int fds[2] = {-1, -1};
    if (::pipe(fds) != 0) {
      return false;
    }
    read_fd = fds[0];
    write_fd = fds[1];
    return true;
  }
  void close_read() {
    if (read_fd >= 0) {
      ::close(read_fd);
      read_fd = -1;
    }
  }
  void close_write() {
    if (write_fd >= 0) {
      ::close(write_fd);
      write_fd = -1;
    }
  }
  void close_both() {
    close_read();
    close_write();
  }
};

std::vector<char*> c_argv(std::vector<std::string>* args) {
  std::vector<char*> ptrs;
  ptrs.reserve(args->size() + 1);
  for (auto& arg : *args) {
    ptrs.push_back(arg.data());
  }
  ptrs.push_back(nullptr);
  return ptrs;
}

void exec_child(std::vector<std::string> args) {
  auto ptrs = c_argv(&args);
  ::execvp(ptrs[0], ptrs.data());
  _exit(127);
}

// Read whatever is waiting. Returns false when the pipe is finished.
bool drain(int fd, std::string* buf, bool* open_flag) {
  char tmp[4096];
  while (*open_flag) {
    const ssize_t n = ::read(fd, tmp, sizeof tmp);
    if (n > 0) {
      buf->append(tmp, tmp + n);
      continue;
    }
    if (n == 0) {
      *open_flag = false;
      return false;
    }
    if (errno == EINTR) {
      continue;
    }
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      return true;
    }
    *open_flag = false;
    return false;
  }
  return false;
}

void take_lines(std::string* buf, const std::function<void(const std::string&)>& fn) {
  if (!fn) {
    return;
  }
  size_t pos = 0;
  while ((pos = buf->find('\n')) != std::string::npos) {
    std::string line = buf->substr(0, pos);
    buf->erase(0, pos + 1);
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    fn(line);
  }
}

double apt_status_fraction(const std::string& line) {
  // status:id:percent:message
  std::string fields[3];
  size_t start = 0;
  int field = 0;
  for (size_t i = 0; i <= line.size() && field < 3; ++i) {
    if (i == line.size() || line[i] == ':') {
      fields[field] = line.substr(start, i - start);
      start = i + 1;
      ++field;
    }
  }
  if (field < 3) {
    return -1;
  }
  double pct = 0;
  if (!parse_c_double(fields[2], &pct)) {
    return -1;
  }
  if (pct < 0) {
    return 0;
  }
  if (pct > 100) {
    return 1;
  }
  return pct / 100.0;
}

}  // namespace

CommandOutput capture_command(const std::vector<std::string>& argv, CaptureOptions options) {
  CommandOutput result;
  if (argv.empty() || argv[0].empty()) {
    result.spawn_error = "empty command";
    return result;
  }
  Pipe out;
  Pipe err;
  if (!out.open() || !err.open()) {
    result.spawn_error = std::strerror(errno);
    out.close_both();
    err.close_both();
    return result;
  }
  const pid_t pid = ::fork();
  if (pid < 0) {
    result.spawn_error = std::strerror(errno);
    out.close_both();
    err.close_both();
    return result;
  }
  if (pid == 0) {
    if (options.c_locale) {
      ::setenv("LC_ALL", "C", 1);
      ::setenv("LANG", "C", 1);
      ::setenv("LANGUAGE", "C", 1);
    }
    ::dup2(out.write_fd, STDOUT_FILENO);
    ::dup2(err.write_fd, STDERR_FILENO);
    out.close_both();
    err.close_both();
    exec_child(argv);
  }
  out.close_write();
  err.close_write();
  ::fcntl(out.read_fd, F_SETFL, O_NONBLOCK);
  ::fcntl(err.read_fd, F_SETFL, O_NONBLOCK);
  bool out_open = true;
  bool err_open = true;
  bool reaped = false;
  bool killed = false;
  bool cancel_sent = false;
  int status = 0;
  const auto started = std::chrono::steady_clock::now();
  while (out_open || err_open || !reaped) {
    if (!killed && !cancel_sent && options.should_stop && options.should_stop()) {
      ::kill(pid, SIGTERM);
      cancel_sent = true;
      result.spawn_error = "Cancelled.";
    }
    if (!killed && options.timeout_sec > 0) {
      const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
                               std::chrono::steady_clock::now() - started)
                               .count();
      if (elapsed > options.timeout_sec) {
        ::kill(pid, SIGKILL);
        killed = true;
        result.spawn_error = "The command took too long and was stopped.";
      }
    }
    pollfd fds[2];
    nfds_t nfds = 0;
    int out_i = -1;
    int err_i = -1;
    if (out_open) {
      out_i = static_cast<int>(nfds);
      fds[nfds].fd = out.read_fd;
      fds[nfds].events = POLLIN;
      fds[nfds].revents = 0;
      ++nfds;
    }
    if (err_open) {
      err_i = static_cast<int>(nfds);
      fds[nfds].fd = err.read_fd;
      fds[nfds].events = POLLIN;
      fds[nfds].revents = 0;
      ++nfds;
    }
    if (nfds > 0) {
      const int pr = ::poll(fds, nfds, 200);
      if (pr > 0) {
        if (out_i >= 0 && (fds[out_i].revents & (POLLIN | POLLHUP | POLLERR)) != 0) {
          drain(out.read_fd, &result.out, &out_open);
        }
        if (err_i >= 0 && (fds[err_i].revents & (POLLIN | POLLHUP | POLLERR)) != 0) {
          drain(err.read_fd, &result.err, &err_open);
        }
      }
    }
    if (!reaped) {
      const pid_t w = ::waitpid(pid, &status, WNOHANG);
      if (w == pid || (w < 0 && errno == ECHILD)) {
        reaped = true;
      }
    }
  }
  out.close_read();
  err.close_read();
  if (WIFEXITED(status)) {
    result.code = WEXITSTATUS(status);
  } else if (WIFSIGNALED(status)) {
    result.code = 128 + WTERMSIG(status);
  }
  return result;
}

CommandOutput stream_command(const std::vector<std::string>& argv, const StreamOptions& options,
                             const StreamHandlers& handlers) {
  CommandOutput result;
  if (argv.empty() || argv[0].empty()) {
    result.spawn_error = "empty command";
    return result;
  }
  Pipe log;
  Pipe status;
  if (!log.open() || (options.apt_status_fd && !status.open())) {
    result.spawn_error = std::strerror(errno);
    log.close_both();
    status.close_both();
    return result;
  }
  const pid_t pid = ::fork();
  if (pid < 0) {
    result.spawn_error = std::strerror(errno);
    log.close_both();
    status.close_both();
    return result;
  }
  if (pid == 0) {
    ::setpgid(0, 0);
    ::dup2(log.write_fd, STDOUT_FILENO);
    ::dup2(log.write_fd, STDERR_FILENO);
    if (options.apt_status_fd) {
      ::dup2(status.write_fd, 3);
      status.close_both();
    }
    log.close_both();
    exec_child(argv);
  }
  ::setpgid(pid, pid);
  log.close_write();
  status.close_write();
  ::fcntl(log.read_fd, F_SETFL, O_NONBLOCK);
  if (options.apt_status_fd) {
    ::fcntl(status.read_fd, F_SETFL, O_NONBLOCK);
  }
  std::string log_pending;
  std::string status_pending;
  bool log_open = true;
  bool status_open = options.apt_status_fd;
  bool reaped = false;
  bool killed = false;
  bool cancel_sent = false;
  int wait_status = 0;
  const auto started = std::chrono::steady_clock::now();
  while (log_open || status_open || !reaped) {
    if (!killed && !cancel_sent && options.should_stop && options.should_stop()) {
      ::kill(-pid, SIGTERM);
      cancel_sent = true;
      result.spawn_error = "Cancelled.";
    }
    if (!killed && options.timeout_sec > 0) {
      const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
                               std::chrono::steady_clock::now() - started)
                               .count();
      if (elapsed > options.timeout_sec) {
        ::kill(-pid, SIGKILL);
        killed = true;
        result.spawn_error = "The command took too long and was stopped.";
      }
    }
    pollfd fds[2];
    nfds_t nfds = 0;
    int log_i = -1;
    int status_i = -1;
    if (log_open) {
      log_i = static_cast<int>(nfds);
      fds[nfds].fd = log.read_fd;
      fds[nfds].events = POLLIN;
      fds[nfds].revents = 0;
      ++nfds;
    }
    if (status_open) {
      status_i = static_cast<int>(nfds);
      fds[nfds].fd = status.read_fd;
      fds[nfds].events = POLLIN;
      fds[nfds].revents = 0;
      ++nfds;
    }
    if (nfds > 0) {
      const int pr = ::poll(fds, nfds, 200);
      if (pr > 0) {
        if (log_i >= 0 && (fds[log_i].revents & (POLLIN | POLLHUP | POLLERR)) != 0) {
          drain(log.read_fd, &log_pending, &log_open);
          take_lines(&log_pending, [&](const std::string& line) {
            result.out += line;
            result.out.push_back('\n');
            if (handlers.on_log) {
              handlers.on_log(line);
            }
          });
        }
        if (status_i >= 0 && (fds[status_i].revents & (POLLIN | POLLHUP | POLLERR)) != 0) {
          drain(status.read_fd, &status_pending, &status_open);
          take_lines(&status_pending, [&](const std::string& line) {
            if (handlers.on_status) {
              handlers.on_status(line);
            }
            const double frac = apt_status_fraction(line);
            if (frac >= 0 && handlers.on_progress) {
              handlers.on_progress(frac);
            }
          });
        }
      }
    }
    if (!reaped) {
      const pid_t w = ::waitpid(pid, &wait_status, WNOHANG);
      if (w == pid || (w < 0 && errno == ECHILD)) {
        reaped = true;
      }
    }
  }
  if (!log_pending.empty()) {
    result.out += log_pending;
    if (handlers.on_log) {
      handlers.on_log(log_pending);
    }
  }
  log.close_read();
  status.close_read();
  if (WIFEXITED(wait_status)) {
    result.code = WEXITSTATUS(wait_status);
  } else if (WIFSIGNALED(wait_status)) {
    result.code = 128 + WTERMSIG(wait_status);
  }
  return result;
}

}  // namespace sc
}  // namespace lcos
