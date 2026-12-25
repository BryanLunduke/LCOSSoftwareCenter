// SPDX-License-Identifier: GPL-3.0-or-later
//
// Run a command without a shell. capture_command keeps stdout and stderr
// apart. stream_command merges them into a log and, when asked, reads
// apt's status protocol on file descriptor 3.

#pragma once

#include <functional>
#include <string>
#include <vector>

namespace lcos {
namespace sc {

struct CommandOutput {
  int code = -1;
  std::string out;
  std::string err;
  std::string spawn_error;
};

struct CaptureOptions {
  int timeout_sec = 0;
  bool c_locale = false;
  // When this returns true the child is stopped and spawn_error is "Cancelled."
  std::function<bool()> should_stop;
};

struct StreamOptions {
  bool apt_status_fd = false;
  int timeout_sec = 2700;
  // When this returns true the child is stopped and spawn_error is "Cancelled."
  std::function<bool()> should_stop;
};

struct StreamHandlers {
  std::function<void(const std::string& line)> on_log;
  std::function<void(double fraction)> on_progress;
  std::function<void(const std::string& status_line)> on_status;
};

CommandOutput capture_command(const std::vector<std::string>& argv, CaptureOptions options = {});
CommandOutput stream_command(const std::vector<std::string>& argv, const StreamOptions& options,
                             const StreamHandlers& handlers);

// True when fd is a pipe/FIFO whose write end has been closed (POLLHUP/POLLERR).
// Returns false for /dev/null, regular files, terminals, or an open pipe.
bool stdin_pipe_closed(int fd);

}  // namespace sc
}  // namespace lcos
