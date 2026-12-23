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
  check(user_apps >= 170 && user_apps <= 210, "curated app count");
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
  bool saw_thunar = false;
  for (const App* app : catalog.in_category("system")) {
    if (app->id == "thunar") {
      saw_thunar = true;
    }
  }
  check(saw_thunar, "protected thunar stays in system tools");
  bool search_thunar = false;
  for (const App* app : catalog.search("thunar")) {
    if (app->id == "thunar") {
      search_thunar = true;
    }
  }
  check(search_thunar, "search finds protected thunar");
  check(!plan_remove(*catalog.find("thunar"), catalog).allowed, "thunar still cannot be removed");
  const App* lterm = catalog.find("lunduke-terminal");
  check(lterm != nullptr && lterm->category == "system" && lterm->source == SourceType::Lcos &&
            !is_protected(*lterm),
        "lunduke terminal is a removable LCOS system tool");
  const App* remmina = catalog.find("remmina");
  check(remmina != nullptr && remmina->packages.size() == 2 &&
            remmina->packages[0] == "remmina" && remmina->packages[1] == "remmina-plugin-vnc",
        "remmina installs the VNC plugin too");
  for (const char* left_out : {"fish", "alacritty", "bat", "ripgrep", "fd-find", "konsole", "kitty",
                               "pinta", "virtualbox", "veracrypt", "chromium", "brave-browser",
                               "winehq", "tailscale", "mullvad-vpn", "proton-vpn", "protonvpn"}) {
    check(catalog.find(left_out) == nullptr, std::string("left out ") + left_out);
  }
  for (const char* emulator : {"xterm", "rxvt-unicode", "lxterminal", "mate-terminal", "sakura",
                               "stterm", "terminator"}) {
    const App* app = catalog.find(emulator);
    check(app != nullptr && app->category == "system", std::string(emulator) + " is a system tool");
  }
  for (const char* must : {"steam", "brave-origin", "ladybird", "libreoffice", "google-chrome",
                           "grok-bot", "cursor", "spotify", "vscode", "signal", "1password",
                           "vivaldi", "microsoft-edge", "opera", "sublime-text", "slack",
                           "claude-desktop", "dropbox", "docker", "plex", "nordvpn"}) {
    check(catalog.find(must) != nullptr, std::string("catalog has ") + must);
  }
  const char* vendor_ids[] = {"google-chrome", "grok-bot",     "cursor", "spotify", "vscode",
                              "signal",        "1password",    "vivaldi", "microsoft-edge",
                              "opera",         "sublime-text", "slack",  "claude-desktop",
                              "dropbox",       "docker",       "plex",   "nordvpn"};
  for (const char* id : vendor_ids) {
    const App* app = catalog.find(id);
    check(app != nullptr && app->source == SourceType::VendorRepo, std::string(id) + " is vendor-repo");
    if (app == nullptr) {
      continue;
    }
    const Repo* repo = catalog.repo(app->repo_id);
    check(repo != nullptr, std::string(id) + " names a repo");
    if (repo == nullptr) {
      continue;
    }
    check(repo->architectures == "amd64", repo->id + " is amd64");
    check(repo->signed_by.rfind("/usr/share/keyrings/", 0) == 0, repo->id + " keyring path");
    check(!repo->preconfigured, repo->id + " is added on install");
    check(repo->key_url.rfind("https://", 0) == 0, repo->id + " key over https");
    const Plan plan = plan_install(*app, catalog);
    check(plan_has(plan, "lcos-sc-fetch"), std::string(id) + " downloads its signing key");
    check(plan_has(plan, repo->signed_by), std::string(id) + " stores the key under /usr/share/keyrings");
    check(plan_has(plan_remove(*app, catalog), "lcos-sc-drop-vendor"),
          std::string(id) + " drops its apt source on remove");
  }
  const Repo* spotify_repo = catalog.repo("spotify");
  check(spotify_repo != nullptr &&
            spotify_repo->key_url == "https://download.spotify.com/debian/pubkey_5384CE82BA52C83A.gpg",
        "spotify uses the current signing key");
  const Repo* plex_repo = catalog.repo("plex");
  check(plex_repo != nullptr && plex_repo->uris == "https://repo.plex.tv/deb" &&
            plex_repo->key_url == "https://downloads.plex.tv/plex-keys/PlexSign.v2.key",
        "plex uses the current repo and signing key");
  const Repo* sublime_repo = catalog.repo("sublime-text");
  check(sublime_repo != nullptr && sublime_repo->suites == "apt/stable/" &&
            sublime_repo->components.empty(),
        "sublime text is a flat apt repository");
  const App* nordvpn = catalog.find("nordvpn");
  check(nordvpn != nullptr && nordvpn->packages.size() == 2 && nordvpn->packages[0] == "nordvpn" &&
            nordvpn->packages[1] == "nordvpn-gui",
        "nordvpn installs the GUI too");
  const App* chrome = catalog.find("google-chrome");
  check(chrome != nullptr && chrome->packages.size() == 1 &&
            chrome->packages[0] == "google-chrome-stable",
        "google chrome installs google-chrome-stable");
  check(chrome != nullptr && source_short(*chrome) == "Google Chrome repository",
        "google chrome has a named vendor source");
  const App* vscode = catalog.find("vscode");
  check(vscode != nullptr && vscode->license.find("Proprietary") == 0,
        "microsoft vs code is labeled proprietary");
  check(vscode != nullptr && source_friendly(*vscode) == "Proprietary",
        "vs code friendly source is proprietary");
  const App* spotify = catalog.find("spotify");
  check(spotify != nullptr && spotify->installed_kb == 139688, "spotify has an installed size");
  for (const auto& app : catalog.apps()) {
    check(app.installed_kb > 0, app.id + " has InstalledSize");
    if (app.source == SourceType::VendorRepo) {
      check(source_short(app) != "Vendor repository", app.id + " has a named vendor source");
    }
  }
  if (sublime_repo != nullptr) {
    check(format_repo_suite(*sublime_repo) == "apt/stable",
          "flat apt suite omits the trailing slash and empty component");
  }
  const Repo* chrome_repo = catalog.repo("google-chrome");
  check(chrome_repo != nullptr && format_repo_suite(*chrome_repo) == "stable / main",
        "normal apt suite keeps suite / component");
  check(catalog.repos().size() >= 19, "catalog lists brave, ladybird and the 17 vendor repos");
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
    check(!plan_install(*thunar, catalog).allowed, "installing thunar refused");
  }
  const App* settings = catalog.find("lcos-settings");
  check(settings != nullptr && is_protected(*settings), "lcos-settings protected");
  if (settings != nullptr) {
    check(!plan_install(*settings, catalog).allowed, "installing lcos-settings refused");
    check(!plan_remove(*settings, catalog).allowed, "removing lcos-settings refused");
  }
  const App* gimp = catalog.find("gimp");
  check(gimp != nullptr && plan_remove(*gimp, catalog).allowed, "gimp removable");
  check(format_size_kb(20091) == "20 MB", "size formatting");

  {
    const std::string bad = "/tmp/lcos-sc-bad-catalog.ini";
    FILE* out = std::fopen(bad.c_str(), "w");
    check(out != nullptr, "write hostile catalog");
    if (out != nullptr) {
      std::fputs("[Catalog]\nCategories=internet\n[Category internet]\nName=Internet\n"
                 "[App Foo/Bar]\nName=Foo\nPackages=foo\nSource=devuan\nCategory=internet\n",
                 out);
      std::fclose(out);
    }
    Catalog hostile;
    std::string hostile_error;
    check(!hostile.load(bad, &hostile_error), "catalog rejects an invalid app id");
    out = std::fopen(bad.c_str(), "w");
    if (out != nullptr) {
      std::fputs("[Catalog]\nCategories=internet\n", out);
      std::fclose(out);
    }
    check(!hostile.load(bad, &hostile_error), "empty catalog is rejected");
    std::remove(bad.c_str());
  }

  if (failures == 0) {
    std::printf("catalog tests: ok (%d user apps)\n", user_apps);
  }
  return failures == 0 ? 0 : 1;
}
