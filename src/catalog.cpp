// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog.hpp"

#include "safety.hpp"

#include <glib.h>

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace lcos {
namespace sc {
namespace {

std::string get(GKeyFile* kf, const char* group, const char* key) {
  gchar* value = g_key_file_get_string(kf, group, key, nullptr);
  if (value == nullptr) {
    return {};
  }
  std::string out(value);
  g_free(value);
  return out;
}

std::vector<std::string> get_list(GKeyFile* kf, const char* group, const char* key) {
  std::vector<std::string> out;
  gsize n = 0;
  gchar** values = g_key_file_get_string_list(kf, group, key, &n, nullptr);
  if (values == nullptr) {
    return out;
  }
  for (gsize i = 0; i < n; ++i) {
    if (values[i][0] != '\0') {
      out.emplace_back(values[i]);
    }
  }
  g_strfreev(values);
  return out;
}

bool get_bool(GKeyFile* kf, const char* group, const char* key, bool fallback) {
  GError* error = nullptr;
  const gboolean value = g_key_file_get_boolean(kf, group, key, &error);
  if (error != nullptr) {
    g_error_free(error);
    return fallback;
  }
  return value != FALSE;
}

long get_long(GKeyFile* kf, const char* group, const char* key) {
  GError* error = nullptr;
  const gint64 value = g_key_file_get_int64(kf, group, key, &error);
  if (error != nullptr) {
    g_error_free(error);
    return 0;
  }
  return static_cast<long>(value);
}

std::string lower(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return text;
}

bool parse_source(const std::string& text, SourceType* out) {
  if (text == "devuan") {
    *out = SourceType::Devuan;
  } else if (text == "lcos") {
    *out = SourceType::Lcos;
  } else if (text == "vendor-repo") {
    *out = SourceType::VendorRepo;
  } else if (text == "vendor-deb") {
    *out = SourceType::VendorDeb;
  } else {
    return false;
  }
  return true;
}

}  // namespace

bool Catalog::load(const std::string& path, std::string* error) {
  apps_.clear();
  categories_.clear();
  repos_.clear();
  GKeyFile* kf = g_key_file_new();
  GError* gerror = nullptr;
  if (!g_key_file_load_from_file(kf, path.c_str(), G_KEY_FILE_NONE, &gerror)) {
    if (error != nullptr) {
      *error = gerror != nullptr ? gerror->message : "cannot read catalog";
    }
    if (gerror != nullptr) {
      g_error_free(gerror);
    }
    g_key_file_free(kf);
    return false;
  }
  featured_ = get_list(kf, "Catalog", "Featured");
  picks_ = get_list(kf, "Catalog", "Picks");
  for (const auto& id : get_list(kf, "Catalog", "Categories")) {
    const std::string group = "Category " + id;
    Category cat;
    cat.id = id;
    cat.name = get(kf, group.c_str(), "Name");
    cat.icon = get(kf, group.c_str(), "Icon");
    cat.blurb = get(kf, group.c_str(), "Blurb");
    categories_.push_back(cat);
  }
  gsize n = 0;
  gchar** groups = g_key_file_get_groups(kf, &n);
  bool ok = true;
  for (gsize i = 0; i < n; ++i) {
    const std::string group = groups[i];
    if (group.rfind("Repo ", 0) == 0) {
      Repo repo;
      const char* g = groups[i];
      repo.id = group.substr(5);
      repo.name = get(kf, g, "Name");
      repo.sources_path = get(kf, g, "Sources");
      repo.uris = get(kf, g, "URIs");
      repo.suites = get(kf, g, "Suites");
      repo.components = get(kf, g, "Components");
      repo.architectures = get(kf, g, "Architectures");
      repo.key_url = get(kf, g, "KeyUrl");
      repo.signed_by = get(kf, g, "SignedBy");
      repo.origin = get(kf, g, "Origin");
      repo.pin_packages = get_list(kf, g, "PinPackages");
      repo.preconfigured = get_bool(kf, g, "Preconfigured", false);
      const bool flat = !repo.suites.empty() && repo.suites.back() == '/' && repo.components.empty();
      if (repo.name.empty() || repo.sources_path.empty() || repo.uris.empty() || repo.suites.empty() ||
          repo.architectures.empty() || repo.key_url.empty() || repo.signed_by.empty() ||
          (!flat && repo.components.empty())) {
        if (error != nullptr) {
          *error = "invalid entry [" + group + "]";
        }
        ok = false;
        break;
      }
      repos_.push_back(repo);
      continue;
    }
    if (group.rfind("App ", 0) != 0) {
      continue;
    }
    const char* g = groups[i];
    App app;
    app.id = group.substr(4);
    app.name = get(kf, g, "Name");
    app.category = get(kf, g, "Category");
    app.summary = get(kf, g, "Summary");
    app.description = get(kf, g, "Description");
    app.icons = get_list(kf, g, "Icon");
    app.packages = get_list(kf, g, "Packages");
    app.installed_kb = get_long(kf, g, "InstalledSize");
    app.download_bytes = get_long(kf, g, "DebDownload");
    app.version = get(kf, g, "Version");
    app.license = get(kf, g, "License");
    app.website = get(kf, g, "Website");
    app.note = get(kf, g, "Note");
    app.repo_id = get(kf, g, "Repo");
    app.deb_url = get(kf, g, "DebUrl");
    app.foreign_arch = get(kf, g, "ForeignArch");
    app.adds_repo = get(kf, g, "AddsRepo");
    app.adds_key = get(kf, g, "AddsKey");
    app.first_run = get(kf, g, "FirstRun");
    app.alt_method = get(kf, g, "AltMethod");
    app.default_install = get_bool(kf, g, "Default", false);
    app.removable = get_bool(kf, g, "Removable", true);
    app.experimental = get_bool(kf, g, "Experimental", false);
    if (!parse_source(get(kf, g, "Source"), &app.source) || app.name.empty() ||
        app.packages.empty() || !valid_app_id(app.id)) {
      if (error != nullptr) {
        *error = "invalid entry [" + group + "]";
      }
      ok = false;
      break;
    }
    bool packages_valid = true;
    for (const auto& pkg : app.packages) {
      if (!valid_package_name(pkg)) {
        packages_valid = false;
        break;
      }
    }
    if (!packages_valid || category(app.category) == nullptr) {
      if (error != nullptr) {
        *error = "invalid entry [" + group + "]";
      }
      ok = false;
      break;
    }
    apps_.push_back(app);
  }
  g_strfreev(groups);
  g_key_file_free(kf);
  if (ok && (apps_.empty() || categories_.empty())) {
    if (error != nullptr) {
      *error = "the software catalog is empty";
    }
    return false;
  }
  return ok;
}

const App* Catalog::find(const std::string& id) const {
  for (const auto& app : apps_) {
    if (app.id == id) {
      return &app;
    }
  }
  return nullptr;
}

const Category* Catalog::category(const std::string& id) const {
  for (const auto& cat : categories_) {
    if (cat.id == id) {
      return &cat;
    }
  }
  return nullptr;
}

const Repo* Catalog::repo(const std::string& id) const {
  for (const auto& repo : repos_) {
    if (repo.id == id) {
      return &repo;
    }
  }
  return nullptr;
}

std::vector<const App*> Catalog::in_category(const std::string& id) const {
  std::vector<const App*> out;
  for (const auto& app : apps_) {
    if (app.category == id) {
      out.push_back(&app);
    }
  }
  std::stable_sort(out.begin(), out.end(), [](const App* a, const App* b) {
    return lower(a->name) < lower(b->name);
  });
  return out;
}

std::vector<const App*> Catalog::search(const std::string& text) const {
  std::vector<const App*> out;
  const std::string needle = lower(text);
  if (needle.empty()) {
    return out;
  }
  for (const auto& app : apps_) {
    const std::string hay = lower(app.name + " " + app.summary + " " + join(app.packages, " "));
    if (hay.find(needle) != std::string::npos) {
      out.push_back(&app);
    }
  }
  return out;
}

const std::set<std::string>& protected_packages() {
  // Kept short on purpose: the helper's apt Essential/Priority check and
  // the "would remove" simulation catch everything else.
  static const std::set<std::string> kSet = {
      "apt", "dpkg", "sudo", "pkexec", "polkitd", "sysvinit-core", "elogind", "eudev",
      "lunduke-linux-kernel", "xlibre", "lightdm", "lightdm-gtk-greeter",
      "xfce4", "xfce4-session", "xfce4-panel", "xfwm4", "xfdesktop4", "xfce4-settings",
      "thunar", "xfce4-terminal", "network-manager", "network-manager-gnome",
      "pulseaudio", "lcos-base", "lcos-desktop", "lcos-desktop-config", "lcos-branding",
      "lcos-archive-keyring", "lcos-theme-clearlooks", "lcos-updates", "lcos-settings",
      "lcos-software-center", "brave-keyring",
  };
  return kSet;
}

bool is_protected(const App& app) {
  if (!app.removable) {
    return true;
  }
  for (const auto& pkg : app.packages) {
    if (protected_packages().count(pkg) != 0) {
      return true;
    }
  }
  return false;
}

std::string host_of(const std::string& url) {
  const auto scheme = url.find("://");
  const auto start = scheme == std::string::npos ? 0 : scheme + 3;
  const auto end = url.find('/', start);
  return url.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

std::string source_short(const App& app) {
  switch (app.source) {
    case SourceType::Devuan:
      return "Devuan";
    case SourceType::Lcos:
      return "LCOS";
    case SourceType::VendorRepo:
      if (app.repo_id == "brave") {
        return "Brave repository";
      }
      if (app.repo_id == "ladybird") {
        return "Ladybird repository";
      }
      if (app.repo_id == "google-chrome") {
        return "Google Chrome repository";
      }
      if (app.repo_id == "grok-bot") {
        return "Grok Bot repository";
      }
      if (app.repo_id == "cursor") {
        return "Cursor repository";
      }
      if (app.repo_id == "spotify") {
        return "Spotify repository";
      }
      if (app.repo_id == "vscode") {
        return "Visual Studio Code repository";
      }
      if (app.repo_id == "signal") {
        return "Signal Desktop repository";
      }
      if (app.repo_id == "1password") {
        return "1Password repository";
      }
      if (app.repo_id == "vivaldi") {
        return "Vivaldi repository";
      }
      if (app.repo_id == "microsoft-edge") {
        return "Microsoft Edge repository";
      }
      if (app.repo_id == "opera") {
        return "Opera repository";
      }
      if (app.repo_id == "sublime-text") {
        return "Sublime Text repository";
      }
      if (app.repo_id == "slack") {
        return "Slack repository";
      }
      if (app.repo_id == "claude-desktop") {
        return "Claude Desktop repository";
      }
      if (app.repo_id == "dropbox") {
        return "Dropbox repository";
      }
      if (app.repo_id == "docker") {
        return "Docker repository";
      }
      if (app.repo_id == "plex") {
        return "Plex Media Server repository";
      }
      if (app.repo_id == "nordvpn") {
        return "NordVPN repository";
      }
      return "Vendor repository";
    case SourceType::VendorDeb:
      return app.id == "steam" ? "Valve .deb" : "Vendor .deb";
  }
  return {};
}

std::string source_friendly(const App& app) {
  if (app.license.find("Proprietary") == 0 || app.source == SourceType::VendorDeb) {
    return "Proprietary";
  }
  switch (app.source) {
    case SourceType::Lcos:
      return "From LCOS";
    case SourceType::Devuan:
    case SourceType::VendorRepo:
      return "Official App Repo";
    case SourceType::VendorDeb:
      return "Proprietary";
  }
  return {};
}

std::string source_long(const App& app, const Catalog& catalog) {
  switch (app.source) {
    case SourceType::Devuan:
      return "Devuan archive (apt)";
    case SourceType::Lcos:
      return "LCOS archive (apt)";
    case SourceType::VendorRepo: {
      const Repo* repo = catalog.repo(app.repo_id);
      return repo != nullptr ? repo->name + " — " + host_of(repo->uris) : "Vendor repository";
    }
    case SourceType::VendorDeb:
      return "Direct .deb from " + host_of(app.deb_url);
  }
  return {};
}

std::string format_repo_suite(const Repo& repo) {
  std::string suite = repo.suites;
  while (!suite.empty() && suite.back() == '/') {
    suite.pop_back();
  }
  if (repo.components.empty() || repo.components == "/") {
    return suite;
  }
  return suite + " / " + repo.components;
}

std::string format_size_kb(long kb) {
  char buf[64];
  if (kb <= 0) {
    return "—";
  }
  if (kb < 1024) {
    std::snprintf(buf, sizeof buf, "%ld KB", kb);
  } else if (kb < 1024L * 1024L) {
    const double mb = kb / 1024.0;
    std::snprintf(buf, sizeof buf, mb < 10 ? "%.1f MB" : "%.0f MB", mb);
  } else {
    std::snprintf(buf, sizeof buf, "%.1f GB", kb / (1024.0 * 1024.0));
  }
  return buf;
}

std::string join(const std::vector<std::string>& parts, const std::string& sep) {
  std::string out;
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i != 0) {
      out += sep;
    }
    out += parts[i];
  }
  return out;
}

}  // namespace sc
}  // namespace lcos
