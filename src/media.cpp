// SPDX-License-Identifier: GPL-3.0-or-later

#include "media.hpp"

#include <glib.h>

#include <algorithm>

#ifndef LCOS_SC_DATADIR
#define LCOS_SC_DATADIR "/usr/share/lcos-software-center"
#endif
#ifndef LCOS_SC_SOURCE_DATADIR
#define LCOS_SC_SOURCE_DATADIR "data"
#endif

namespace lcos {
namespace sc {
namespace {

bool is_dir(const std::string& path) {
  return g_file_test(path.c_str(), G_FILE_TEST_IS_DIR) != FALSE;
}

bool is_file(const std::string& path) {
  return g_file_test(path.c_str(), G_FILE_TEST_IS_REGULAR) != FALSE;
}

}  // namespace

std::string media_root() {
  if (const char* env = g_getenv("LCOS_SC_MEDIA")) {
    return env;
  }
  const std::string installed = std::string(LCOS_SC_DATADIR) + "/media";
  if (is_dir(installed)) {
    return installed;
  }
  return std::string(LCOS_SC_SOURCE_DATADIR) + "/media";
}

std::string bundled_icon_path(const std::string& app_id) {
  if (app_id.empty()) {
    return {};
  }
  const std::string path = media_root() + "/icons/" + app_id + ".png";
  return is_file(path) ? path : std::string();
}

std::string bundled_ui_icon_path(const std::string& name) {
  if (name.empty()) {
    return {};
  }
  const std::string path = media_root() + "/ui/" + name + ".png";
  return is_file(path) ? path : std::string();
}

std::vector<std::string> list_screenshots(const std::string& app_id) {
  std::vector<std::string> out;
  if (app_id.empty()) {
    return out;
  }
  const std::string dir = media_root() + "/screenshots/" + app_id;
  GDir* gdir = g_dir_open(dir.c_str(), 0, nullptr);
  if (gdir == nullptr) {
    return out;
  }
  std::vector<std::string> names;
  while (const char* name = g_dir_read_name(gdir)) {
    const std::string file = name;
    const bool jpg = file.size() >= 4 && file.compare(file.size() - 4, 4, ".jpg") == 0;
    const bool png = file.size() >= 4 && file.compare(file.size() - 4, 4, ".png") == 0;
    const bool webp = file.size() >= 5 && file.compare(file.size() - 5, 5, ".webp") == 0;
    if (jpg || png || webp) {
      names.push_back(file);
    }
  }
  g_dir_close(gdir);
  std::sort(names.begin(), names.end());
  if (names.size() > 5) {
    names.resize(5);
  }
  for (const auto& name : names) {
    out.push_back(dir + "/" + name);
  }
  return out;
}

std::string banner_path(const std::string& app_id) {
  if (app_id.empty()) {
    return {};
  }
  const std::string jpg = media_root() + "/banners/" + app_id + ".jpg";
  if (is_file(jpg)) {
    return jpg;
  }
  const std::string png = media_root() + "/banners/" + app_id + ".png";
  return is_file(png) ? png : std::string();
}

Accent banner_accent(const std::string& app_id) {
  if (app_id == "steam") {
    return {0.11, 0.16, 0.22};
  }
  if (app_id == "ladybird") {
    return {0.13, 0.36, 0.43};
  }
  if (app_id == "libreoffice") {
    return {0.09, 0.43, 0.24};
  }
  if (app_id == "lunduke-city") {
    return {0.36, 0.23, 0.11};
  }
  unsigned hash = 5381;
  for (unsigned char c : app_id) {
    hash = hash * 33 + c;
  }
  Accent accent;
  accent.r = 0.18 + ((hash >> 0) & 0xff) / 255.0 * 0.25;
  accent.g = 0.22 + ((hash >> 8) & 0xff) / 255.0 * 0.25;
  accent.b = 0.30 + ((hash >> 16) & 0xff) / 255.0 * 0.28;
  return accent;
}

IconSource choose_icon_source(bool bundled_ok, bool theme_ok) {
  if (bundled_ok) {
    return IconSource::Bundled;
  }
  if (theme_ok) {
    return IconSource::Theme;
  }
  return IconSource::Fallback;
}

}  // namespace sc
}  // namespace lcos
