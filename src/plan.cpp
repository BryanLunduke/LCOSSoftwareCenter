// SPDX-License-Identifier: GPL-3.0-or-later

#include "plan.hpp"

namespace lcos {
namespace sc {

Plan plan_install(const App& app, const Catalog& catalog) {
  Plan plan;
  const std::vector<std::string> apt_base = {"apt-get", "install", "-y"};
  switch (app.source) {
    case SourceType::Devuan:
    case SourceType::Lcos: {
      plan.steps.push_back({"Refresh the package lists", {"apt-get", "update"}});
      auto argv = apt_base;
      argv.insert(argv.end(), app.packages.begin(), app.packages.end());
      plan.steps.push_back({"Install " + join(app.packages, ", ") + " from the " +
                                (app.source == SourceType::Lcos ? "LCOS" : "Devuan") + " archive",
                            argv});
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
        plan.steps.push_back({"Download the signing key from " + host_of(repo->key_url),
                              {"lcos-sc-fetch", repo->key_url, repo->signed_by}});
        plan.steps.push_back({"Add " + repo->name + " (" + repo->suites + ", signed-by " +
                                  repo->signed_by + ")",
                              {"lcos-sc-write-sources", repo->id, repo->sources_path}});
      } else {
        plan.steps.push_back({"Use the " + repo->name + " already set up on LCOS", {}});
      }
      plan.steps.push_back({"Refresh the package lists", {"apt-get", "update"}});
      auto argv = apt_base;
      argv.insert(argv.end(), app.packages.begin(), app.packages.end());
      plan.steps.push_back({"Install " + join(app.packages, ", ") + " with apt", argv});
      break;
    }
    case SourceType::VendorDeb: {
      if (!app.foreign_arch.empty()) {
        plan.steps.push_back({"Turn on " + app.foreign_arch + " (32-bit) packages",
                              {"dpkg", "--add-architecture", app.foreign_arch}});
      }
      plan.steps.push_back({"Refresh the package lists", {"apt-get", "update"}});
      plan.steps.push_back({"Download the latest package from " + host_of(app.deb_url),
                            {"lcos-sc-fetch", app.deb_url, "/var/cache/lcos-software-center/" +
                                                               app.id + ".deb"}});
      plan.steps.push_back({"Install it with apt (dependencies resolved automatically)",
                            {"apt-get", "install", "-y",
                             "/var/cache/lcos-software-center/" + app.id + ".deb"}});
      if (!app.adds_repo.empty()) {
        plan.steps.push_back({"Future updates come from the vendor's repository (" +
                                  app.adds_repo + ")",
                              {}});
      }
      break;
    }
  }
  return plan;
}

Plan plan_remove(const App& app) {
  Plan plan;
  if (is_protected(app)) {
    plan.allowed = false;
    plan.refusal = app.name + " is part of LCOS and cannot be removed here.";
    return plan;
  }
  std::vector<std::string> argv = {"apt-get", "remove", "-y"};
  argv.insert(argv.end(), app.packages.begin(), app.packages.end());
  plan.steps.push_back({"Check that nothing protected would be removed",
                        {"apt-get", "-s", "remove"}});
  plan.steps.push_back({"Remove " + join(app.packages, ", ") + " (your files and settings stay)",
                        argv});
  plan.steps.push_back({"Clean up packages nothing needs any more", {"apt-get", "autoremove", "-y"}});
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
