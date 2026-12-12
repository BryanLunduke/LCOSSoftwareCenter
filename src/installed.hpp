// SPDX-License-Identifier: GPL-3.0-or-later
//
// Which catalog entries are installed, read from dpkg. Nothing is saved:
// the next refresh asks dpkg again.

#pragma once

#include "catalog.hpp"

#include <map>
#include <set>
#include <string>

namespace lcos {
namespace sc {

class InstalledIndex {
 public:
  void refresh(const Catalog& catalog);
  bool installed(const std::string& id) const { return installed_.count(id) != 0; }
  // Sum of dpkg Installed-Size for an installed app, in KB. Zero when unknown.
  long disk_kb(const App& app) const;
  // Version of the first installed package. Empty when dpkg has none.
  std::string version(const App& app) const;

 private:
  std::set<std::string> installed_;
  std::map<std::string, long> disk_kb_;
  std::map<std::string, std::string> version_;
};

}  // namespace sc
}  // namespace lcos
