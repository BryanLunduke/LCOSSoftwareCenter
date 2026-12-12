// SPDX-License-Identifier: GPL-3.0-or-later

#include "widgets.hpp"

#include <glib.h>
#include <gtkmm/icontheme.h>
#include <gtkmm/image.h>
#include <gtkmm/stylecontext.h>
#include <pangomm/layout.h>

#include <cmath>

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

Gtk::Widget* make_app_icon(const App& app, int px) {
  auto theme = Gtk::IconTheme::get_default();
  for (const auto& name : app.icons) {
    if (icon_file_ok(theme, name, px)) {
      return themed_icon(name, px);
    }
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

bool BannerArt::on_draw(const Cairo::RefPtr<Cairo::Context>& cr) {
  const double w = get_allocated_width();
  const double h = get_allocated_height();
  auto ctx = get_style_context();
  const Gdk::RGBA sel = theme_color(ctx, "theme_selected_bg_color", "#86abd9");
  rounded(cr, 0.5, 0.5, w - 1, h - 1, 6);
  auto grad = Cairo::LinearGradient::create(0, 0, w, h);
  grad->add_color_stop_rgb(0, sel.get_red() * 0.55, sel.get_green() * 0.55, sel.get_blue() * 0.62);
  grad->add_color_stop_rgb(1, sel.get_red() * 0.25, sel.get_green() * 0.27, sel.get_blue() * 0.36);
  cr->set_source(grad);
  cr->fill_preserve();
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

}  // namespace sc
}  // namespace lcos
