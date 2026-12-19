// SPDX-License-Identifier: GPL-3.0-or-later
//
// Back/forward history for the Software Center pages. Search typing
// replaces the current search key and does not push a new entry.

#pragma once

#include <string>
#include <vector>

namespace lcos {
namespace sc {

class PageHistory {
 public:
  void navigate(const std::string& key, bool record = true);
  // Debounced search. The first non-empty query records history; later
  // keystrokes only replace the current search: key.
  void search_typed(const std::string& text);
  void back();
  void forward();

  const std::string& current() const { return current_; }
  const std::vector<std::string>& back_stack() const { return back_; }
  const std::vector<std::string>& forward_stack() const { return forward_; }
  bool can_back() const { return !back_.empty(); }
  bool can_forward() const { return !forward_.empty(); }

 private:
  std::string current_;
  std::vector<std::string> back_;
  std::vector<std::string> forward_;
};

bool is_search_key(const std::string& key);

}  // namespace sc
}  // namespace lcos
