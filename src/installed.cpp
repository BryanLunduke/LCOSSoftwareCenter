// SPDX-License-Identifier: GPL-3.0-or-later

#include "installed.hpp"

#include "process.hpp"
#include "safety.hpp"

#include <cstdlib>
#include <sstream>
#include <utility>

namespace lcos {
namespace sc {

void InstalledIndex::refresh(const Catalog& catalog) {
  installed_.clear();
  disk_kb_.clear();
  version_.clear();
  std::vector<std::string> packages;
  for (const auto& app : catalog.apps()) {
    for (const auto& pkg : app.packages) {
      if (valid_package_name(pkg)) {
        packages.push_back(pkg);
      }
    }
  }
  if (packages.empty()) {
    return;
  }
  std::vector<std::string> argv = {
      "dpkg-query", "-W", "-f=${Package}\t${db:Status-Status}\t${Installed-Size}\t${Version}\n"};
  argv.insert(argv.end(), packages.begin(), packages.end());
  const CommandOutput got = capture_command(argv);

  struct Row {
    std::string status;
    long kb = 0;
    std::string version;
  };
  std::map<std::string, Row> rows;
  std::istringstream in(got.out);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    std::stringstream row(line);
    std::string name;
    std::string status;
    std::string size;
    std::string version;
    if (!std::getline(row, name, '\t')) {
      continue;
    }
    std::getline(row, status, '\t');
    std::getline(row, size, '\t');
    std::getline(row, version, '\t');
    if (!valid_package_name(name)) {
      continue;
    }
    Row parsed;
    parsed.status = status;
    parsed.kb = std::strtol(size.c_str(), nullptr, 10);
    parsed.version = version;
    rows[name] = std::move(parsed);
  }

  for (const auto& app : catalog.apps()) {
    if (app.packages.empty()) {
      continue;
    }
    bool all = true;
    long kb = 0;
    std::string version;
    for (const auto& pkg : app.packages) {
      const auto it = rows.find(pkg);
      if (it == rows.end() || it->second.status != "installed") {
        all = false;
        break;
      }
      if (it->second.kb > 0) {
        kb += it->second.kb;
      }
      if (version.empty()) {
        version = it->second.version;
      }
    }
    if (!all) {
      continue;
    }
    installed_.insert(app.id);
    if (kb > 0) {
      disk_kb_[app.id] = kb;
    }
    if (!version.empty()) {
      version_[app.id] = version;
    }
  }
}

long InstalledIndex::disk_kb(const App& app) const {
  const auto it = disk_kb_.find(app.id);
  return it == disk_kb_.end() ? 0 : it->second;
}

std::string InstalledIndex::version(const App& app) const {
  const auto it = version_.find(app.id);
  return it == version_.end() ? std::string() : it->second;
}

}  // namespace sc
}  // namespace lcos
