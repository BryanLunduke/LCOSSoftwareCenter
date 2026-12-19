// SPDX-License-Identifier: GPL-3.0-or-later
//
// In-memory apt-cache / apt-get -s results, keyed on package-list and
// dpkg status timestamps so a revisit is instant and an update or
// install invalidates the entries.

#pragma once

#include "aptinfo.hpp"
#include "aptstamp.hpp"

#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace lcos {
namespace sc {

class AptResultCache {
 public:
  AptResultCache() = default;

  void set_paths(const std::string& lists_dir, const std::string& status_path);
  void sync_stamp(const AptStamp& stamp);
  AptStamp stamp() const;

  bool lookup_candidate(const std::string& key, Candidate* out);
  void store_candidate(const std::string& key, const Candidate& value);

  bool lookup_install(const std::string& key, TransactionSize* out);
  void store_install(const std::string& key, const TransactionSize& value);

  bool lookup_autoremove(const std::string& key, std::vector<std::string>* out);
  void store_autoremove(const std::string& key, const std::vector<std::string>& value);

  void clear();
  size_t size() const;

 private:
  void ensure_fresh_locked();

  mutable std::mutex mu_;
  std::string lists_dir_ = "/var/lib/apt/lists";
  std::string status_path_ = "/var/lib/dpkg/status";
  AptStamp stamp_;
  bool have_stamp_ = false;
  std::unordered_map<std::string, Candidate> candidates_;
  std::unordered_map<std::string, TransactionSize> installs_;
  std::unordered_map<std::string, std::vector<std::string>> autoremoves_;
};

AptResultCache& apt_result_cache();

std::string apt_packages_key(const std::vector<std::string>& packages);

}  // namespace sc
}  // namespace lcos
