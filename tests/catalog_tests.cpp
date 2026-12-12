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
  check(user_apps >= 170 && user_apps <= 200, "curated app count");
  check(catalog.categories().size() == 9, "nine categories");
  check(catalog.category("terminal") != nullptr &&
            catalog.category("terminal")->name == "Terminal",
        "terminal category");
  const App* htop = catalog.find("htop");
  check(htop != nullptr && htop->category == "terminal" && !is_protected(*htop),
        "htop is a removable terminal program");
  const App* crt = catalog.find("cool-retro-term");
  check(crt != nullptr && crt->category == "system", "cool retro term is a system tool");
  const App* xfterm = catalog.find("xfce4-terminal");
  check(xfterm != nullptr && xfterm->category == "system" && is_protected(*xfterm),
        "xfce terminal stays protected in system tools");
  const App* lterm = catalog.find("lunduke-terminal");
  check(lterm != nullptr && lterm->category == "system" && lterm->source == SourceType::Lcos &&
            !is_protected(*lterm),
        "lunduke terminal is a removable LCOS system tool");
  const App* remmina = catalog.find("remmina");
  check(remmina != nullptr && remmina->packages.size() == 2 &&
            remmina->packages[0] == "remmina" && remmina->packages[1] == "remmina-plugin-vnc",
        "remmina installs the VNC plugin too");
  for (const char* left_out : {"fish", "alacritty", "bat", "ripgrep", "fd-find", "konsole", "kitty",
                               "pinta", "virtualbox", "veracrypt", "chromium", "brave-browser"}) {
    check(catalog.find(left_out) == nullptr, std::string("left out ") + left_out);
  }
  for (const char* emulator : {"xterm", "rxvt-unicode", "lxterminal", "mate-terminal", "sakura",
                               "stterm", "terminator"}) {
    const App* app = catalog.find(emulator);
    check(app != nullptr && app->category == "system", std::string(emulator) + " is a system tool");
  }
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
    check(!is_protected(*origin) && plan_remove(*origin, catalog).allowed, "brave origin is removable");
    check(!plan_has(plan_remove(*origin, catalog), "lcos-sc-drop-vendor"),
          "brave origin leaves the preconfigured keyring");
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
    check(plan_has(plan, "lcos-sc-write-pin"), "ladybird repo is pinned");
    const Repo* repo = catalog.repo("ladybird");
    check(repo != nullptr && repo->origin == "Ladybird" && repo->pin_packages.size() == 1 &&
              repo->pin_packages[0] == "ladybird",
          "ladybird pin names only ladybird");
    check(plan_has(plan_remove(*ladybird, catalog), "lcos-sc-drop-vendor"),
          "removing ladybird drops its apt source");
  }
  const App* steam_rm = catalog.find("steam");
  if (steam_rm != nullptr) {
    check(plan_has(plan_remove(*steam_rm, catalog), "lcos-sc-drop-vendor"),
          "removing steam drops Valve's apt source");
    check(!steam_rm->first_run.empty(), "steam has a first-run note");
    check(!steam_rm->adds_key.empty(), "steam names its keyring");
  }
  for (const auto& app : catalog.apps()) {
    const Plan plan = plan_install(app, catalog);
    check(!plan_has(plan, "--add-architecture"), app.id + " does not enable a foreign architecture");
    check(!plan_has(plan, "purge"), app.id + " install never purges");
    if (!is_protected(app)) {
      check(!plan_has(plan_remove(app, catalog), "purge"), app.id + " remove never purges");
    }
  }
  const App* thunar = catalog.find("thunar");
  check(thunar != nullptr && is_protected(*thunar), "thunar protected");
  if (thunar != nullptr) {
    check(!plan_remove(*thunar, catalog).allowed, "removing thunar refused");
  }
  const App* gimp = catalog.find("gimp");
  check(gimp != nullptr && plan_remove(*gimp, catalog).allowed, "gimp removable");
  check(format_size_kb(20091) == "20 MB", "size formatting");

  if (failures == 0) {
    std::printf("catalog tests: ok (%d user apps)\n", user_apps);
  }
  return failures == 0 ? 0 : 1;
}
