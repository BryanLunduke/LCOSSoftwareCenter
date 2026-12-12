// SPDX-License-Identifier: GPL-3.0-or-later

#include "mock_state.hpp"

#include <glib.h>

#include <vector>

namespace lcos {
namespace sc {

void MockState::reset(const Catalog& catalog) {
  installed_.clear();
  for (const auto& app : catalog.apps()) {
    if (app.default_install) {
      installed_.insert(app.id);
    }
  }
}

bool MockState::load(const std::string& path, const Catalog& catalog) {
  reset(catalog);
  GKeyFile* kf = g_key_file_new();
  if (!g_key_file_load_from_file(kf, path.c_str(), G_KEY_FILE_NONE, nullptr)) {
    g_key_file_free(kf);
    return false;
  }
  gsize n = 0;
  gchar** ids = g_key_file_get_string_list(kf, "State", "Installed", &n, nullptr);
  if (ids != nullptr) {
    installed_.clear();
    for (gsize i = 0; i < n; ++i) {
      if (catalog.find(ids[i]) != nullptr) {
        installed_.insert(ids[i]);
      }
    }
    g_strfreev(ids);
  }
  // Protected entries are always present.
  for (const auto& app : catalog.apps()) {
    if (is_protected(app)) {
      installed_.insert(app.id);
    }
  }
  g_key_file_free(kf);
  return true;
}

bool MockState::save(const std::string& path) const {
  GKeyFile* kf = g_key_file_new();
  std::vector<const char*> ids;
  for (const auto& id : installed_) {
    ids.push_back(id.c_str());
  }
  g_key_file_set_string_list(kf, "State", "Installed", ids.data(), ids.size());
  gchar* dir = g_path_get_dirname(path.c_str());
  g_mkdir_with_parents(dir, 0700);
  g_free(dir);
  const gboolean ok = g_key_file_save_to_file(kf, path.c_str(), nullptr);
  g_key_file_free(kf);
  return ok != FALSE;
}

void MockState::set_installed(const std::string& id, bool on) {
  if (on) {
    installed_.insert(id);
  } else {
    installed_.erase(id);
  }
}

std::string default_state_path() {
  gchar* path = g_build_filename(g_get_user_config_dir(), "lcos-software-center",
                                 "mock-state.ini", nullptr);
  std::string out(path);
  g_free(path);
  return out;
}

}  // namespace sc
}  // namespace lcos
