// SPDX-License-Identifier: GPL-3.0-or-later

#include "banner.hpp"

namespace lcos {
namespace sc {
namespace {
constexpr int kDwellSeconds = 7;
constexpr int kManualHoldSeconds = 10;
}  // namespace

BannerCarousel::BannerCarousel(int count) { set_count(count); }

void BannerCarousel::set_count(int count) {
  count_ = count < 0 ? 0 : count;
  if (count_ == 0) {
    index_ = 0;
  } else {
    index_ = wrap(index_);
  }
  dwell_ = kDwellSeconds;
}

int BannerCarousel::wrap(int index) const {
  if (count_ <= 0) {
    return 0;
  }
  return (index % count_ + count_) % count_;
}

void BannerCarousel::set_hover(bool hovered) {
  hovered_ = hovered;
  if (!hovered_ && manual_hold_ <= 0) {
    dwell_ = kDwellSeconds;
  }
}

void BannerCarousel::jump_to(int index) { index_ = wrap(index); }

void BannerCarousel::manual_to(int index) {
  index_ = wrap(index);
  manual_hold_ = kManualHoldSeconds;
  dwell_ = kDwellSeconds;
}

void BannerCarousel::manual_delta(int delta) { manual_to(index_ + delta); }

bool BannerCarousel::auto_paused() const {
  return hovered_ || manual_hold_ > 0 || count_ < 2;
}

bool BannerCarousel::tick() {
  if (manual_hold_ > 0) {
    --manual_hold_;
  }
  if (auto_paused()) {
    return false;
  }
  if (dwell_ > 0) {
    --dwell_;
  }
  if (dwell_ > 0) {
    return false;
  }
  index_ = wrap(index_ + 1);
  dwell_ = kDwellSeconds;
  return true;
}

}  // namespace sc
}  // namespace lcos
