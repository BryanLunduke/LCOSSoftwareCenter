// SPDX-License-Identifier: GPL-3.0-or-later

#include "banner.hpp"
#include "catalog.hpp"
#include "media.hpp"

#include <cstdio>
#include <string>

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
  }
}

}  // namespace

int main() {
  using namespace lcos::sc;
  Catalog catalog;
  std::string error;
  const std::string path = std::string(LCOS_SC_SOURCE_DATADIR) + "/catalog.ini";
  check(catalog.load(path, &error), "catalog loads: " + error);

  const App* steam = catalog.find("steam");
  const App* libre = catalog.find("libreoffice");
  const App* city = catalog.find("lunduke-city");
  const App* ladybird = catalog.find("ladybird");
  check(steam != nullptr && source_short(*steam) == "Valve .deb", "steam raw source stays Valve .deb");
  check(steam != nullptr && source_friendly(*steam) == "Proprietary", "steam friendly source");
  check(libre != nullptr && source_short(*libre) == "Devuan", "libreoffice raw source stays Devuan");
  check(libre != nullptr && source_friendly(*libre) == "Official App Repo",
        "libreoffice friendly source");
  check(city != nullptr && source_friendly(*city) == "From LCOS", "lunduke city is From LCOS");
  check(ladybird != nullptr && source_friendly(*ladybird) == "Official App Repo",
        "ladybird friendly source");
  const App* chrome = catalog.find("google-chrome");
  check(chrome != nullptr && source_short(*chrome) == "Google Chrome repository",
        "chrome tile and details share the named repository");
  check(chrome != nullptr && source_short(*chrome) != source_friendly(*chrome),
        "named source and license chip stay distinct");
  const char* vendor_ids[] = {"google-chrome", "grok-bot",     "cursor", "spotify", "vscode",
                              "signal",        "1password",    "vivaldi", "microsoft-edge",
                              "opera",         "sublime-text", "slack",  "claude-desktop",
                              "dropbox",       "docker",       "plex",   "nordvpn"};
  for (const char* id : vendor_ids) {
    check(!bundled_icon_path(id).empty(), std::string(id) + " has a bundled icon");
    const App* app = catalog.find(id);
    check(app != nullptr && source_short(*app).find("repository") != std::string::npos,
          std::string(id) + " source label names the repository");
  }
  check(!list_screenshots("google-chrome").empty(), "chrome has a bundled screenshot");
  check(!list_screenshots("sublime-text").empty(), "sublime text has a bundled screenshot");
  check(!list_screenshots("steam").empty(), "steam has a bundled screenshot");
  check(list_screenshots("gimp").size() >= 2, "gimp gallery has multiple shots");
  check(!bundled_icon_path("dillo").empty(), "dillo has a bundled icon");
  check(!bundled_icon_path("gdebi").empty(), "gdebi has a bundled icon");
  check(!bundled_icon_path("grok-bot").empty(), "grok bot has a bundled icon");
  check(!list_screenshots("cursor").empty(), "cursor has a bundled screenshot");
  check(!list_screenshots("nordvpn").empty(), "nordvpn has a bundled screenshot");
  check(list_screenshots("steam").size() == 1, "steam stays a single English screenshot");
  check(!bundled_ui_icon_path("go-home").empty(), "home ui icon is bundled");
  check(!bundled_ui_icon_path("applications-internet").empty(), "internet ui icon is bundled");
  check(!bundled_ui_icon_path("edit-find").empty(), "search ui icon is bundled");
  check(!bundled_ui_icon_path("system-software-install").empty(), "header ui icon is bundled");

  check(choose_icon_source(true, true) == IconSource::Bundled, "bundled icon wins over theme");
  check(choose_icon_source(false, true) == IconSource::Theme, "theme is next");
  check(choose_icon_source(false, false) == IconSource::Fallback, "fallback last");

  check(!bundled_icon_path("brave-origin").empty(), "brave origin has a bundled icon");
  check(!bundled_icon_path("ladybird").empty(), "ladybird has a bundled icon");
  check(!bundled_icon_path("keepassxc").empty(), "keepassxc has a bundled icon");
  check(!bundled_icon_path("audacious").empty(), "audacious has a bundled icon");
  check(!bundled_icon_path("geany").empty(), "geany has a bundled icon");
  check(bundled_icon_path("no-such-app").empty(), "missing icon path is empty");

  const auto gimp_shots = list_screenshots("gimp");
  check(gimp_shots.size() >= 1 && gimp_shots.size() <= 5, "gimp gallery has 1-5 shots");
  const auto libre_shots = list_screenshots("libreoffice");
  check(!libre_shots.empty(), "libreoffice has bundled screenshots");
  check(list_screenshots("lunduke-edit").empty() || list_screenshots("lunduke-edit").size() <= 5,
        "screenshot list stays capped");
  check(list_screenshots("no-such-app").empty(), "missing gallery is empty");

  check(!banner_path("steam").empty(), "steam has featured banner art");
  check(!banner_path("ladybird").empty(), "ladybird has featured banner art");
  check(!banner_path("libreoffice").empty(), "libreoffice has featured banner art");

  BannerCarousel carousel(4);
  check(carousel.index() == 0 && !carousel.auto_paused(), "carousel starts on the first app");
  for (int i = 0; i < 6; ++i) {
    check(!carousel.tick(), "dwell holds the first featured app");
  }
  check(carousel.tick() && carousel.index() == 1, "carousel auto-advances after the dwell");

  carousel.set_hover(true);
  const int hovered = carousel.index();
  for (int i = 0; i < 12; ++i) {
    carousel.tick();
  }
  check(carousel.index() == hovered && carousel.auto_paused(), "hover pauses auto-advance");
  carousel.set_hover(false);

  carousel.manual_to(3);
  check(carousel.index() == 3 && carousel.auto_paused(), "manual arrow pauses auto-advance");
  for (int i = 0; i < 10; ++i) {
    carousel.tick();
  }
  check(!carousel.auto_paused(), "manual pause expires");

  if (failures == 0) {
    std::printf("visual tests: ok\n");
  }
  return failures == 0 ? 0 : 1;
}
