// SPDX-License-Identifier: GPL-3.0-or-later
//
// LCOS Software Center. Usage:
//   lcos-software-center [--show=home|installed|cat:<id>|app:<id>]
//                        [--confirm=<id>] [--progress=<id>:<0..1>]
//                        [--fresh-state] [--maximize]
// --show, --confirm and --progress are for screenshots. --progress draws
// the progress dialog without calling pkexec. --fresh-state is accepted
// and ignored: installed programs are read from dpkg.

#include "catalog.hpp"
#include "installed.hpp"
#include "main_window.hpp"
#include "safety.hpp"
#include "style.hpp"

#include <glib.h>
#include <glibmm/main.h>
#include <gtkmm/application.h>
#include <gtkmm/cssprovider.h>
#include <gtkmm/messagedialog.h>

#include <string>

namespace {


struct Options {
  std::string show = "home";
  std::string confirm;
  std::string progress_id;
  double progress = -1;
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
      double fraction = 0.5;
      if (colon != std::string::npos) {
        lcos::sc::parse_c_double(v.substr(colon + 1), &fraction);
      }
      opt.progress = fraction;
    } else if (arg == "--maximize") {
      opt.maximize = true;
    } else if (arg == "--fresh-state") {
      // Installed programs are read from dpkg. Kept so screenshot.sh still runs.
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
  g_set_application_name("Software Install-inator");
  if (g_getenv("GDK_BACKEND") == nullptr) {
    g_setenv("GDK_BACKEND", "x11", FALSE);
  }
  const Options opt = parse(&argc, argv);
  auto app = Gtk::Application::create("org.lunduke.LcosSoftwareCenter",
                                      Gio::APPLICATION_NON_UNIQUE);
  lcos::sc::Catalog catalog;
  lcos::sc::InstalledIndex state;
  lcos::sc::MainWindow* window = nullptr;

  app->signal_activate().connect([&] {
    auto css = Gtk::CssProvider::create();
    css->load_from_data(std::string(lcos::sc::kCss));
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
    state.refresh(catalog);
    window = new lcos::sc::MainWindow(&catalog, &state);
    app->add_window(*window);
    window->signal_hide().connect([&] { delete window; window = nullptr; });
    if (opt.maximize) {
      window->maximize();
    }
    window->present();
    window->unset_focus();
    if (opt.confirm.empty() && opt.progress_id.empty()) {
      window->offer_repair(true);
    }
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
