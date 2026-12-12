// SPDX-License-Identifier: GPL-3.0-or-later
//
// Small drawn widgets. All colours come from the active GTK theme.

#pragma once

#include "catalog.hpp"

#include <gtkmm/drawingarea.h>
#include <gtkmm/widget.h>

#include <string>

namespace lcos {
namespace sc {

// The first catalog icon name the theme has, or a monogram tile when it has
// none (packages bring their own icons once installed).
Gtk::Widget* make_app_icon(const App& app, int px);

class Monogram : public Gtk::DrawingArea {
 public:
  Monogram(const std::string& name, int px);

 protected:
  bool on_draw(const Cairo::RefPtr<Cairo::Context>& cr) override;

 private:
  std::string letters_;
  double hue_ = 0.0;
  int px_;
};

// Banner backdrop: a soft gradient in the theme's selection colour.
class BannerArt : public Gtk::DrawingArea {
 public:
  BannerArt();

 protected:
  bool on_draw(const Cairo::RefPtr<Cairo::Context>& cr) override;
};

// Placeholder for an app screenshot: a little drawn window in theme colours.
class ScreenshotArt : public Gtk::DrawingArea {
 public:
  explicit ScreenshotArt(const std::string& caption);

 protected:
  bool on_draw(const Cairo::RefPtr<Cairo::Context>& cr) override;

 private:
  std::string caption_;
};

}  // namespace sc
}  // namespace lcos
