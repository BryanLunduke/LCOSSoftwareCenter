// SPDX-License-Identifier: GPL-3.0-or-later

#include "aptrate.hpp"

#include "safety.hpp"

#include <cctype>
#include <cmath>
#include <limits>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace lcos {
namespace sc {
namespace {

std::string lower_copy(std::string text) {
  for (char& c : text) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return text;
}

bool parse_number(const std::string& text, size_t* i, double* out) {
  while (*i < text.size() && (text[*i] == ' ' || text[*i] == ',')) {
    ++*i;
  }
  const size_t start = *i;
  bool digit = false;
  bool dot = false;
  while (*i < text.size()) {
    const char c = text[*i];
    if (c >= '0' && c <= '9') {
      digit = true;
      ++*i;
      continue;
    }
    if (c == ',' && digit) {
      ++*i;
      continue;
    }
    if (c == '.' && !dot) {
      dot = true;
      ++*i;
      continue;
    }
    break;
  }
  if (!digit) {
    return false;
  }
  std::string raw;
  for (size_t k = start; k < *i; ++k) {
    if (text[k] != ',') {
      raw.push_back(text[k]);
    }
  }
  return parse_c_double(raw, out);
}

double unit_scale(const std::string& unit) {
  if (unit == "b" || unit == "bytes") {
    return 1;
  }
  if (unit == "kb" || unit == "kib") {
    return 1000;
  }
  if (unit == "mb" || unit == "mib") {
    return 1000.0 * 1000.0;
  }
  if (unit == "gb" || unit == "gib") {
    return 1000.0 * 1000.0 * 1000.0;
  }
  return 0;
}

}  // namespace

AptRate parse_apt_rate(const std::string& text) {
  AptRate rate;
  if (text.empty()) {
    return rate;
  }

  // Helper RATE payload: "123456 18" or "123456 -1".
  {
    size_t i = 0;
    double speed = 0;
    double eta = 0;
    if (parse_number(text, &i, &speed)) {
      while (i < text.size() && text[i] == ' ') {
        ++i;
      }
      const size_t eta_at = i;
      bool neg = false;
      if (i < text.size() && text[i] == '-') {
        neg = true;
        ++i;
      }
      if (parse_number(text, &i, &eta) && i == text.size() && eta_at < text.size()) {
        rate.have_speed = speed > 0;
        rate.bytes_per_sec = speed;
        if (!neg) {
          rate.have_eta = true;
          constexpr double kMaxEta = static_cast<double>(std::numeric_limits<int>::max());
          if (!std::isfinite(eta) || eta <= 0.0) {
            rate.eta_sec = 0;
          } else if (eta >= kMaxEta) {
            rate.eta_sec = std::numeric_limits<int>::max();
          } else {
            rate.eta_sec = static_cast<int>(eta);
          }
        }
        return rate;
      }
    }
  }

  const std::string lower = lower_copy(text);
  for (size_t i = 0; i < lower.size(); ++i) {
    if (!(lower[i] >= '0' && lower[i] <= '9')) {
      continue;
    }
    size_t at = i;
    double value = 0;
    if (!parse_number(lower, &at, &value)) {
      continue;
    }
    while (at < lower.size() && lower[at] == ' ') {
      ++at;
    }
    size_t unit_end = at;
    while (unit_end < lower.size() && std::isalpha(static_cast<unsigned char>(lower[unit_end]))) {
      ++unit_end;
    }
    const std::string unit = lower.substr(at, unit_end - at);
    if (unit_end + 1 < lower.size() && lower[unit_end] == '/' && lower[unit_end + 1] == 's') {
      const double scale = unit_scale(unit);
      if (scale > 0 && value > 0) {
        rate.have_speed = true;
        rate.bytes_per_sec = value * scale;
      }
      i = unit_end + 1;
      continue;
    }
    i = at > i ? at - 1 : i;
  }

  long long eta = 0;
  bool have_eta = false;
  constexpr long long kMaxInt = std::numeric_limits<int>::max();
  auto add_eta = [&](double v, long long mult) {
    if (!std::isfinite(v) || v <= 0.0) {
      return;
    }
    const double max_v = static_cast<double>(kMaxInt / mult);
    if (v >= max_v) {
      eta = kMaxInt;
      return;
    }
    const long long add = static_cast<long long>(v) * mult;
    eta = (eta >= kMaxInt - add) ? kMaxInt : (eta + add);
  };
  for (size_t i = 0; i < lower.size(); ++i) {
    if (!(lower[i] >= '0' && lower[i] <= '9')) {
      continue;
    }
    size_t at = i;
    double value = 0;
    if (!parse_number(lower, &at, &value)) {
      continue;
    }
    while (at < lower.size() && lower[at] == ' ') {
      ++at;
    }
    if (lower.compare(at, 3, "min") == 0) {
      add_eta(value, 60);
      have_eta = true;
      i = at + 2;
      continue;
    }
    if (at < lower.size() && lower[at] == 'h' &&
        (at + 1 == lower.size() || !std::isalpha(static_cast<unsigned char>(lower[at + 1])))) {
      add_eta(value, 3600);
      have_eta = true;
      i = at;
      continue;
    }
    if (at < lower.size() && lower[at] == 's' &&
        (at + 1 == lower.size() || !std::isalpha(static_cast<unsigned char>(lower[at + 1])))) {
      // Skip the "s" of "/s" in a speed.
      if (at >= 1 && lower[at - 1] == '/') {
        i = at;
        continue;
      }
      add_eta(value, 1);
      have_eta = true;
      i = at;
    } else {
      i = at > i ? at - 1 : i;
    }
  }
  if (have_eta) {
    rate.have_eta = true;
    rate.eta_sec = static_cast<int>(eta);
  }
  return rate;
}

std::string format_apt_rate(const AptRate& rate) {
  std::string out;
  if (rate.have_speed && rate.bytes_per_sec > 0) {
    char buf[64];
    if (rate.bytes_per_sec < 1000) {
      std::snprintf(buf, sizeof buf, "%.0f B/s", rate.bytes_per_sec);
    } else if (rate.bytes_per_sec < 1000 * 1000) {
      std::snprintf(buf, sizeof buf, "%.0f kB/s", rate.bytes_per_sec / 1000.0);
    } else {
      std::snprintf(buf, sizeof buf, "%.1f MB/s", rate.bytes_per_sec / (1000.0 * 1000.0));
    }
    out = buf;
  }
  if (rate.have_eta && rate.eta_sec >= 0) {
    char buf[64];
    if (rate.eta_sec < 60) {
      std::snprintf(buf, sizeof buf, "%ds left", rate.eta_sec);
    } else if (rate.eta_sec < 3600) {
      std::snprintf(buf, sizeof buf, "%dmin %ds left", rate.eta_sec / 60, rate.eta_sec % 60);
    } else {
      std::snprintf(buf, sizeof buf, "%dh %dmin left", rate.eta_sec / 3600, (rate.eta_sec % 3600) / 60);
    }
    if (!out.empty()) {
      out += "  ·  ";
    }
    out += buf;
  }
  return out;
}

std::string format_progress_caption(double fraction, const AptRate& rate) {
  if (fraction < 0) {
    fraction = 0;
  }
  if (fraction > 1) {
    fraction = 1;
  }
  std::string text = std::to_string(static_cast<int>(fraction * 100)) + "%";
  const std::string extra = format_apt_rate(rate);
  if (!extra.empty()) {
    text += "  ·  " + extra;
  }
  return text;
}

}  // namespace sc
}  // namespace lcos
