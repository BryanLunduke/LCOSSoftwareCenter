// SPDX-License-Identifier: GPL-3.0-or-later

#include "aptinfo.hpp"

#include "aptcache.hpp"
#include "process.hpp"
#include "safety.hpp"

#include <cstdlib>
#include <set>
#include <sstream>

namespace lcos {
namespace sc {

Candidate apt_candidate(const std::vector<std::string>& packages) {
  Candidate candidate;
  const std::string key = apt_packages_key(packages);
  if (apt_result_cache().lookup_candidate(key, &candidate)) {
    return candidate;
  }
  std::vector<std::string> argv = {"apt-cache", "show"};
  for (const auto& pkg : packages) {
    if (!valid_package_name(pkg)) {
      return candidate;
    }
    argv.push_back(pkg);
  }
  if (argv.size() == 2) {
    return candidate;
  }
  const CommandOutput got = capture_command(argv);
  if (got.out.empty()) {
    return candidate;
  }

  std::set<std::string> seen;
  std::string package;
  std::string version;
  long installed_kb = 0;
  long download = 0;
  bool in_stanza = false;
  auto finish = [&]() {
    if (!in_stanza) {
      return;
    }
    if (!package.empty() && seen.insert(package).second) {
      if (candidate.version.empty()) {
        candidate.version = version;
      }
      if (installed_kb > 0) {
        candidate.installed_kb += installed_kb;
      }
      if (download > 0) {
        candidate.download_bytes += download;
      }
    }
    in_stanza = false;
    package.clear();
    version.clear();
    installed_kb = 0;
    download = 0;
  };

  std::istringstream in(got.out);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty()) {
      finish();
      continue;
    }
    const auto colon = line.find(':');
    if (colon == std::string::npos) {
      continue;
    }
    const std::string field_name = line.substr(0, colon);
    std::string value = line.substr(colon + 1);
    while (!value.empty() && value[0] == ' ') {
      value.erase(value.begin());
    }
    if (field_name == "Package") {
      if (in_stanza) {
        finish();
      }
      package = value;
      in_stanza = true;
    } else if (field_name == "Version" && version.empty()) {
      version = value;
    } else if (field_name == "Installed-Size") {
      installed_kb = std::strtol(value.c_str(), nullptr, 10);
    } else if (field_name == "Size") {
      download = std::strtol(value.c_str(), nullptr, 10);
    }
  }
  finish();
  candidate.known = !candidate.version.empty();
  apt_result_cache().store_candidate(key, candidate);
  return candidate;
}

namespace {

CommandOutput apt_sim(const std::vector<std::string>& argv) {
  CaptureOptions opt;
  opt.c_locale = true;
  opt.timeout_sec = 90;
  return capture_command(argv, opt);
}

// Sum one field from the first stanza apt-cache prints for each package.
long long sum_field(const std::vector<std::string>& packages, const char* field) {
  if (packages.empty()) {
    return 0;
  }
  std::vector<std::string> argv = {"apt-cache", "show"};
  for (const auto& pkg : packages) {
    if (!valid_package_name(pkg)) {
      return -1;
    }
    argv.push_back(pkg);
  }
  CaptureOptions opt;
  opt.c_locale = true;
  opt.timeout_sec = 60;
  const CommandOutput got = capture_command(argv, opt);
  if (got.out.empty()) {
    return -1;
  }
  std::set<std::string> seen;
  std::string current;
  long long value = 0;
  bool have = false;
  long long total = 0;
  auto take = [&]() {
    if (!current.empty() && seen.insert(current).second && have && value > 0) {
      total += value;
    }
    current.clear();
    value = 0;
    have = false;
  };
  std::istringstream in(got.out);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty()) {
      take();
      continue;
    }
    const auto colon = line.find(':');
    if (colon == std::string::npos) {
      continue;
    }
    const std::string key = line.substr(0, colon);
    std::string text = line.substr(colon + 1);
    while (!text.empty() && text[0] == ' ') {
      text.erase(text.begin());
    }
    if (key == "Package") {
      if (!current.empty()) {
        take();
      }
      current = text;
    } else if (key == field && !have) {
      value = std::strtoll(text.c_str(), nullptr, 10);
      have = true;
    }
  }
  take();
  return total;
}

}  // namespace

TransactionSize simulate_install_size(const std::vector<std::string>& packages) {
  TransactionSize size;
  if (packages.empty()) {
    return size;
  }
  const std::string key = apt_packages_key(packages);
  if (apt_result_cache().lookup_install(key, &size)) {
    return size;
  }
  std::vector<std::string> argv = {"apt-get", "-s", "install", "-y"};
  argv.insert(argv.end(), packages.begin(), packages.end());
  const CommandOutput sim = apt_sim(argv);
  if (!sim.spawn_error.empty() || sim.code != 0) {
    return size;
  }
  const AptSizeSummary summary = parse_apt_size_summary(sim.out);
  const std::vector<std::string> fresh =
      parse_apt_package_list(sim.out, "The following NEW packages will be installed:");
  const std::vector<std::string> upgraded =
      parse_apt_package_list(sim.out, "The following packages will be upgraded:");
  if (summary.have_download) {
    size.download_bytes = summary.download_bytes;
  } else {
    std::vector<std::string> downloads = fresh;
    downloads.insert(downloads.end(), upgraded.begin(), upgraded.end());
    const long long bytes = sum_field(downloads, "Size");
    if (bytes < 0) {
      return size;
    }
    size.download_bytes = bytes;
  }
  if (summary.have_disk) {
    size.disk_bytes = summary.disk_bytes;
    size.disk_freed = summary.disk_freed;
  } else {
    const long long kb = sum_field(fresh, "Installed-Size");
    if (kb < 0) {
      return size;
    }
    size.disk_bytes = kb * 1024LL;
  }
  if (fresh.empty() && !summary.have_download && !summary.have_disk) {
    return size;
  }
  size.known = true;
  apt_result_cache().store_install(key, size);
  return size;
}

std::vector<std::string> simulate_autoremove_extras(const std::vector<std::string>& packages) {
  if (packages.empty()) {
    return {};
  }
  const std::string key = apt_packages_key(packages);
  std::vector<std::string> cached;
  if (apt_result_cache().lookup_autoremove(key, &cached)) {
    return cached;
  }
  std::vector<std::string> plain = {"apt-get", "-s", "remove"};
  plain.insert(plain.end(), packages.begin(), packages.end());
  std::vector<std::string> with = {"apt-get", "-s", "remove", "--autoremove"};
  with.insert(with.end(), packages.begin(), packages.end());
  const CommandOutput a = apt_sim(plain);
  const CommandOutput b = apt_sim(with);
  if (!a.spawn_error.empty() || a.code != 0 || !b.spawn_error.empty() || b.code != 0) {
    return {};
  }
  const std::set<std::string> named(packages.begin(), packages.end());
  std::set<std::string> base;
  for (const auto& pkg : parse_removed_packages(a.out)) {
    base.insert(pkg);
  }
  std::vector<std::string> extra;
  for (const auto& pkg : parse_removed_packages(b.out)) {
    if (base.count(pkg) == 0 && named.count(pkg) == 0) {
      extra.push_back(pkg);
    }
  }
  apt_result_cache().store_autoremove(key, extra);
  return extra;
}

std::string dpkg_audit_text() {
  CaptureOptions opt;
  opt.c_locale = true;
  opt.timeout_sec = 30;
  const CommandOutput got = capture_command({"dpkg", "--audit"}, opt);
  if (!got.spawn_error.empty()) {
    return {};
  }
  std::string text = got.out;
  while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) {
    text.pop_back();
  }
  return text;
}

}  // namespace sc
}  // namespace lcos
