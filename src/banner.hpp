// SPDX-License-Identifier: GPL-3.0-or-later
//
// Featured-banner carousel state. The window owns the timer; this only
// decides when the index may advance.

#pragma once

namespace lcos {
namespace sc {

class BannerCarousel {
 public:
  explicit BannerCarousel(int count = 0);

  void set_count(int count);
  int count() const { return count_; }
  int index() const { return index_; }

  void set_hover(bool hovered);
  bool hovered() const { return hovered_; }

  // Jump from the arrows or dots. Auto-advance stays paused for a dwell.
  void jump_to(int index);
  void manual_to(int index);
  void manual_delta(int delta);

  // Called once per second. Returns true when the index changed.
  bool tick();

  bool auto_paused() const;

 private:
  int wrap(int index) const;

  int count_ = 0;
  int index_ = 0;
  bool hovered_ = false;
  int dwell_ = 0;       // seconds left before the next auto-advance
  int manual_hold_ = 0; // seconds left after a manual click
};

}  // namespace sc
}  // namespace lcos
