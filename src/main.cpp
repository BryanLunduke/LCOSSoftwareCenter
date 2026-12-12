// SPDX-License-Identifier: GPL-3.0-or-later
//
// LCOS Software Center (mockup). Usage:
//   lcos-software-center [--show=home|installed|cat:<id>|app:<id>]
//                        [--confirm=<id>] [--progress=<id>:<0..1>]
//                        [--fresh-state]
// The --show/--confirm/--progress options exist for screenshots and demos.

#include "catalog.hpp"
#include "main_window.hpp"
#include "mock_state.hpp"

#include <glib.h>
#include <glibmm/main.h>
#include <gtkmm/application.h>
#include <gtkmm/cssprovider.h>
#include <gtkmm/messagedialog.h>

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {

// Layout only. Every colour is a theme colour (or derived from one), so the
// window follows Clearlooks-Phenix, LCOS Clearlooks Dark or any other theme.
const char* kCss = R"CSS(
.sc-page { padding: 22px 28px 28px 28px; }
.sc-content, .sc-content viewport { background-color: @theme_base_color; }
.sc-sidebar { background-color: @theme_bg_color; }
.sc-sidebar row { border-radius: 0; }
.sc-sidebar-heading { opacity: 0.6; }
.sc-count {
  padding: 0 7px; border-radius: 9px;
  background-color: alpha(@theme_fg_color, 0.08);
}
.sc-sidebar row:selected .sc-count { background-color: alpha(@theme_selected_fg_color, 0.25); }
.sc-section { font-size: 1.15em; }
button.sc-tile {
  background-image: none;
  background-color: @theme_base_color;
  border: 1px solid alpha(@theme_fg_color, 0.16);
  border-radius: 5px;
  box-shadow: 0 1px 2px alpha(black, 0.10);
  padding: 0;
}
button.sc-tile:hover {
  background-color: mix(@theme_base_color, @theme_selected_bg_color, 0.10);
  border-color: @theme_selected_bg_color;
}
.sc-chip {
  padding: 1px 8px; border-radius: 9px;
  background-color: alpha(@theme_fg_color, 0.07);
  border: 1px solid alpha(@theme_fg_color, 0.12);
}
.sc-chip-vendor {
  background-color: alpha(@theme_selected_bg_color, 0.18);
  border-color: alpha(@theme_selected_bg_color, 0.55);
}
.sc-chip-alpha {
  background-color: alpha(#e8a33a, 0.22);
  border-color: alpha(#c98510, 0.7);
}
.sc-installed { color: mix(@theme_fg_color, #2e8b3a, 0.7); font-weight: bold; }
.sc-card {
  padding: 18px;
  border-radius: 6px;
  background-color: mix(@theme_base_color, @theme_bg_color, 0.55);
  border: 1px solid alpha(@theme_fg_color, 0.14);
}
.sc-note, .sc-note-warn {
  padding: 10px 14px; border-radius: 5px;
  background-color: alpha(@theme_selected_bg_color, 0.14);
  border: 1px solid alpha(@theme_selected_bg_color, 0.5);
}
.sc-note-warn {
  background-color: alpha(#e8a33a, 0.16);
  border-color: alpha(#c98510, 0.6);
}
.sc-step-number {
  background-color: @theme_selected_bg_color;
  border-radius: 10px;
  min-width: 20px;
}
.sc-statusbar { padding: 3px 10px; }
.sc-list row { border-bottom: 1px solid alpha(@theme_fg_color, 0.08); }
button.sc-big-button { border-radius: 5px; }

button.sc-big-button.suggested-action, .sc-go.suggested-action {
  background-image: linear-gradient(to bottom, shade(@theme_selected_bg_color, 1.12), shade(@theme_selected_bg_color, 0.82));
  border: 1px solid shade(@theme_selected_bg_color, 0.62);
  color: @theme_selected_fg_color;
  text-shadow: 0 1px alpha(black, 0.25);
  box-shadow: inset 0 1px alpha(white, 0.35);
}
button.sc-big-button.suggested-action:hover, .sc-go.suggested-action:hover {
  background-image: linear-gradient(to bottom, shade(@theme_selected_bg_color, 1.22), shade(@theme_selected_bg_color, 0.9));
}
button.sc-big-button.suggested-action label, .sc-go.suggested-action label { color: @theme_selected_fg_color; }
button.sc-big-button.destructive-action, .sc-go.destructive-action {
  background-image: linear-gradient(to bottom, #d9655a, #a8352b);
  border: 1px solid #7d241c;
  color: white;
  text-shadow: 0 1px alpha(black, 0.3);
}
button.sc-big-button.destructive-action label, .sc-go.destructive-action label { color: white; }
button.sc-remove {
  background-image: linear-gradient(to bottom, shade(@theme_bg_color, 1.06), shade(@theme_bg_color, 0.94));
  border: 1px solid alpha(@theme_fg_color, 0.28);
  border-radius: 4px;
}
)CSS";

struct Options {
  std::string show = "home";
  std::string confirm;
  std::string progress_id;
  double progress = -1;
  bool fresh = false;
  bool maximize = false;
};

Options parse(int* argc, char** argv) {
  Options opt;
  int out = 1;
  for (int i = 1; i < *argc; ++i) {
    std::string arg = argv[i];
    if (arg.rfind("--show=", 0) == 0) {
      opt.show = arg.substr(7);
    } else if (arg.rfind("--confirm=", 0) == 0) {
      opt.confirm = arg.substr(10);
    } else if (arg.rfind("--progress=", 0) == 0) {
      const std::string v = arg.substr(11);
      const auto colon = v.find(':');
      opt.progress_id = v.substr(0, colon);
      opt.progress = colon == std::string::npos ? 0.5 : std::atof(v.c_str() + colon + 1);
    } else if (arg == "--maximize") {
      opt.maximize = true;
    } else if (arg == "--fresh-state") {
      opt.fresh = true;
    } else {
      argv[out++] = argv[i];
    }
  }
  *argc = out;
  return opt;
}

std::string catalog_path() {
  if (const char* env = g_getenv("LCOS_SC_CATALOG")) {
    return env;
  }
  const std::string installed = std::string(LCOS_SC_DATADIR) + "/catalog.ini";
  if (g_file_test(installed.c_str(), G_FILE_TEST_EXISTS)) {
    return installed;
  }
  return std::string(LCOS_SC_SOURCE_DATADIR) + "/catalog.ini";
}

}  // namespace

int main(int argc, char* argv[]) {
  g_set_prgname("lcos-software-center");
  g_set_application_name("LCOS Software Center");
  if (g_getenv("GDK_BACKEND") == nullptr) {
    g_setenv("GDK_BACKEND", "x11", FALSE);
  }
  const Options opt = parse(&argc, argv);
  auto app = Gtk::Application::create("org.lunduke.LcosSoftwareCenter",
                                      Gio::APPLICATION_NON_UNIQUE);
  lcos::sc::Catalog catalog;
  lcos::sc::MockState state;
  const std::string state_path = lcos::sc::default_state_path();
  lcos::sc::MainWindow* window = nullptr;

  app->signal_activate().connect([&] {
    auto css = Gtk::CssProvider::create();
    css->load_from_data(kCss);
    Gtk::StyleContext::add_provider_for_screen(Gdk::Screen::get_default(), css,
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    std::string error;
    if (!catalog.load(catalog_path(), &error)) {
      Gtk::MessageDialog dialog("The software catalog could not be read.", false,
                                Gtk::MESSAGE_ERROR, Gtk::BUTTONS_CLOSE, true);
      dialog.set_secondary_text(error);
      dialog.run();
      return;
    }
    if (opt.fresh || !state.load(state_path, catalog)) {
      state.reset(catalog);
    }
    window = new lcos::sc::MainWindow(&catalog, &state, state_path);
    app->add_window(*window);
    window->signal_hide().connect([&] { delete window; window = nullptr; });
    if (opt.maximize) {
      window->maximize();
    }
    window->present();
    window->unset_focus();
    if (opt.show != "home") {
      window->navigate(opt.show);
    }
    if (!opt.confirm.empty() || !opt.progress_id.empty()) {
      Glib::signal_timeout().connect_once(
          [&] {
            if (window == nullptr) {
              return;
            }
            if (!opt.confirm.empty()) {
              window->begin_transaction(opt.confirm, !state.installed(opt.confirm));
            } else {
              window->begin_transaction(opt.progress_id, !state.installed(opt.progress_id),
                                        opt.progress);
            }
          },
          400);
    }
  });
  return app->run(argc, argv);
}
