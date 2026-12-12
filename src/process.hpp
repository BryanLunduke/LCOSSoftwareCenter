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

struct StreamOptions {
  bool apt_status_fd = false;
  int timeout_sec = 2700;
};

struct StreamHandlers {
  std::function<void(const std::string& line)> on_log;
  std::function<void(double fraction)> on_progress;
};

CommandOutput capture_command(const std::vector<std::string>& argv);
CommandOutput stream_command(const std::vector<std::string>& argv, const StreamOptions& options,
                             const StreamHandlers& handlers);

}  // namespace sc
}  // namespace lcos
