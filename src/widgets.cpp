// SPDX-License-Identifier: GPL-3.0-or-later

#include "widgets.hpp"

#include "media.hpp"

#include <gdkmm/display.h>
#include <gdkmm/general.h>
#include <gdkmm/monitor.h>
#include <gdkmm/pixbuf.h>
#include <glibmm/main.h>
#include <glib.h>
#include <gtkmm/dialog.h>
#include <gtkmm/icontheme.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/stylecontext.h>
#include <gtkmm/window.h>
#include <pangomm/layout.h>

#include <gdk/gdkkeysyms.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace lcos {
namespace sc {
namespace {

Gdk::RGBA theme_color(const Glib::RefPtr<Gtk::StyleContext>& ctx, const char* name,
                      const char* fallback) {
  Gdk::RGBA rgba;
  if (!ctx->lookup_color(name, rgba)) {
    rgba.set(fallback);
  }
  return rgba;
}

void rounded(const Cairo::RefPtr<Cairo::Context>& cr, double x, double y, double w, double h,
             double r) {
  cr->begin_new_sub_path();
  cr->arc(x + w - r, y + r, r, -M_PI / 2, 0);
  cr->arc(x + w - r, y + h - r, r, 0, M_PI / 2);
  cr->arc(x + r, y + h - r, r, M_PI / 2, M_PI);
  cr->arc(x + r, y + r, r, M_PI, 3 * M_PI / 2);
  cr->close_path();
}

void hsv(double h, double s, double v, double* r, double* g, double* b) {
  const double i = std::floor(h * 6);
  const double f = h * 6 - i;
  const double p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s);
  switch (static_cast<int>(i) % 6) {
    case 0: *r = v; *g = t; *b = p; break;
    case 1: *r = q; *g = v; *b = p; break;
    case 2: *r = p; *g = v; *b = t; break;
    case 3: *r = p; *g = q; *b = v; break;
    case 4: *r = t; *g = p; *b = v; break;
    default: *r = v; *g = p; *b = q; break;
  }
}

}  // namespace

namespace {

bool icon_file_ok(const Glib::RefPtr<Gtk::IconTheme>& theme, const std::string& name, int px) {
  if (!theme->has_icon(name)) {
    return false;
  }
  auto info = theme->lookup_icon(name, px);
  if (!info) {
    return false;
  }
  const std::string file = info.get_filename();
  return !file.empty() && g_file_test(file.c_str(), G_FILE_TEST_IS_REGULAR);
}

Gtk::Widget* themed_icon(const std::string& name, int px) {
  auto* image = Gtk::manage(new Gtk::Image());
  image->set_from_icon_name(name, Gtk::ICON_SIZE_DIALOG);
  image->set_pixel_size(px);
  return image;
}

}  // namespace

void reveal_button_image(Gtk::Button* button) {
  if (button == nullptr) {
    return;
  }
  button->set_always_show_image(true);
  if (Gtk::Widget* image = button->get_image()) {
    // GtkButton marks the image no-show-all when gtk-button-images is off.
    // The detail page rehide pass would then hide the arrow after show_all().
    image->set_no_show_all(false);
    image->show();
  }
}

Gtk::Image* make_ui_icon(const std::string& name, int px) {
  auto* image = Gtk::manage(new Gtk::Image());
  const std::string bundled = bundled_ui_icon_path(name);
  if (!bundled.empty()) {
    try {
      auto pix = Gdk::Pixbuf::create_from_file(bundled, px, px, true);
      image->set(pix);
      image->set_size_request(px, px);
      image->show();
      return image;
    } catch (const Glib::Error&) {
    }
  }
  auto theme = Gtk::IconTheme::get_default();
  std::string use = name;
  if (!icon_file_ok(theme, use, px)) {
    if (name == "edit-find" && icon_file_ok(theme, "system-search", px)) {
      use = "system-search";
    } else if (name == "emblem-default" && icon_file_ok(theme, "emblem-ok", px)) {
      use = "emblem-ok";
    } else if (icon_file_ok(theme, "image-missing", px)) {
      use = "image-missing";
    }
  }
  image->set_from_icon_name(use, Gtk::ICON_SIZE_DIALOG);
  image->set_pixel_size(px);
  image->show();
  return image;
}

Gtk::Widget* make_app_icon(const App& app, int px) {
  const std::string bundled = bundled_icon_path(app.id);
  auto theme = Gtk::IconTheme::get_default();
  bool theme_ok = false;
  std::string theme_name;
  for (const auto& name : app.icons) {
    if (icon_file_ok(theme, name, px)) {
      theme_ok = true;
      theme_name = name;
      break;
    }
  }
  switch (choose_icon_source(!bundled.empty(), theme_ok)) {
    case IconSource::Bundled: {
      auto* image = Gtk::manage(new Gtk::Image());
      try {
        auto pix = Gdk::Pixbuf::create_from_file(bundled, px, px, true);
        image->set(pix);
      } catch (const Glib::Error&) {
        image->set_from_icon_name("package-x-generic", Gtk::ICON_SIZE_DIALOG);
        image->set_pixel_size(px);
      }
      image->set_size_request(px, px);
      return image;
    }
    case IconSource::Theme:
      return themed_icon(theme_name, px);
    case IconSource::Fallback:
      break;
  }
  if (icon_file_ok(theme, "package-x-generic", px)) {
    return themed_icon("package-x-generic", px);
  }
  if (icon_file_ok(theme, "application-x-executable", px)) {
    return themed_icon("application-x-executable", px);
  }
  return Gtk::manage(new Monogram(app.name, px));
}

Monogram::Monogram(const std::string& name, int px) : px_(px) {
  set_size_request(px, px);
  set_halign(Gtk::ALIGN_CENTER);
  set_valign(Gtk::ALIGN_CENTER);
  // Initials: first letter of up to two words.
  bool next = true;
  for (char c : name) {
    if (c == ' ' || c == '-') {
      next = true;
      continue;
    }
    if (next && letters_.size() < 2 && std::isalnum(static_cast<unsigned char>(c))) {
      letters_ += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    next = false;
  }
  unsigned hash = 5381;
  for (char c : name) {
    hash = hash * 33 + static_cast<unsigned char>(c);
  }
  hue_ = (hash % 360) / 360.0;
}

bool Monogram::on_draw(const Cairo::RefPtr<Cairo::Context>& cr) {
  const double s = px_;
  const double inset = s * 0.06;
  const double w = s - 2 * inset;
  double r1, g1, b1, r2, g2, b2;
  hsv(hue_, 0.45, 0.82, &r1, &g1, &b1);
  hsv(hue_, 0.60, 0.55, &r2, &g2, &b2);
  // Drop shadow.
  rounded(cr, inset + 1, inset + 2, w, w, s * 0.16);
  cr->set_source_rgba(0, 0, 0, 0.18);
  cr->fill();
  rounded(cr, inset, inset, w, w, s * 0.16);
  auto grad = Cairo::LinearGradient::create(0, inset, 0, inset + w);
  grad->add_color_stop_rgb(0, r1, g1, b1);
  grad->add_color_stop_rgb(1, r2, g2, b2);
  cr->set_source(grad);
  cr->fill_preserve();
  cr->set_source_rgba(0, 0, 0, 0.25);
  cr->set_line_width(1);
  cr->stroke();
  // Glossy top highlight, very 2001.
  rounded(cr, inset + 2, inset + 2, w - 4, w * 0.45, s * 0.13);
  auto gloss = Cairo::LinearGradient::create(0, inset, 0, inset + w * 0.45);
  gloss->add_color_stop_rgba(0, 1, 1, 1, 0.35);
  gloss->add_color_stop_rgba(1, 1, 1, 1, 0.04);
  cr->set_source(gloss);
  cr->fill();
  auto layout = create_pango_layout(letters_);
  Pango::FontDescription font = get_style_context()->get_font();
  font.set_weight(Pango::WEIGHT_BOLD);
  font.set_absolute_size(s * (letters_.size() > 1 ? 0.36 : 0.46) * PANGO_SCALE);
  layout->set_font_description(font);
  int tw = 0, th = 0;
  layout->get_pixel_size(tw, th);
  cr->move_to((s - tw) / 2.0 + 0.5, (s - th) / 2.0 + 1.5);
  cr->set_source_rgba(0, 0, 0, 0.3);
  layout->show_in_cairo_context(cr);
  cr->move_to((s - tw) / 2.0, (s - th) / 2.0);
  cr->set_source_rgb(1, 1, 1);
  layout->show_in_cairo_context(cr);
  return true;
}

BannerArt::BannerArt() { set_size_request(-1, 196); }

void BannerArt::set_artwork(const std::string& path, double r, double g, double b) {
  r_ = r;
  g_ = g;
  b_ = b;
  art_.reset();
  if (!path.empty()) {
    try {
      art_ = Gdk::Pixbuf::create_from_file(path);
    } catch (const Glib::Error&) {
      art_.reset();
    }
  }
  queue_draw();
}

bool BannerArt::on_draw(const Cairo::RefPtr<Cairo::Context>& cr) {
  const double w = get_allocated_width();
  const double h = get_allocated_height();
  auto ctx = get_style_context();
  const Gdk::RGBA sel = theme_color(ctx, "theme_selected_bg_color", "#86abd9");
  rounded(cr, 0.5, 0.5, w - 1, h - 1, 6);
  if (art_) {
    cr->save();
    cr->clip();
    const double sx = w / std::max(1, art_->get_width());
    const double sy = h / std::max(1, art_->get_height());
    const double scale = std::max(sx, sy);
    const double dw = art_->get_width() * scale;
    const double dh = art_->get_height() * scale;
    cr->translate((w - dw) / 2.0, (h - dh) / 2.0);
    cr->scale(scale, scale);
    Gdk::Cairo::set_source_pixbuf(cr, art_, 0, 0);
    cr->paint();
    cr->restore();
    rounded(cr, 0.5, 0.5, w - 1, h - 1, 6);
    auto shade = Cairo::LinearGradient::create(0, 0, w, 0);
    shade->add_color_stop_rgba(0, r_ * 0.22, g_ * 0.22, b_ * 0.22, 0.34);
    shade->add_color_stop_rgba(1, r_ * 0.12, g_ * 0.12, b_ * 0.12, 0.08);
    cr->set_source(shade);
    cr->fill_preserve();
  } else {
    auto grad = Cairo::LinearGradient::create(0, 0, w, h);
    grad->add_color_stop_rgb(0, r_ * 0.85 + sel.get_red() * 0.15, g_ * 0.85 + sel.get_green() * 0.15,
                             b_ * 0.85 + sel.get_blue() * 0.15);
    grad->add_color_stop_rgb(1, r_ * 0.45, g_ * 0.45, b_ * 0.50);
    cr->set_source(grad);
    cr->fill_preserve();
  }
  cr->save();
  cr->clip();
  // Fine diagonal pinstripes and a soft light on the right.
  cr->set_line_width(1);
  cr->set_source_rgba(1, 1, 1, 0.035);
  for (double x = -h; x < w; x += 7) {
    cr->move_to(x, h);
    cr->line_to(x + h, 0);
  }
  cr->stroke();
  auto glow = Cairo::RadialGradient::create(w * 0.80, h * 0.35, 10, w * 0.80, h * 0.35, h * 1.4);
  glow->add_color_stop_rgba(0, 1, 1, 1, 0.20);
  glow->add_color_stop_rgba(1, 1, 1, 1, 0.0);
  cr->set_source(glow);
  cr->paint();
  auto shine = Cairo::LinearGradient::create(0, 0, 0, h * 0.5);
  shine->add_color_stop_rgba(0, 1, 1, 1, 0.12);
  shine->add_color_stop_rgba(1, 1, 1, 1, 0.0);
  cr->set_source(shine);
  cr->rectangle(0, 0, w, h * 0.5);
  cr->fill();
  cr->restore();
  rounded(cr, 0.5, 0.5, w - 1, h - 1, 6);
  cr->set_source_rgba(0, 0, 0, 0.35);
  cr->stroke();
  return true;
}

ScreenshotArt::ScreenshotArt(const std::string& caption) : caption_(caption) {
  set_hexpand(true);
  set_size_request(220, 150);
}

bool ScreenshotArt::on_draw(const Cairo::RefPtr<Cairo::Context>& cr) {
  const double w = get_allocated_width();
  const double h = get_allocated_height();
  auto ctx = get_style_context();
  const Gdk::RGBA bg = theme_color(ctx, "theme_bg_color", "#edeceb");
  const Gdk::RGBA base = theme_color(ctx, "theme_base_color", "#ffffff");
  const Gdk::RGBA sel = theme_color(ctx, "theme_selected_bg_color", "#86abd9");
  const Gdk::RGBA fg = theme_color(ctx, "theme_fg_color", "#000000");
  // Desk behind the window.
  auto desk = Cairo::LinearGradient::create(0, 0, 0, h);
  desk->add_color_stop_rgb(0, sel.get_red() * 0.45, sel.get_green() * 0.5, sel.get_blue() * 0.6);
  desk->add_color_stop_rgb(1, sel.get_red() * 0.3, sel.get_green() * 0.34, sel.get_blue() * 0.44);
  rounded(cr, 0.5, 0.5, w - 1, h - 1, 4);
  cr->set_source(desk);
  cr->fill();
  const double x = w * 0.08, y = h * 0.10, ww = w * 0.84, wh = h * 0.80;
  cr->rectangle(x + 3, y + 4, ww, wh);
  cr->set_source_rgba(0, 0, 0, 0.3);
  cr->fill();
  cr->rectangle(x, y, ww, wh);
  cr->set_source_rgb(bg.get_red(), bg.get_green(), bg.get_blue());
  cr->fill();
  auto title = Cairo::LinearGradient::create(0, y, 0, y + 18);
  title->add_color_stop_rgb(0, sel.get_red() * 0.95, sel.get_green() * 0.95, sel.get_blue());
  title->add_color_stop_rgb(1, sel.get_red() * 0.7, sel.get_green() * 0.72, sel.get_blue() * 0.85);
  cr->rectangle(x, y, ww, 18);
  cr->set_source(title);
  cr->fill();
  cr->set_source_rgba(fg.get_red(), fg.get_green(), fg.get_blue(), 0.12);
  cr->rectangle(x + 6, y + 24, ww - 12, 8);
  cr->fill();
  cr->set_source_rgb(base.get_red(), base.get_green(), base.get_blue());
  cr->rectangle(x + 6, y + 38, ww - 12, wh - 44);
  cr->fill();
  cr->set_source_rgba(fg.get_red(), fg.get_green(), fg.get_blue(), 0.08);
  for (int i = 0; i < 6; ++i) {
    cr->rectangle(x + 18, y + 52 + i * 18, (ww - 40) * (0.45 + 0.08 * ((i * 7) % 5)), 7);
  }
  cr->fill();
  cr->rectangle(x + 0.5, y + 0.5, ww - 1, wh - 1);
  cr->set_source_rgba(0, 0, 0, 0.45);
  cr->set_line_width(1);
  cr->stroke();
  // Caption pill.
  auto layout = create_pango_layout(caption_);
  int tw = 0, th = 0;
  layout->get_pixel_size(tw, th);
  rounded(cr, (w - tw) / 2 - 10, h - th - 14, tw + 20, th + 8, (th + 8) / 2.0);
  cr->set_source_rgba(0, 0, 0, 0.55);
  cr->fill();
  cr->move_to((w - tw) / 2, h - th - 10);
  cr->set_source_rgb(1, 1, 1);
  layout->show_in_cairo_context(cr);
  return true;
}

Gtk::Image* ScreenshotGallery::make_image(const std::string& path, int width, int height) {
  auto* image = Gtk::manage(new Gtk::Image());
  try {
    auto pix = Gdk::Pixbuf::create_from_file(path, width, height, true);
    image->set(pix);
  } catch (const Glib::Error&) {
    image->set_from_icon_name("image-missing", Gtk::ICON_SIZE_DIALOG);
  }
  return image;
}

ScreenshotGallery::ScreenshotGallery(const std::string& app_name, const std::vector<std::string>& paths)
    : Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8), app_name_(app_name), paths_(paths) {
  set_hexpand(true);
  auto* hero_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  prev_ = Gtk::manage(new Gtk::Button());
  prev_->set_image(*make_ui_icon("go-previous", 16));
  reveal_button_image(prev_);
  prev_->set_tooltip_text("Previous screenshot");
  next_ = Gtk::manage(new Gtk::Button());
  next_->set_image(*make_ui_icon("go-next", 16));
  reveal_button_image(next_);
  next_->set_tooltip_text("Next screenshot");
  auto* click = Gtk::manage(new Gtk::EventBox());
  click->set_tooltip_text("Click to enlarge");
  hero_ = make_image(paths_.front(), 320, 200);
  click->add(*hero_);
  click->signal_button_press_event().connect([this](GdkEventButton* event) {
    if (event != nullptr && event->button == 1) {
      open_lightbox();
      return true;
    }
    return false;
  });
  hero_row->pack_start(*prev_, false, false);
  hero_row->pack_start(*click, true, true);
  hero_row->pack_start(*next_, false, false);
  pack_start(*hero_row, false, false);

  thumbs_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  thumbs_->set_halign(Gtk::ALIGN_CENTER);
  for (int i = 0; i < static_cast<int>(paths_.size()); ++i) {
    auto* thumb_btn = Gtk::manage(new Gtk::Button());
    thumb_btn->set_relief(Gtk::RELIEF_NONE);
    thumb_btn->get_style_context()->add_class("sc-shot-thumb");
    thumb_btn->add(*make_image(paths_[static_cast<size_t>(i)], 72, 46));
    thumb_btn->signal_clicked().connect([this, i] { show_index(i); });
    thumbs_->pack_start(*thumb_btn, false, false);
  }
  pack_start(*thumbs_, false, false);

  prev_->signal_clicked().connect([this] { show_index(index_ - 1); });
  next_->signal_clicked().connect([this] { show_index(index_ + 1); });
  const bool many = paths_.size() > 1;
  prev_->set_no_show_all(!many);
  next_->set_no_show_all(!many);
  thumbs_->set_no_show_all(!many);
  show_index(0);
}

void ScreenshotGallery::fit_hero() {
  if (hero_ == nullptr || paths_.empty()) {
    return;
  }
  int width = get_allocated_width();
  if (width <= 0) {
    width = hero_width_;
  }
  int arrows = 0;
  if (prev_ != nullptr && prev_->get_visible()) {
    arrows += prev_->get_allocated_width() + 6;
  }
  if (next_ != nullptr && next_->get_visible()) {
    arrows += next_->get_allocated_width() + 6;
  }
  int target = width - arrows - 8;
  if (target < 160) {
    target = 160;
  }
  if (target > 480) {
    target = 480;
  }
  if (target == hero_width_ && hero_->get_pixbuf()) {
    return;
  }
  hero_width_ = target;
  const int height = std::max(90, target * 280 / 480);
  try {
    auto pix = Gdk::Pixbuf::create_from_file(paths_[static_cast<size_t>(index_)], hero_width_, height, true);
    hero_->set(pix);
  } catch (const Glib::Error&) {
  }
}

void ScreenshotGallery::on_size_allocate(Gtk::Allocation& allocation) {
  Gtk::Box::on_size_allocate(allocation);
  fit_hero();
}

void ScreenshotGallery::show_index(int index) {
  if (paths_.empty()) {
    return;
  }
  const int n = static_cast<int>(paths_.size());
  index_ = (index % n + n) % n;
  hero_width_ = 0;
  fit_hero();
  const bool many = n > 1;
  prev_->set_no_show_all(!many);
  next_->set_no_show_all(!many);
  thumbs_->set_no_show_all(!many);
  if (many) {
    reveal_button_image(prev_);
    reveal_button_image(next_);
    prev_->show_all();
    next_->show_all();
    thumbs_->show_all();
  } else {
    prev_->hide();
    next_->hide();
    thumbs_->hide();
  }
}

ScreenshotGallery::~ScreenshotGallery() {
  if (alive_) {
    alive_->store(false);
  }
}

void ScreenshotGallery::open_lightbox() {
  if (paths_.empty()) {
    return;
  }
  auto* dialog = new Gtk::Dialog(app_name_ + " screenshot", true);
  int lb_w = 860;
  int lb_h = 540;
  if (auto display = Gdk::Display::get_default()) {
    auto monitor = display->get_primary_monitor();
    if (!monitor && display->get_n_monitors() > 0) {
      monitor = display->get_monitor(0);
    }
    if (monitor) {
      Gdk::Rectangle work{};
      monitor->get_workarea(work);
      if (work.get_width() > 200 && work.get_height() > 200) {
        lb_w = std::min(lb_w, std::max(360, work.get_width() - 24));
        lb_h = std::min(lb_h, std::max(260, work.get_height() - 40));
      }
    }
  }
  const int img_w = std::max(300, lb_w - 80);
  const int img_h = std::max(200, lb_h - 100);
  dialog->set_default_size(lb_w, lb_h);
  dialog->set_modal(true);
  if (auto* top = dynamic_cast<Gtk::Window*>(get_toplevel())) {
    if (top->get_realized() || top->get_visible()) {
      dialog->set_transient_for(*top);
    }
  }
  dialog->get_style_context()->add_class("sc-lightbox");
  auto* area = dialog->get_content_area();
  auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
  box->set_margin_top(10);
  box->set_margin_bottom(10);
  box->set_margin_start(10);
  box->set_margin_end(10);
  auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
  auto* prev = Gtk::manage(new Gtk::Button());
  prev->set_image(*make_ui_icon("go-previous", 16));
  reveal_button_image(prev);
  prev->set_tooltip_text("Previous screenshot");
  auto* next = Gtk::manage(new Gtk::Button());
  next->set_image(*make_ui_icon("go-next", 16));
  reveal_button_image(next);
  next->set_tooltip_text("Next screenshot");
  auto* image = make_image(paths_[static_cast<size_t>(index_)], img_w, img_h);
  row->pack_start(*prev, false, false);
  row->pack_start(*image, true, true);
  row->pack_start(*next, false, false);
  box->pack_start(*row, true, true);
  auto* caption = Gtk::manage(new Gtk::Label(app_name_ + "  ·  " + std::to_string(index_ + 1) + " / " +
                                             std::to_string(paths_.size())));
  box->pack_start(*caption, false, false);
  area->pack_start(*box, true, true);
  dialog->add_button("_Close", Gtk::RESPONSE_CLOSE);

  const bool many = paths_.size() > 1;
  prev->set_no_show_all(!many);
  next->set_no_show_all(!many);
  if (!many) {
    prev->hide();
    next->hide();
  }

  auto live = std::make_shared<int>(index_);
  auto gallery_alive = alive_;
  auto refresh = [this, gallery_alive, live, image, caption, prev, next, img_w, img_h]() {
    if (!gallery_alive || !gallery_alive->load() || paths_.empty()) {
      return;
    }
    const int n = static_cast<int>(paths_.size());
    *live = (*live % n + n) % n;
    index_ = *live;
    show_index(index_);
    try {
      auto pix =
          Gdk::Pixbuf::create_from_file(paths_[static_cast<size_t>(index_)], img_w, img_h, true);
      image->set(pix);
    } catch (const Glib::Error&) {
    }
    caption->set_text(app_name_ + "  ·  " + std::to_string(index_ + 1) + " / " +
                      std::to_string(paths_.size()));
    const bool show_nav = n > 1;
    prev->set_visible(show_nav);
    next->set_visible(show_nav);
  };
  prev->signal_clicked().connect([live, refresh] {
    --*live;
    refresh();
  });
  next->signal_clicked().connect([live, refresh] {
    ++*live;
    refresh();
  });
  dialog->signal_key_press_event().connect([dialog, live, refresh](GdkEventKey* event) {
    if (event == nullptr) {
      return false;
    }
    if (event->keyval == GDK_KEY_Escape) {
      dialog->response(Gtk::RESPONSE_CLOSE);
      return true;
    }
    if (event->keyval == GDK_KEY_Left) {
      --*live;
      refresh();
      return true;
    }
    if (event->keyval == GDK_KEY_Right) {
      ++*live;
      refresh();
      return true;
    }
    return false;
  });
  auto closed = std::make_shared<bool>(false);
  auto defer_delete = [dialog, closed]() {
    if (*closed) {
      return;
    }
    *closed = true;
    dialog->hide();
    Glib::signal_idle().connect_once([dialog] { delete dialog; });
  };
  dialog->signal_response().connect([defer_delete](int) { defer_delete(); });
  dialog->signal_delete_event().connect([defer_delete](GdkEventAny*) {
    defer_delete();
    return true;
  });
  dialog->show_all();
  if (!many) {
    prev->hide();
    next->hide();
  }
}

}  // namespace sc
}  // namespace lcos

