// SPDX-License-Identifier: GPL-3.0-or-later
//
// Opens the window when a display is available and checks the apt log is
// monospace. Exits 77 when there is no display, after the CSS check, so
// `meson test` skips it on a headless build.

#include "catalog.hpp"
#include "installed.hpp"
#include "main_window.hpp"
#include "style.hpp"

#include <glib.h>
#include <gtk/gtk.h>
#include <gtkmm/application.h>
#include <gtkmm/cssprovider.h>
#include <gtkmm/label.h>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <unistd.h>

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
  }
}

void walk(GtkWidget* widget, const std::function<void(GtkWidget*)>& fn) {
  if (widget == nullptr) {
    return;
  }
  fn(widget);
  if (GTK_IS_CONTAINER(widget)) {
    GList* children = gtk_container_get_children(GTK_CONTAINER(widget));
    for (GList* item = children; item != nullptr; item = item->next) {
      walk(GTK_WIDGET(item->data), fn);
    }
    g_list_free(children);
  }
}

}  // namespace

int main(int argc, char** argv) {
  const std::string css = lcos::sc::kCss;
  check(css.find("textview.sc-log") != std::string::npos, "log css class");
  check(css.find("font-family: monospace") != std::string::npos, "log css is monospace");
  if (failures != 0) {
    return 1;
  }
  if (g_getenv("DISPLAY") == nullptr && g_getenv("WAYLAND_DISPLAY") == nullptr) {
    std::printf("skip: no display\n");
    return 77;
  }
  if (g_getenv("GDK_BACKEND") == nullptr) {
    g_setenv("GDK_BACKEND", "x11", FALSE);
  }
  // A set DISPLAY is not enough: package builds export one they cannot open.
  if (!gtk_init_check(&argc, &argv)) {
    std::printf("skip: cannot open display\n");
    return 77;
  }
  // Don't hang a package build if the window never comes up.
  std::signal(SIGALRM, [](int) { ::_exit(1); });
  ::alarm(45);

  auto app = Gtk::Application::create("org.lunduke.LcosSoftwareCenter.GuiTest",
                                      Gio::APPLICATION_NON_UNIQUE);
  app->signal_activate().connect([&] {
    auto provider = Gtk::CssProvider::create();
    provider->load_from_data(css);
    Gtk::StyleContext::add_provider_for_screen(Gdk::Screen::get_default(), provider,
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    lcos::sc::Catalog catalog;
    std::string error;
    const std::string path = std::string(LCOS_SC_SOURCE_DATADIR) + "/catalog.ini";
    check(catalog.load(path, &error), "catalog loads in the gui test");
    lcos::sc::InstalledIndex state;
    state.refresh(catalog);
    auto* window = new lcos::sc::MainWindow(&catalog, &state);
    app->add_window(*window);
    window->present();

    bool saw_count = false;
    bool saw_mock = false;
    walk(GTK_WIDGET(window->gobj()), [&](GtkWidget* widget) {
      if (!GTK_IS_LABEL(widget)) {
        return;
      }
      const char* text = gtk_label_get_text(GTK_LABEL(widget));
      if (text == nullptr) {
        return;
      }
      if (std::strstr(text, "programs in the LCOS catalog") != nullptr) {
        saw_count = true;
      }
      if (std::strstr(text, "Mockup") != nullptr) {
        saw_mock = true;
      }
    });
    check(saw_count, "status bar counts programs");
    check(!saw_mock, "status bar does not say Mockup");

    window->begin_transaction("libreoffice", true, 0.4);
    bool saw_log = false;
    bool mono = false;
    GList* toplevels = gtk_window_list_toplevels();
    for (GList* item = toplevels; item != nullptr; item = item->next) {
      walk(GTK_WIDGET(item->data), [&](GtkWidget* widget) {
        if (!GTK_IS_TEXT_VIEW(widget)) {
          return;
        }
        saw_log = true;
        GtkStyleContext* context = gtk_widget_get_style_context(widget);
        check(gtk_style_context_has_class(context, "sc-log"), "log has sc-log");
        check(gtk_style_context_has_class(context, "monospace"), "log has monospace class");
        gtk_widget_realize(widget);
        PangoContext* pango = gtk_widget_get_pango_context(widget);
        PangoFontDescription* font = pango_context_get_font_description(pango);
        const char* family = font != nullptr ? pango_font_description_get_family(font) : nullptr;
        std::string name = family != nullptr ? family : "";
        for (char& c : name) {
          if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
          }
        }
        if (name.find("mono") != std::string::npos) {
          mono = true;
        } else {
          std::fprintf(stderr, "log font family: '%s'\n", family != nullptr ? family : "(null)");
        }
      });
    }
    g_list_free(toplevels);
    check(saw_log, "progress dialog has a log");
    check(mono, "progress log uses a monospace font");

    auto rss_kb = [] {
      FILE* status = std::fopen("/proc/self/status", "r");
      long kb = 0;
      if (status == nullptr) {
        return kb;
      }
      char line[256];
      while (std::fgets(line, sizeof line, status) != nullptr) {
        if (std::strncmp(line, "VmRSS:", 6) == 0) {
          std::sscanf(line + 6, "%ld", &kb);
        }
      }
      std::fclose(status);
      return kb;
    };
    auto widget_count = [](GtkWidget* root) {
      int n = 0;
      walk(root, [&](GtkWidget*) { ++n; });
      return n;
    };
    window->navigate("cat:office");
    window->navigate("app:libreoffice");
    window->navigate("home");
    while (g_main_context_pending(nullptr)) {
      g_main_context_iteration(nullptr, FALSE);
    }
    const long rss_before = rss_kb();
    const int widgets_before = widget_count(GTK_WIDGET(window->gobj()));
    for (int i = 0; i < 30; ++i) {
      window->navigate(i % 2 == 0 ? "cat:office" : "app:libreoffice");
    }
    window->navigate("home");
    while (g_main_context_pending(nullptr)) {
      g_main_context_iteration(nullptr, FALSE);
    }
    const long rss_after = rss_kb();
    const int widgets_after = widget_count(GTK_WIDGET(window->gobj()));
    std::fprintf(stderr, "navigation rss %ld -> %ld kB, widgets %d -> %d\n", rss_before, rss_after,
                 widgets_before, widgets_after);
    check(widgets_after <= widgets_before + 5, "revisiting cached pages does not grow widgets");
    check(rss_after < rss_before + 8192, "memory stays flat over 30 navigations");

    bool tile_focus = false;
    walk(GTK_WIDGET(window->gobj()), [&](GtkWidget* widget) {
      if (GTK_IS_BUTTON(widget) && gtk_widget_get_can_focus(widget) &&
          gtk_style_context_has_class(gtk_widget_get_style_context(widget), "sc-tile")) {
        tile_focus = true;
      }
    });
    check(tile_focus, "app tiles are keyboard-focusable");

    GtkWidget* search_entry = nullptr;
    walk(GTK_WIDGET(window->gobj()), [&](GtkWidget* widget) {
      if (GTK_IS_SEARCH_ENTRY(widget) ||
          (GTK_IS_ENTRY(widget) && gtk_entry_get_placeholder_text(GTK_ENTRY(widget)) != nullptr &&
           std::strstr(gtk_entry_get_placeholder_text(GTK_ENTRY(widget)), "Search") != nullptr)) {
        search_entry = widget;
      }
    });
    check(search_entry != nullptr, "toolbar has a search entry");
    if (search_entry != nullptr) {
      window->navigate("home");
      const size_t back_before = window->history().back_stack().size();
      auto pump_ms = [](int ms) {
        const gint64 end = g_get_monotonic_time() + static_cast<gint64>(ms) * 1000;
        while (g_get_monotonic_time() < end) {
          while (g_main_context_pending(nullptr)) {
            g_main_context_iteration(nullptr, FALSE);
          }
          g_usleep(10000);
        }
      };
      gtk_entry_set_text(GTK_ENTRY(search_entry), "c");
      pump_ms(350);
      gtk_entry_set_text(GTK_ENTRY(search_entry), "cm");
      pump_ms(350);
      gtk_entry_set_text(GTK_ENTRY(search_entry), "cmatrix");
      pump_ms(350);
      check(window->history().current().rfind("search:", 0) == 0, "typing search opens a search page");
      check(window->history().back_stack().size() == back_before + 1,
            "search typing records Back history only once");
      int visible_tiles = 0;
      int hidden_tiles = 0;
      walk(GTK_WIDGET(window->gobj()), [&](GtkWidget* widget) {
        if (!GTK_IS_BUTTON(widget) ||
            !gtk_style_context_has_class(gtk_widget_get_style_context(widget), "sc-tile")) {
          return;
        }
        if (gtk_widget_is_visible(widget)) {
          ++visible_tiles;
        } else {
          ++hidden_tiles;
        }
      });
      check(visible_tiles >= 1 && visible_tiles < 8, "search hides tiles that do not match");
      check(hidden_tiles > 0, "non-matching search tiles stay hidden after show_all");
    }

    window->hide();
    delete window;
    app->quit();
  });
  const int code = app->run(argc, argv);
  if (failures != 0) {
    return 1;
  }
  return code;
}
