// SPDX-License-Identifier: GPL-3.0-or-later

#include "aptcache.hpp"

#include "catalog.hpp"

namespace lcos {
namespace sc {

void AptResultCache::set_paths(const std::string& lists_dir, const std::string& status_path) {
  std::lock_guard<std::mutex> lock(mu_);
  lists_dir_ = lists_dir;
  status_path_ = status_path;
  have_stamp_ = false;
  candidates_.clear();
  installs_.clear();
  autoremoves_.clear();
}

void AptResultCache::sync_stamp(const AptStamp& stamp) {
  std::lock_guard<std::mutex> lock(mu_);
  if (have_stamp_ && stamp_ != stamp) {
    candidates_.clear();
    installs_.clear();
    autoremoves_.clear();
  }
  stamp_ = stamp;
  have_stamp_ = true;
}

AptStamp AptResultCache::stamp() const {
  std::lock_guard<std::mutex> lock(mu_);
  return stamp_;
}

void AptResultCache::ensure_fresh_locked() {
  const AptStamp now = read_apt_stamp(lists_dir_, status_path_);
  if (have_stamp_ && stamp_ != now) {
    candidates_.clear();
    installs_.clear();
    autoremoves_.clear();
  }
  stamp_ = now;
  have_stamp_ = true;
}

bool AptResultCache::lookup_candidate(const std::string& key, Candidate* out) {
  std::lock_guard<std::mutex> lock(mu_);
  ensure_fresh_locked();
  const auto it = candidates_.find(key);
  if (it == candidates_.end()) {
    return false;
  }
  if (out != nullptr) {
    *out = it->second;
  }
  return true;
}

void AptResultCache::store_candidate(const std::string& key, const Candidate& value) {
  std::lock_guard<std::mutex> lock(mu_);
  ensure_fresh_locked();
  candidates_[key] = value;
}

bool AptResultCache::lookup_install(const std::string& key, TransactionSize* out) {
  std::lock_guard<std::mutex> lock(mu_);
  ensure_fresh_locked();
  const auto it = installs_.find(key);
  if (it == installs_.end()) {
    return false;
  }
  if (out != nullptr) {
    *out = it->second;
  }
  return true;
}

void AptResultCache::store_install(const std::string& key, const TransactionSize& value) {
  std::lock_guard<std::mutex> lock(mu_);
  ensure_fresh_locked();
  installs_[key] = value;
}

bool AptResultCache::lookup_autoremove(const std::string& key, std::vector<std::string>* out) {
  std::lock_guard<std::mutex> lock(mu_);
  ensure_fresh_locked();
  const auto it = autoremoves_.find(key);
  if (it == autoremoves_.end()) {
    return false;
  }
  if (out != nullptr) {
    *out = it->second;
  }
  return true;
}

void AptResultCache::store_autoremove(const std::string& key, const std::vector<std::string>& value) {
  std::lock_guard<std::mutex> lock(mu_);
  ensure_fresh_locked();
  autoremoves_[key] = value;
}

void AptResultCache::clear() {
  std::lock_guard<std::mutex> lock(mu_);
  candidates_.clear();
  installs_.clear();
  autoremoves_.clear();
  have_stamp_ = false;
}

size_t AptResultCache::size() const {
  std::lock_guard<std::mutex> lock(mu_);
  return candidates_.size() + installs_.size() + autoremoves_.size();
}

AptResultCache& apt_result_cache() {
  static AptResultCache cache;
  return cache;
}

std::string apt_packages_key(const std::vector<std::string>& packages) {
  return join(packages, " ");
}

}  // namespace sc
}  // namespace lcos
