// SPDX-License-Identifier: GPL-3.0-or-later

#include "aptinfo.hpp"

#include "process.hpp"
#include "safety.hpp"

#include <cstdlib>
#include <set>
#include <sstream>

namespace lcos {
namespace sc {

Candidate apt_candidate(const std::vector<std::string>& packages) {
  Candidate candidate;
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
    const std::string key = line.substr(0, colon);
    std::string value = line.substr(colon + 1);
    while (!value.empty() && value[0] == ' ') {
      value.erase(value.begin());
    }
    if (key == "Package") {
      if (in_stanza) {
        finish();
      }
      package = value;
      in_stanza = true;
    } else if (key == "Version" && version.empty()) {
      version = value;
    } else if (key == "Installed-Size") {
      installed_kb = std::strtol(value.c_str(), nullptr, 10);
    } else if (key == "Size") {
      download = std::strtol(value.c_str(), nullptr, 10);
    }
  }
  finish();
  candidate.known = !candidate.version.empty();
  return candidate;
}

}  // namespace sc
}  // namespace lcos
