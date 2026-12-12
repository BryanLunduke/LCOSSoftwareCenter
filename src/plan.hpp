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

// What the helper runs. The argv is the command shown in the log; the helper
// does not infer the operation by scanning those words.
enum class StepKind {
  Note,
  AptUpdate,
  AptInstall,
  AptInstallDeb,
  AptRemoveCheck,
  AptRemove,
  AptAutoremove,
  AptConfigure,
  Fetch,
  WriteSources,
  WritePin,
  DropVendor,
};

struct Step {
  StepKind kind = StepKind::Note;
  std::string summary;             // shown to the user
  std::vector<std::string> argv;   // logged by the helper; not a shell command
};

struct Plan {
  bool allowed = true;
  std::string refusal;             // why, when !allowed
  std::vector<Step> steps;
};

Plan plan_install(const App& app, const Catalog& catalog);
// autoremove adds the cleanup step. The window turns it off when the user declines.
Plan plan_remove(const App& app, const Catalog& catalog, bool autoremove = true);
std::string shell_quote_argv(const std::vector<std::string>& argv);

}  // namespace sc
}  // namespace lcos
