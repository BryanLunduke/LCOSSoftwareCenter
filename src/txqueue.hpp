// SPDX-License-Identifier: GPL-3.0-or-later
//
// Queue of install/remove requests waiting for the current transaction.

#pragma once

#include <string>
#include <vector>

namespace lcos {
namespace sc {

struct TxRequest {
  std::string app_id;
  bool install = true;
};

class TxQueue {
 public:
  // False when the app is already queued.
  bool enqueue(const std::string& app_id, bool install);
  bool dequeue(TxRequest* out);
  bool contains(const std::string& app_id) const;
  bool empty() const { return items_.empty(); }
  size_t size() const { return items_.size(); }
  const std::vector<TxRequest>& items() const { return items_; }
  void clear() { items_.clear(); }

 private:
  std::vector<TxRequest> items_;
};

}  // namespace sc
}  // namespace lcos
