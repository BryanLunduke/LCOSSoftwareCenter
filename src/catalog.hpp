// SPDX-License-Identifier: GPL-3.0-or-later
//
// The curated catalog: data/catalog.ini parsed with GKeyFile. Nothing here
// touches GTK, so the privileged helper and the tests link it too.

#pragma once

#include <set>
#include <string>
#include <vector>

namespace lcos {
namespace sc {

enum class SourceType { Devuan, Lcos, VendorRepo, VendorDeb };

struct Repo {
  std::string id;
  std::string name;
  std::string sources_path;  // /etc/apt/sources.list.d/<name>.sources
  std::string uris;
  std::string suites;
  std::string components;
  std::string architectures;
  std::string key_url;
  std::string signed_by;     // keyring path written into Signed-By:
  std::string origin;        // Release Origin:, used for the apt pin
  std::vector<std::string> pin_packages;
  bool preconfigured = false;
};

struct Category {
  std::string id;
  std::string name;
  std::string icon;
  std::string blurb;
};

struct App {
  std::string id;
  std::string name;
  std::string category;
  std::string summary;
  std::string description;
  std::vector<std::string> icons;
  SourceType source = SourceType::Devuan;
  std::vector<std::string> packages;
  long installed_kb = 0;
  long download_bytes = 0;
  std::string version;
  std::string license;
  std::string website;
  std::string note;
  std::string repo_id;
  std::string deb_url;
  std::string foreign_arch;
  std::string adds_repo;
  std::string adds_key;
  std::string first_run;
  std::string alt_method;
  bool default_install = false;
  bool removable = true;
  bool experimental = false;
};

class Catalog {
 public:
  bool load(const std::string& path, std::string* error);

  const std::vector<App>& apps() const { return apps_; }
  const std::vector<Category>& categories() const { return categories_; }
  const std::vector<std::string>& featured() const { return featured_; }
  const std::vector<std::string>& picks() const { return picks_; }

  const App* find(const std::string& id) const;
  const Category* category(const std::string& id) const;
  const Repo* repo(const std::string& id) const;
  const std::vector<Repo>& repos() const { return repos_; }
  std::vector<const App*> in_category(const std::string& id) const;
  std::vector<const App*> search(const std::string& text) const;

 private:
  std::vector<App> apps_;
  std::vector<Category> categories_;
  std::vector<Repo> repos_;
  std::vector<std::string> featured_;
  std::vector<std::string> picks_;
};

// Packages that may never be removed through the Software Center, whatever
// the catalog says. The real helper also refuses anything apt marks
// Essential: yes or Priority: required/important (see DESIGN.md).
const std::set<std::string>& protected_packages();
bool is_protected(const App& app);

std::string source_short(const App& app);       // "Devuan", "Valve .deb", ...
std::string source_friendly(const App& app);   // "From LCOS", "Official App Repo", ...
std::string source_long(const App& app, const Catalog& catalog);
std::string format_repo_suite(const Repo& repo);
std::string format_size_kb(long kb);
std::string host_of(const std::string& url);
std::string join(const std::vector<std::string>& parts, const std::string& sep);

}  // namespace sc
}  // namespace lcos
