// SPDX-License-Identifier: GPL-3.0-or-later
//
// Bundled catalog icons, screenshots and featured banners. Nothing is
// fetched over the network at runtime.

#pragma once

#include <string>
#include <vector>

namespace lcos {
namespace sc {

// Installed datadir/media, or the source tree when running uninstalled.
std::string media_root();

std::string bundled_icon_path(const std::string& app_id);
std::string bundled_ui_icon_path(const std::string& name);
std::vector<std::string> list_screenshots(const std::string& app_id);
std::string banner_path(const std::string& app_id);

struct Accent {
  double r = 0.20;
  double g = 0.32;
  double b = 0.48;
};

Accent banner_accent(const std::string& app_id);

// bundled real icon, then the caller tries the GTK theme, then fallback.
enum class IconSource { Bundled, Theme, Fallback };

IconSource choose_icon_source(bool bundled_ok, bool theme_ok);

}  // namespace sc
}  // namespace lcos
