// SPDX-License-Identifier: GPL-3.0-or-later

#include "navhistory.hpp"

namespace lcos {
namespace sc {

bool is_search_key(const std::string& key) { return key.rfind("search:", 0) == 0; }

void PageHistory::navigate(const std::string& key, bool record) {
  if (record && !current_.empty() && current_ != key) {
    back_.push_back(current_);
    forward_.clear();
  }
  current_ = key;
}

void PageHistory::search_typed(const std::string& text) {
  if (text.empty()) {
    if (is_search_key(current_)) {
      navigate("home");
    }
    return;
  }
  const std::string key = "search:" + text;
  if (is_search_key(current_)) {
    current_ = key;
    return;
  }
  navigate(key, true);
}

void PageHistory::back() {
  if (back_.empty()) {
    return;
  }
  forward_.push_back(current_);
  current_ = back_.back();
  back_.pop_back();
}

void PageHistory::forward() {
  if (forward_.empty()) {
    return;
  }
  back_.push_back(current_);
  current_ = forward_.back();
  forward_.pop_back();
}

}  // namespace sc
}  // namespace lcos
