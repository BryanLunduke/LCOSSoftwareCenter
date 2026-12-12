// SPDX-License-Identifier: GPL-3.0-or-later
//
// A transaction plan: the human-readable steps the confirmation dialog shows
// and the exact commands lcos-software-center-priv runs as root. The GUI
// never runs these itself; it only passes "install <id>" or "remove <id>"
// to the helper, which rebuilds the plan from the system catalog.

#pragma once

#include "catalog.hpp"

#include <string>
#include <vector>

namespace lcos {
namespace sc {

struct Step {
  std::string summary;             // shown to the user
  std::vector<std::string> argv;   // run by the helper (empty: internal step)
};

struct Plan {
  bool allowed = true;
  std::string refusal;             // why, when !allowed
  std::vector<Step> steps;
};

Plan plan_install(const App& app, const Catalog& catalog);
Plan plan_remove(const App& app);
std::string shell_quote_argv(const std::vector<std::string>& argv);

}  // namespace sc
}  // namespace lcos
