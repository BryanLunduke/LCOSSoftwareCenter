// SPDX-License-Identifier: GPL-3.0-or-later
//
// lcos-software-center-priv: the only part that would run as root, through
// pkexec (action org.lunduke.lcos-software-center.manage).
//
//   pkexec /usr/libexec/lcos-software-center-priv install <app-id>
//   pkexec /usr/libexec/lcos-software-center-priv remove  <app-id>
//
// It takes a catalog id, never a package name, URL or path: everything it
// acts on comes from the system catalog under /usr/share. That keeps the
// policy narrow (no "install anything" primitive for a compromised session).
//
// MOCKUP BUILD: it prints the plan and exits. Real transactions are not
// compiled in.

#include "catalog.hpp"
#include "plan.hpp"

#include <glib.h>

#include <cstdio>
#include <cstring>
#include <string>

int main(int argc, char* argv[]) {
  if (argc != 3 || (std::strcmp(argv[1], "install") != 0 && std::strcmp(argv[1], "remove") != 0)) {
    std::fprintf(stderr, "usage: %s install|remove <app-id>\n", argv[0]);
    return 2;
  }
  // Never trust the caller's environment for the catalog location.
  std::string path = std::string(LCOS_SC_DATADIR) + "/catalog.ini";
  if (!g_file_test(path.c_str(), G_FILE_TEST_EXISTS)) {
    path = std::string(LCOS_SC_SOURCE_DATADIR) + "/catalog.ini";  // uninstalled build tree
  }
  lcos::sc::Catalog catalog;
  std::string error;
  if (!catalog.load(path, &error)) {
    std::fprintf(stderr, "catalog: %s\n", error.c_str());
    return 3;
  }
  const lcos::sc::App* app = catalog.find(argv[2]);
  if (app == nullptr) {
    std::fprintf(stderr, "unknown app id: %s\n", argv[2]);
    return 4;
  }
  const bool install = std::strcmp(argv[1], "install") == 0;
  const lcos::sc::Plan plan =
      install ? lcos::sc::plan_install(*app, catalog) : lcos::sc::plan_remove(*app);
  if (!plan.allowed) {
    std::fprintf(stderr, "refused: %s\n", plan.refusal.c_str());
    return 5;
  }
  std::printf("[mockup] would %s %s:\n", argv[1], app->name.c_str());
  for (const auto& step : plan.steps) {
    std::printf("  - %s\n", step.summary.c_str());
    if (!step.argv.empty()) {
      std::printf("      # %s\n", lcos::sc::shell_quote_argv(step.argv).c_str());
    }
  }
  return 0;
}
