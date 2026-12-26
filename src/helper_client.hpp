// SPDX-License-Identifier: GPL-3.0-or-later
//
// Starts lcos-software-center-priv through pkexec and reports its
// STEP / PROGRESS / LOG / ERROR lines to the progress dialog.

#pragma once

#include <functional>
#include <memory>
#include <string>

#include <glibmm/main.h>
#include <glibmm/spawn.h>

namespace lcos {
namespace sc {

struct HelperCallbacks {
  std::function<void(int step, int total, const std::string& summary)> on_step;
  std::function<void(double fraction)> on_progress;
  std::function<void(const std::string& line)> on_log;
  std::function<void(int code, const std::string& error)> on_done;
  std::function<void(const std::string& phase)> on_phase;
  std::function<void(double bytes_per_sec, int eta_sec)> on_rate;
};

class HelperClient : public std::enable_shared_from_this<HelperClient> {
 public:
  explicit HelperClient(HelperCallbacks callbacks);
  ~HelperClient();

  // autoremove is used for remove. recover ignores app_id.
  bool start(const std::string& verb, const std::string& app_id, std::string* error,
             bool autoremove = true);
  void cancel();
  bool started_work() const { return started_work_; }
  bool dpkg_phase() const { return dpkg_phase_; }

 private:
  bool on_io(Glib::IOCondition cond);
  void handle_line(const std::string& line);
  void maybe_finish();

  HelperCallbacks cb_;
  int fd_ = -1;
  int cancel_fd_ = -1;
  Glib::Pid pid_ = 0;
  sigc::connection io_conn_;
  sigc::connection child_conn_;
  std::string pending_;
  std::string error_;
  bool eof_ = false;
  bool child_exited_ = false;
  bool finished_ = false;
  bool cancelled_ = false;
  bool started_work_ = false;
  bool dpkg_phase_ = false;
  int exit_code_ = -1;
};

// Strips embedded NUL bytes and replaces invalid UTF-8 sequences so helper
// output is always safe for GTK text buffers and Pango markup.
std::string sanitize_helper_line(const std::string& raw);

// The helper next to this binary when running from a build tree, otherwise
// the installed libexec path.
std::string helper_executable();

}  // namespace sc
}  // namespace lcos
