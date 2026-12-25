// SPDX-License-Identifier: GPL-3.0-or-later
//
// Small drawn widgets. All colours come from the active GTK theme.

#pragma once

#include "catalog.hpp"

#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/drawingarea.h>
#include <gtkmm/eventbox.h>
#include <gtkmm/image.h>
#include <gtkmm/widget.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace lcos {
namespace sc {

// Bundled real icon, then the GTK theme, then a generic package icon or
// a drawn monogram.
Gtk::Widget* make_app_icon(const App& app, int px);
// Bundled UI chrome icon, then the GTK theme, then a fallback name.
Gtk::Image* make_ui_icon(const std::string& name, int px);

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

// Banner backdrop: bundled artwork when present, otherwise a theme gradient.
class BannerArt : public Gtk::DrawingArea {
 public:
  BannerArt();
  void set_artwork(const std::string& path, double r, double g, double b);

 protected:
  bool on_draw(const Cairo::RefPtr<Cairo::Context>& cr) override;

 private:
  Glib::RefPtr<Gdk::Pixbuf> art_;
  double r_ = 0.20;
  double g_ = 0.32;
  double b_ = 0.48;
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

// Real bundled screenshots with a thumbnail strip, arrows and a lightbox.
class ScreenshotGallery : public Gtk::Box {
 public:
  ScreenshotGallery(const std::string& app_name, const std::vector<std::string>& paths);
  ~ScreenshotGallery() override;

 protected:
  void on_size_allocate(Gtk::Allocation& allocation) override;

 private:
  void show_index(int index);
  void open_lightbox();
  void fit_hero();
  Gtk::Image* make_image(const std::string& path, int width, int height);

  std::string app_name_;
  std::vector<std::string> paths_;
  int index_ = 0;
  int hero_width_ = 480;
  Gtk::Image* hero_ = nullptr;
  Gtk::Box* thumbs_ = nullptr;
  Gtk::Button* prev_ = nullptr;
  Gtk::Button* next_ = nullptr;
  std::shared_ptr<std::atomic<bool>> alive_{std::make_shared<std::atomic<bool>>(true)};
};

}  // namespace sc
}  // namespace lcos
