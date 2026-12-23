// SPDX-License-Identifier: GPL-3.0-or-later

#include "plan.hpp"

#include "safety.hpp"

namespace lcos {
namespace sc {

namespace {

Step make_step(StepKind kind, const std::string& summary, std::vector<std::string> argv) {
  Step step;
  step.kind = kind;
  step.summary = summary;
  step.argv = std::move(argv);
  return step;
}

void push_update(Plan* plan) {
  plan->steps.push_back(make_step(StepKind::AptUpdate,
                                  "Refresh the package lists if they are more than an hour old",
                                  {"apt-get", "update"}));
}

void push_pin(Plan* plan, const Repo& repo) {
  if (repo.pin_packages.empty()) {
    return;
  }
  plan->steps.push_back(make_step(
      StepKind::WritePin,
      "Limit the " + repo.name + " so it cannot replace Devuan packages",
      {"lcos-sc-write-pin", repo.id}));
}

}  // namespace

Plan plan_install(const App& app, const Catalog& catalog) {
  Plan plan;
  if (is_protected(app)) {
    plan.allowed = false;
    plan.refusal = app.name + " is part of LCOS and cannot be installed here.";
    return plan;
  }
  const std::vector<std::string> apt_base = {"apt-get", "install", "-y"};
  switch (app.source) {
    case SourceType::Devuan:
    case SourceType::Lcos: {
      push_update(&plan);
      auto argv = apt_base;
      argv.insert(argv.end(), app.packages.begin(), app.packages.end());
      plan.steps.push_back(make_step(
          StepKind::AptInstall,
          "Install " + join(app.packages, ", ") + " from the " +
              (app.source == SourceType::Lcos ? "LCOS" : "Devuan") + " archive",
          argv));
      break;
    }
    case SourceType::VendorRepo: {
      const Repo* repo = catalog.repo(app.repo_id);
      if (repo == nullptr) {
        plan.allowed = false;
        plan.refusal = "The catalog names an unknown repository.";
        return plan;
      }
      if (!repo->preconfigured) {
        plan.steps.push_back(make_step(StepKind::Fetch,
                                       "Download the signing key from " + host_of(repo->key_url),
                                       {"lcos-sc-fetch", repo->key_url, repo->signed_by}));
        plan.steps.push_back(make_step(StepKind::WriteSources,
                                       "Add " + repo->name + " (" + repo->suites + ", signed-by " +
                                           repo->signed_by + ")",
                                       {"lcos-sc-write-sources", repo->id, repo->sources_path}));
      } else {
        plan.steps.push_back(
            make_step(StepKind::Note, "Use the " + repo->name + " already set up on LCOS", {}));
      }
      push_pin(&plan, *repo);
      push_update(&plan);
      auto argv = apt_base;
      argv.insert(argv.end(), app.packages.begin(), app.packages.end());
      plan.steps.push_back(
          make_step(StepKind::AptInstall, "Install " + join(app.packages, ", ") + " with apt", argv));
      break;
    }
    case SourceType::VendorDeb: {
      // Steam's .deb asks for i386 libraries on first launch. Do not enable
      // a foreign architecture here, even if the catalog mentions one.
      // apt still installs Recommends. The .deb is checked against Valve's
      // signed package index before it is installed.
      push_update(&plan);
      plan.steps.push_back(make_step(StepKind::Fetch,
                                     "Download the latest package from " + host_of(app.deb_url) +
                                         " and check Valve's signature",
                                     {"lcos-sc-fetch", app.deb_url, cache_deb_path(app.id)}));
      plan.steps.push_back(make_step(StepKind::AptInstallDeb,
                                     "Install it with apt (dependencies resolved automatically)",
                                     {"apt-get", "install", "-y", cache_deb_path(app.id)}));
      if (!app.adds_repo.empty()) {
        plan.steps.push_back(make_step(StepKind::Note,
                                       "Future updates come from the vendor's repository (" +
                                           app.adds_repo + ")",
                                       {}));
      }
      break;
    }
  }
  return plan;
}

Plan plan_remove(const App& app, const Catalog& catalog, bool autoremove) {
  Plan plan;
  if (is_protected(app)) {
    plan.allowed = false;
    plan.refusal = app.name + " is part of LCOS and cannot be removed here.";
    return plan;
  }
  std::vector<std::string> argv = {"apt-get", "remove", "-y"};
  argv.insert(argv.end(), app.packages.begin(), app.packages.end());
  std::vector<std::string> simulate = {"apt-get", "-s", "remove"};
  simulate.insert(simulate.end(), app.packages.begin(), app.packages.end());
  plan.steps.push_back(
      make_step(StepKind::AptRemoveCheck, "Check that nothing protected would be removed", simulate));
  plan.steps.push_back(make_step(StepKind::AptRemove,
                                 "Remove " + join(app.packages, ", ") + " (your files and settings stay)",
                                 argv));
  if (autoremove) {
    plan.steps.push_back(make_step(StepKind::AptAutoremove, "Clean up packages nothing needs any more",
                                   {"apt-get", "autoremove", "-y"}));
  }
  if (app.source == SourceType::VendorRepo) {
    const Repo* repo = catalog.repo(app.repo_id);
    if (repo != nullptr && !repo->preconfigured) {
      plan.steps.push_back(make_step(StepKind::DropVendor,
                                     "Remove the " + repo->name + " source and signing key",
                                     {"lcos-sc-drop-vendor", repo->id}));
    } else if (repo != nullptr && repo->preconfigured) {
      const std::string why =
          repo->id == "brave"
              ? "The Brave apt repository stays, because brave-keyring is part of LCOS"
              : "The " + repo->name + " stays, because it ships with LCOS";
      plan.steps.push_back(make_step(StepKind::Note, why, {}));
    }
  } else if (app.source == SourceType::VendorDeb && !app.adds_repo.empty()) {
    plan.steps.push_back(make_step(StepKind::DropVendor,
                                   "Remove the vendor apt source added by " + app.name,
                                   {"lcos-sc-drop-vendor", app.id}));
  }
  return plan;
}

std::string shell_quote_argv(const std::vector<std::string>& argv) {
  std::string out;
  for (const auto& arg : argv) {
    if (!out.empty()) {
      out += ' ';
    }
    const bool plain = arg.find_first_of(" \t'\"$\\") == std::string::npos && !arg.empty();
    out += plain ? arg : "'" + arg + "'";
  }
  return out;
}

}  // namespace sc
}  // namespace lcos
