// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog.hpp"
#include "plan.hpp"

#include <cstdio>
#include <set>
#include <string>

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
  }
}

bool plan_has(const lcos::sc::Plan& plan, const std::string& word) {
  for (const auto& step : plan.steps) {
    if (lcos::sc::shell_quote_argv(step.argv).find(word) != std::string::npos) {
      return true;
    }
  }
  return false;
}

}  // namespace

int main() {
  using namespace lcos::sc;
  Catalog catalog;
  std::string error;
  const std::string path = std::string(LCOS_SC_SOURCE_DATADIR) + "/catalog.ini";
  check(catalog.load(path, &error), "catalog loads: " + error);

  int user_apps = 0;
  std::set<std::string> ids;
  for (const auto& app : catalog.apps()) {
    check(ids.insert(app.id).second, "unique id " + app.id);
    check(catalog.category(app.category) != nullptr, app.id + " has a known category");
    check(!app.summary.empty() && !app.description.empty(), app.id + " has text");
    check(!app.icons.empty(), app.id + " has an icon list");
    if (app.source == SourceType::VendorRepo) {
      const Repo* repo = catalog.repo(app.repo_id);
      check(repo != nullptr, app.id + " names a repo");
      if (repo != nullptr) {
        check(repo->key_url.rfind("https://", 0) == 0, repo->id + " key over https");
        check(repo->signed_by.rfind("/usr/share/keyrings/", 0) == 0 ||
                  repo->signed_by.rfind("/etc/apt/keyrings/", 0) == 0,
              repo->id + " uses a signed-by keyring");
      }
    }
    if (app.source == SourceType::VendorDeb) {
      check(app.deb_url.rfind("https://", 0) == 0, app.id + " .deb over https");
    }
    if (!is_protected(app)) {
      ++user_apps;
    }
  }
  check(user_apps >= 30 && user_apps <= 60, "30-60 curated apps");
  for (const char* must : {"steam", "brave-origin", "ladybird", "libreoffice"}) {
    check(catalog.find(must) != nullptr, std::string("catalog has ") + must);
  }
  check(catalog.find("brave-browser") == nullptr, "full brave-browser is not offered");
  for (const auto& id : catalog.picks()) {
    check(catalog.find(id) != nullptr, "pick exists: " + id);
  }
  for (const auto& id : catalog.featured()) {
    check(catalog.find(id) != nullptr, "featured exists: " + id);
  }

  const App* steam = catalog.find("steam");
  if (steam != nullptr) {
    const Plan plan = plan_install(*steam, catalog);
    check(!plan_has(plan, "--add-architecture"), "steam follows the FAQ (no manual i386 step)");
    check(plan_has(plan, "steam_latest.deb"), "steam fetches Valve's .deb");
    check(plan_has(plan, "apt-get install -y /var/cache"), "steam installs the .deb via apt");
  }
  const App* origin = catalog.find("brave-origin");
  if (origin != nullptr) {
    check(!is_protected(*origin) && plan_remove(*origin).allowed, "brave origin is removable");
    check(plan_has(plan_install(*origin, catalog), "brave-origin"), "origin via apt");
    check(!plan_has(plan_install(*origin, catalog), "lcos-sc-fetch"),
          "origin uses the preconfigured Brave repo");
  }
  const App* ladybird = catalog.find("ladybird");
  if (ladybird != nullptr) {
    check(ladybird->experimental, "ladybird flagged alpha");
    const Plan plan = plan_install(*ladybird, catalog);
    check(plan_has(plan, "ladybird.asc"), "ladybird adds key");
    check(plan_has(plan, "/usr/share/keyrings/"), "ladybird key goes in /usr/share/keyrings");
    bool noble = false;
    for (const auto& step : plan.steps) {
      if (step.summary.find("noble") != std::string::npos) {
        noble = true;
      }
    }
    check(noble, "ladybird uses the Ubuntu noble suite");
  }
  for (const auto& app : catalog.apps()) {
    const Plan plan = plan_install(app, catalog);
    check(!plan_has(plan, "--add-architecture"), app.id + " does not enable a foreign architecture");
    check(!plan_has(plan, "purge"), app.id + " install never purges");
    if (!is_protected(app)) {
      check(!plan_has(plan_remove(app), "purge"), app.id + " remove never purges");
    }
  }
  const App* thunar = catalog.find("thunar");
  check(thunar != nullptr && is_protected(*thunar), "thunar protected");
  if (thunar != nullptr) {
    check(!plan_remove(*thunar).allowed, "removing thunar refused");
  }
  const App* gimp = catalog.find("gimp");
  check(gimp != nullptr && plan_remove(*gimp).allowed, "gimp removable");
  check(format_size_kb(20091) == "20 MB", "size formatting");

  if (failures == 0) {
    std::printf("catalog tests: ok (%d user apps)\n", user_apps);
  }
  return failures == 0 ? 0 : 1;
}
