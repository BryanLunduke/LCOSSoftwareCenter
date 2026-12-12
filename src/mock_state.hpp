// SPDX-License-Identifier: GPL-3.0-or-later
//
// MOCKUP ONLY: which catalog entries count as installed. The real backend
// asks dpkg (dpkg-query -W) instead. Saved to
// ~/.config/lcos-software-center/mock-state.ini so a demo survives restarts.

#pragma once

#include "catalog.hpp"

#include <set>
#include <string>

namespace lcos {
namespace sc {

class MockState {
 public:
  void reset(const Catalog& catalog);
  bool load(const std::string& path, const Catalog& catalog);
  bool save(const std::string& path) const;
  bool installed(const std::string& id) const { return installed_.count(id) != 0; }
  void set_installed(const std::string& id, bool on);
  size_t count() const { return installed_.size(); }

 private:
  std::set<std::string> installed_;
};

std::string default_state_path();

}  // namespace sc
}  // namespace lcos
