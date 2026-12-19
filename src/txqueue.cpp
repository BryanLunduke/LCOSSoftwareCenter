// SPDX-License-Identifier: GPL-3.0-or-later

#include "txqueue.hpp"

namespace lcos {
namespace sc {

bool TxQueue::enqueue(const std::string& app_id, bool install) {
  if (app_id.empty() || contains(app_id)) {
    return false;
  }
  TxRequest item;
  item.app_id = app_id;
  item.install = install;
  items_.push_back(item);
  return true;
}

bool TxQueue::dequeue(TxRequest* out) {
  if (items_.empty()) {
    return false;
  }
  if (out != nullptr) {
    *out = items_.front();
  }
  items_.erase(items_.begin());
  return true;
}

bool TxQueue::contains(const std::string& app_id) const {
  for (const auto& item : items_) {
    if (item.app_id == app_id) {
      return true;
    }
  }
  return false;
}

}  // namespace sc
}  // namespace lcos
