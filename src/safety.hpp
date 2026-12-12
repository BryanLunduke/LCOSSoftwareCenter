// SPDX-License-Identifier: GPL-3.0-or-later
//
// Checks the privileged helper can make on its own: catalog ids, package
// names, https URLs, keyring paths, deb822 source text, and whether an
// apt removal simulation is safe to carry out.

#pragma once

#include "catalog.hpp"

#include <map>
#include <string>
#include <vector>

namespace lcos {
namespace sc {

constexpr const char* kCacheDir = "/var/cache/lcos-software-center";

bool valid_app_id(const std::string& id);
bool valid_package_name(const std::string& name);
bool valid_https_url(const std::string& url);
bool valid_keyring_path(const std::string& path);
bool valid_sources_path(const std::string& path);
bool valid_cache_deb_path(const std::string& path, const std::string& app_id);
std::string cache_deb_path(const std::string& app_id);

// Empty when a repository field is not safe to write into a sources file.
std::string deb822_sources(const Repo& repo);

struct PackageFact {
  bool known = false;
  bool essential = false;
  bool protected_flag = false;
  std::string priority;
};

// Package names apt-get -s lists under "will be REMOVED".
std::vector<std::string> parse_removed_packages(const std::string& apt_output);

// Lines from:
//   dpkg-query -W -f='${Package}\t${Essential}\t${Priority}\t${Protected}\n'
std::map<std::string, PackageFact> parse_dpkg_facts(const std::string& text);

// Empty when the removal is allowed. Otherwise one sentence for a dialog.
std::string removal_refusal(const std::vector<std::string>& removed,
                            const std::map<std::string, PackageFact>& facts);

enum class HelperLineKind { Step, Progress, Log, Error, Ok };

struct HelperLine {
  HelperLineKind kind = HelperLineKind::Log;
  int step = 0;
  int total = 0;
  double progress = 0;
  std::string text;
};

HelperLine parse_helper_line(const std::string& line);

}  // namespace sc
}  // namespace lcos
