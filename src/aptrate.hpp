// SPDX-License-Identifier: GPL-3.0-or-later
//
// Download speed and remaining time from apt status or log lines.

#pragma once

#include <string>

namespace lcos {
namespace sc {

struct AptRate {
  bool have_speed = false;
  double bytes_per_sec = 0;
  bool have_eta = false;
  int eta_sec = 0;
};

// Reads "1,234 kB/s", "1.2 MB/s", "5s", "1min 2s" and similar fragments
// from an apt status message or a log line. Also accepts a helper RATE
// payload: "<bytes_per_sec> <eta_sec>".
AptRate parse_apt_rate(const std::string& text);

// "1.2 MB/s · 18s left". Empty when neither field is known.
std::string format_apt_rate(const AptRate& rate);

// Progress bar caption: "62%" or "62%  ·  1.2 MB/s  ·  18s left".
std::string format_progress_caption(double fraction, const AptRate& rate);

}  // namespace sc
}  // namespace lcos
