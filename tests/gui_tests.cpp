// SPDX-License-Identifier: GPL-3.0-or-later
//
// Opens the window when a display is available and checks the apt log is
// monospace. Exits 77 when there is no display, after the CSS check, so
// `meson test` skips it on a headless build.

#include "catalog.hpp"
#include "helper_client.hpp"
#include "installed.hpp"
#include "main_window.hpp"
#include "safety.hpp"
#include "style.hpp"

#include <glib.h>
#include <glibmm/main.h>
#include <gtk/gtk.h>
#include <gtkmm/application.h>
#include <gtkmm/cssprovider.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>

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
  ::alarm(55);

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

    bool saw_protected_refusal = false;
    bool saw_install_confirm = false;
    auto dismiss_protected = Glib::signal_timeout().connect(
        [&] {
          GList* tops = gtk_window_list_toplevels();
          for (GList* item = tops; item != nullptr; item = item->next) {
            GtkWidget* top = GTK_WIDGET(item->data);
            if (!gtk_widget_get_visible(top)) {
              continue;
            }
            const char* title =
                GTK_IS_WINDOW(top) ? gtk_window_get_title(GTK_WINDOW(top)) : nullptr;
            if (title != nullptr && std::strcmp(title, "Install Software") == 0) {
              saw_install_confirm = true;
            }
            walk(top, [&](GtkWidget* widget) {
              if (!GTK_IS_LABEL(widget) || !gtk_widget_get_visible(widget)) {
                return;
              }
              const char* text = gtk_label_get_text(GTK_LABEL(widget));
              if (text != nullptr &&
                  std::strstr(text,
                              "LCOS Command Center is part of LCOS and cannot be installed here.") !=
                      nullptr) {
                saw_protected_refusal = true;
              }
            });
            if (GTK_IS_DIALOG(top) && (saw_protected_refusal || saw_install_confirm)) {
              gtk_dialog_response(GTK_DIALOG(top), GTK_RESPONSE_OK);
            }
          }
          g_list_free(tops);
          return !(saw_protected_refusal || saw_install_confirm);
        },
        50);
    window->begin_transaction("lcos-settings", true);
    dismiss_protected.disconnect();
    check(saw_protected_refusal, "protected --confirm refuses install of LCOS Command Center");
    check(!saw_install_confirm, "protected --confirm does not open Install Software");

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
    auto pump_ms = [](int ms) {
      const gint64 end = g_get_monotonic_time() + static_cast<gint64>(ms) * 1000;
      while (g_get_monotonic_time() < end) {
        while (g_main_context_pending(nullptr)) {
          g_main_context_iteration(nullptr, FALSE);
        }
        g_usleep(10000);
      }
    };
    if (search_entry != nullptr) {
      window->navigate("home");
      const size_t back_before = window->history().back_stack().size();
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

      Gtk::ListBox* sidebar = nullptr;
      walk(GTK_WIDGET(window->gobj()), [&](GtkWidget* widget) {
        if (GTK_IS_LIST_BOX(widget) &&
            gtk_style_context_has_class(gtk_widget_get_style_context(widget), "sc-sidebar")) {
          sidebar = Glib::wrap(GTK_LIST_BOX(widget));
        }
      });
      check(sidebar != nullptr, "sidebar list exists");
      if (sidebar != nullptr) {
        check(sidebar->get_selected_row() == nullptr, "search unselects Home in the sidebar");
      }
    }

    window->navigate("cat:system");
    while (g_main_context_pending(nullptr)) {
      g_main_context_iteration(nullptr, FALSE);
    }
    bool saw_thunar_tile = false;
    walk(GTK_WIDGET(window->gobj()), [&](GtkWidget* widget) {
      if (!GTK_IS_LABEL(widget)) {
        return;
      }
      const char* text = gtk_label_get_text(GTK_LABEL(widget));
      if (text != nullptr && std::strstr(text, "Thunar") != nullptr) {
        saw_thunar_tile = true;
      }
    });
    check(saw_thunar_tile, "system tools lists protected thunar");

    if (search_entry != nullptr) {
      gtk_entry_set_text(GTK_ENTRY(search_entry), "thunar");
      gtk_widget_activate(search_entry);
      pump_ms(400);
      bool saw_thunar_search = false;
      walk(GTK_WIDGET(window->gobj()), [&](GtkWidget* widget) {
        if (!GTK_IS_LABEL(widget) || !gtk_widget_is_visible(widget)) {
          return;
        }
        const char* text = gtk_label_get_text(GTK_LABEL(widget));
        if (text != nullptr && std::strstr(text, "Thunar") != nullptr) {
          saw_thunar_search = true;
        }
      });
      check(saw_thunar_search, "search finds protected thunar");
      gtk_entry_set_text(GTK_ENTRY(search_entry), "");
      pump_ms(350);
    }

    auto widget_origin = [](GtkWidget* widget, GtkWidget* relative, int* x, int* y, int* w,
                            int* h) {
      if (widget == nullptr || relative == nullptr || !gtk_widget_get_mapped(widget)) {
        return false;
      }
      GtkAllocation alloc;
      gtk_widget_get_allocation(widget, &alloc);
      if (!gtk_widget_translate_coordinates(widget, relative, 0, 0, x, y)) {
        return false;
      }
      *w = alloc.width;
      *h = alloc.height;
      return true;
    };
    auto find_visible = [&](GtkWidget* root, const std::function<bool(GtkWidget*)>& pred) {
      GtkWidget* found = nullptr;
      walk(root, [&](GtkWidget* widget) {
        if (found == nullptr && gtk_widget_get_visible(widget) && pred(widget)) {
          found = widget;
        }
      });
      return found;
    };
    auto check_detail_layout = [&](int width, int height, bool side_by_side) {
      window->resize(width, height);
      window->navigate("app:libreoffice");
      pump_ms(450);
      GtkWidget* root = GTK_WIDGET(window->gobj());
      GtkWidget* action = find_visible(root, [](GtkWidget* widget) {
        return GTK_IS_BUTTON(widget) &&
               gtk_style_context_has_class(gtk_widget_get_style_context(widget), "sc-big-button");
      });
      GtkWidget* title = find_visible(root, [](GtkWidget* widget) {
        if (!GTK_IS_LABEL(widget)) {
          return false;
        }
        const char* text = gtk_label_get_text(GTK_LABEL(widget));
        return text != nullptr && std::strcmp(text, "LibreOffice") == 0;
      });
      GtkWidget* details = find_visible(root, [](GtkWidget* widget) {
        if (!GTK_IS_LABEL(widget)) {
          return false;
        }
        const char* text = gtk_label_get_text(GTK_LABEL(widget));
        return text != nullptr && std::strcmp(text, "Details") == 0;
      });
      GtkWidget* gallery = find_visible(root, [](GtkWidget* widget) {
        if (!GTK_IS_LABEL(widget)) {
          return false;
        }
        const char* text = gtk_label_get_text(GTK_LABEL(widget));
        return text != nullptr && std::strcmp(text, "About LibreOffice") == 0;
      });
      int ax = 0, ay = 0, aw = 0, ah = 0;
      int tx = 0, ty = 0, tw = 0, th = 0;
      int dx = 0, dy = 0, dw = 0, dh = 0;
      int gx = 0, gy = 0, gw = 0, gh = 0;
      const bool have_action = widget_origin(action, root, &ax, &ay, &aw, &ah);
      const bool have_title = widget_origin(title, root, &tx, &ty, &tw, &th);
      const bool have_details = widget_origin(details, root, &dx, &dy, &dw, &dh);
      const bool have_gallery = widget_origin(gallery, root, &gx, &gy, &gw, &gh);
      const std::string size = std::to_string(width) + "x" + std::to_string(height);
      check(have_action, size + " detail page shows the action button");
      check(have_title, size + " detail page shows the LibreOffice title");
      check(have_details, size + " detail page shows Details");
      if (have_action) {
        check(ax >= 0 && ay >= 0 && ax + aw <= width + 2 && ay + ah <= height + 2,
              size + " keeps the action button inside the window");
      }
      if (side_by_side) {
        check(have_action && have_title && ax >= tx + tw, size + " puts Install to the right of the title");
        check(have_details && have_gallery && dx >= gx + gw,
              size + " puts Details beside the gallery");
      } else if (have_action && have_title) {
        check(ay >= ty + th, size + " stacks the action button under the title");
      }
    };
    check_detail_layout(1180, 740, true);
    check_detail_layout(1400, 800, true);
    check_detail_layout(800, 600, false);
    window->navigate("installed");
    while (g_main_context_pending(nullptr)) {
      g_main_context_iteration(nullptr, FALSE);
    }

    window->navigate("cat:internet");
    while (g_main_context_pending(nullptr)) {
      g_main_context_iteration(nullptr, FALSE);
    }
    GtkWidget* quick = nullptr;
    walk(GTK_WIDGET(window->gobj()), [&](GtkWidget* widget) {
      if (quick == nullptr && GTK_IS_BUTTON(widget) &&
          gtk_style_context_has_class(gtk_widget_get_style_context(widget), "sc-tile-action")) {
        quick = widget;
      }
    });
    check(quick != nullptr, "tiles have a hover Install button");
    if (quick != nullptr) {
      gtk_widget_show(quick);
      gtk_button_clicked(GTK_BUTTON(quick));
      while (g_main_context_pending(nullptr)) {
        g_main_context_iteration(nullptr, FALSE);
      }
      check(window->history().current().rfind("app:", 0) != 0,
            "hover Install does not open the detail page");
      bool saw_confirm = false;
      GList* tops = gtk_window_list_toplevels();
      for (GList* item = tops; item != nullptr; item = item->next) {
        const char* title = gtk_window_get_title(GTK_WINDOW(item->data));
        if (title != nullptr && std::strstr(title, "Install Software") != nullptr) {
          saw_confirm = true;
          gtk_widget_hide(GTK_WIDGET(item->data));
        }
      }
      g_list_free(tops);
      check(saw_confirm, "hover Install opens the install confirmation");
    }

    window->navigate("app:steam");
    while (g_main_context_pending(nullptr)) {
      g_main_context_iteration(nullptr, FALSE);
    }
    int steam_arrows = 0;
    walk(GTK_WIDGET(window->gobj()), [&](GtkWidget* widget) {
      if (!GTK_IS_BUTTON(widget) || !gtk_widget_get_visible(widget)) {
        return;
      }
      const char* tip = gtk_widget_get_tooltip_text(widget);
      if (tip != nullptr && (std::strstr(tip, "Previous screenshot") != nullptr ||
                             std::strstr(tip, "Next screenshot") != nullptr)) {
        ++steam_arrows;
      }
    });
    check(steam_arrows == 0, "single-screenshot steam gallery hides prev/next");

    window->navigate("app:gimp");
    while (g_main_context_pending(nullptr)) {
      g_main_context_iteration(nullptr, FALSE);
    }
    int gimp_arrows = 0;
    walk(GTK_WIDGET(window->gobj()), [&](GtkWidget* widget) {
      if (!GTK_IS_BUTTON(widget) || !gtk_widget_get_visible(widget)) {
        return;
      }
      const char* tip = gtk_widget_get_tooltip_text(widget);
      if (tip != nullptr && (std::strstr(tip, "Previous screenshot") != nullptr ||
                             std::strstr(tip, "Next screenshot") != nullptr)) {
        ++gimp_arrows;
      }
    });
    check(gimp_arrows >= 2, "multi-screenshot gimp gallery shows prev/next");
    int gallery_arrow_icons = 0;
    walk(GTK_WIDGET(window->gobj()), [&](GtkWidget* widget) {
      if (!GTK_IS_BUTTON(widget) || !gtk_widget_get_visible(widget)) {
        return;
      }
      const char* tip = gtk_widget_get_tooltip_text(widget);
      if (tip == nullptr || (std::strstr(tip, "Previous screenshot") == nullptr &&
                             std::strstr(tip, "Next screenshot") == nullptr)) {
        return;
      }
      GtkWidget* image = gtk_button_get_image(GTK_BUTTON(widget));
      if (image != nullptr && gtk_widget_get_visible(image)) {
        GtkAllocation alloc{};
        gtk_widget_get_allocation(image, &alloc);
        if (alloc.width >= 8 && alloc.height >= 8) {
          ++gallery_arrow_icons;
        }
      }
    });
    check(gallery_arrow_icons >= 2, "detail gallery prev/next buttons show arrow icons");

    window->navigate("app:sublime-text");
    while (g_main_context_pending(nullptr)) {
      g_main_context_iteration(nullptr, FALSE);
    }
    bool saw_flat_suite = false;
    bool saw_trailing = false;
    walk(GTK_WIDGET(window->gobj()), [&](GtkWidget* widget) {
      if (!GTK_IS_LABEL(widget)) {
        return;
      }
      const char* text = gtk_label_get_text(GTK_LABEL(widget));
      if (text == nullptr) {
        return;
      }
      if (std::strcmp(text, "apt/stable") == 0) {
        saw_flat_suite = true;
      }
      if (std::strstr(text, "apt/stable /") != nullptr) {
        saw_trailing = true;
      }
    });
    check(saw_flat_suite, "sublime text suite is apt/stable");
    check(!saw_trailing, "sublime text suite has no trailing slash");

    window->navigate("installed");
    while (g_main_context_pending(nullptr)) {
      g_main_context_iteration(nullptr, FALSE);
    }
    bool saw_remove = false;
    walk(GTK_WIDGET(window->gobj()), [&](GtkWidget* widget) {
      if (!GTK_IS_BUTTON(widget)) {
        return;
      }
      const char* label = gtk_button_get_label(GTK_BUTTON(widget));
      if (label != nullptr && std::strstr(label, "Remove") != nullptr) {
        saw_remove = true;
      }
    });
    check(saw_remove, "installed view has Remove buttons");
    bool saw_open = false;
    walk(GTK_WIDGET(window->gobj()), [&](GtkWidget* widget) {
      if (!GTK_IS_BUTTON(widget)) {
        return;
      }
      const char* label = gtk_button_get_label(GTK_BUTTON(widget));
      if (label != nullptr && std::strcmp(label, "Open") == 0) {
        saw_open = true;
      }
    });
    check(saw_open, "installed view has Open buttons for launchable apps");

    window->navigate("app:gimp");
    while (g_main_context_pending(nullptr)) {
      g_main_context_iteration(nullptr, FALSE);
    }
    GtkWidget* hero = nullptr;
    walk(GTK_WIDGET(window->gobj()), [&](GtkWidget* widget) {
      if (hero == nullptr && GTK_IS_EVENT_BOX(widget)) {
        const char* tip = gtk_widget_get_tooltip_text(widget);
        if (tip != nullptr && std::strstr(tip, "Click to enlarge") != nullptr) {
          hero = widget;
        }
      }
    });
    check(hero != nullptr, "gimp gallery hero can open the lightbox");
    if (hero != nullptr) {
      GtkAllocation alloc;
      gtk_widget_get_allocation(hero, &alloc);
      GdkEventButton ev{};
      ev.type = GDK_BUTTON_PRESS;
      ev.button = 1;
      ev.x = alloc.width / 2;
      ev.y = alloc.height / 2;
      gboolean handled = FALSE;
      g_signal_emit_by_name(hero, "button-press-event", &ev, &handled);
      while (g_main_context_pending(nullptr)) {
        g_main_context_iteration(nullptr, FALSE);
      }
      bool saw_lightbox = false;
      bool saw_caption = false;
      bool saw_prev = false;
      GList* tops = gtk_window_list_toplevels();
      for (GList* item = tops; item != nullptr; item = item->next) {
        const char* title = gtk_window_get_title(GTK_WINDOW(item->data));
        if (title != nullptr && std::strstr(title, "screenshot") != nullptr) {
          saw_lightbox = true;
          walk(GTK_WIDGET(item->data), [&](GtkWidget* widget) {
            if (GTK_IS_LABEL(widget)) {
              const char* text = gtk_label_get_text(GTK_LABEL(widget));
              if (text != nullptr && std::strstr(text, " / ") != nullptr) {
                saw_caption = true;
              }
            }
            if (GTK_IS_BUTTON(widget) && gtk_widget_get_visible(widget)) {
              const char* tip = gtk_widget_get_tooltip_text(widget);
              if (tip != nullptr && std::strstr(tip, "Previous screenshot") != nullptr) {
                saw_prev = true;
              }
            }
          });
          gtk_widget_hide(GTK_WIDGET(item->data));
        }
      }
      g_list_free(tops);
      check(saw_lightbox, "lightbox opens from the gallery");
      check(saw_caption, "lightbox caption shows N / M");
      check(saw_prev, "lightbox shows Previous for a multi-screenshot app");
    }

    // H3 regression: a 200+ char repository_fetch_error() wraps cleanly <= 720 px wide.
    {
      window->begin_transaction("gimp", true, 0.5);
      pump_ms(150);
      GtkWidget* tx_dlg = nullptr;
      GList* tops = gtk_window_list_toplevels();
      for (GList* item = tops; item != nullptr; item = item->next) {
        const char* t = gtk_window_get_title(GTK_WINDOW(item->data));
        if (t != nullptr && std::strstr(t, "Install Software") != nullptr &&
            gtk_widget_get_visible(GTK_WIDGET(item->data))) {
          tx_dlg = GTK_WIDGET(item->data);
          break;
        }
      }
      g_list_free(tops);
      check(tx_dlg != nullptr, "H3: install progress preview dialog is visible");
      if (tx_dlg != nullptr) {
        GtkWidget* step_lbl = nullptr;
        walk(tx_dlg, [&](GtkWidget* widget) {
          if (step_lbl == nullptr && GTK_IS_LABEL(widget)) {
            const char* txt = gtk_label_get_text(GTK_LABEL(widget));
            if (txt != nullptr && std::strstr(txt, "Step ") != nullptr) {
              step_lbl = widget;
            }
          }
        });
        check(step_lbl != nullptr, "H3: found step_label in transaction dialog");
        if (step_lbl != nullptr) {
          const std::string long_apt =
              "Err:1 http://deb.devuan.org/merged excalibur-backports InRelease\n"
              "  502  Bad Gateway [IP: 192.0.2.1 80]\n"
              "E: Failed to fetch http://deb.devuan.org/merged/dists/excalibur-backports/InRelease  "
              "502  Bad Gateway [IP: 192.0.2.1 80]\n"
              "E: Some index files failed to download. They have been ignored, or old ones used instead.\n";
          const std::string err = lcos::sc::hide_base_codename(
              lcos::sc::repository_fetch_error(long_apt) +
              " Details: http://deb.devuan.org/merged/dists/backports/InRelease returned 502 Bad Gateway "
              "while refreshing software package lists over the configured network connection.");
          char* escaped = g_markup_escape_text(err.c_str(), -1);
          const std::string markup = std::string("<b>") + escaped + "</b>";
          g_free(escaped);
          gtk_label_set_markup(GTK_LABEL(step_lbl), markup.c_str());
          pump_ms(150);
          int min_w = 0;
          int nat_w = 0;
          gtk_widget_get_preferred_width(tx_dlg, &min_w, &nat_w);
          check(min_w <= 720, "H3: error dialog min width <= 720 px (got " + std::to_string(min_w) + ")");
          check(nat_w <= 720, "H3: error dialog nat width <= 720 px (got " + std::to_string(nat_w) + ")");
        }
        gtk_dialog_response(GTK_DIALOG(tx_dlg), GTK_RESPONSE_CANCEL);
        pump_ms(100);
      }
    }

    window->hide();
    delete window;

    // M1 regression: sanitize_helper_line strips embedded NULs and normalizes invalid UTF-8
    // so GTK text buffers and Pango markup never emit Gtk-CRITICALs.
    {
      const std::string hostile(
          "ERROR bad-utf8 \xff\xfe\x80\0embedded-nul <tag> & ok",
          sizeof("ERROR bad-utf8 \xff\xfe\x80\0embedded-nul <tag> & ok") - 1);
      const std::string clean = lcos::sc::sanitize_helper_line(hostile);
      check(clean.find('\0') == std::string::npos, "M1: sanitize_helper_line strips NUL bytes");
      check(g_utf8_validate(clean.data(), static_cast<gssize>(clean.size()), nullptr) != FALSE,
            "M1: sanitize_helper_line returns valid UTF-8");
      check(clean.find("embedded-nul") != std::string::npos,
            "M1: sanitize_helper_line preserves text after NUL");
      const lcos::sc::HelperLine parsed = lcos::sc::parse_helper_line(clean);
      check(parsed.kind == lcos::sc::HelperLineKind::Error, "M1: parsed hostile line as Error");
      char* escaped = g_markup_escape_text(parsed.text.c_str(), -1);
      const std::string markup = std::string("<b>") + escaped + "</b>";
      g_free(escaped);
      GtkWidget* lbl = gtk_label_new(nullptr);
      gtk_label_set_markup(GTK_LABEL(lbl), markup.c_str());
      const char* rendered = gtk_label_get_text(GTK_LABEL(lbl));
      check(rendered != nullptr && std::strstr(rendered, "bad-utf8") != nullptr,
            "M1: sanitized error renders in GtkLabel markup");
      g_object_ref_sink(lbl);
      g_object_unref(lbl);
    }

    // L4 regression: destroying MainWindow while a transaction dialog is open
    // hides and deletes the dialog (0 leaked visible dialogs, 0 ASan UAF/double-free).
    {
      auto* mid_tx = new lcos::sc::MainWindow(&catalog, &state);
      app->add_window(*mid_tx);
      mid_tx->present();
      mid_tx->begin_transaction("gimp", true, 0.4);
      pump_ms(120);
      int open_before = 0;
      {
        GList* tops = gtk_window_list_toplevels();
        for (GList* item = tops; item != nullptr; item = item->next) {
          const char* t = gtk_window_get_title(GTK_WINDOW(item->data));
          if (t != nullptr && std::strstr(t, "Install Software") != nullptr &&
              gtk_widget_get_visible(GTK_WIDGET(item->data))) {
            ++open_before;
          }
        }
        g_list_free(tops);
      }
      check(open_before == 1, "L4: transaction dialog visible before MainWindow destroy");
      mid_tx->hide();
      delete mid_tx;
      pump_ms(150);
      int open_after = 0;
      {
        GList* tops = gtk_window_list_toplevels();
        for (GList* item = tops; item != nullptr; item = item->next) {
          const char* t = gtk_window_get_title(GTK_WINDOW(item->data));
          if (t != nullptr && std::strstr(t, "Install Software") != nullptr &&
              gtk_widget_get_visible(GTK_WIDGET(item->data))) {
            ++open_after;
          }
        }
        g_list_free(tops);
      }
      check(open_after == 0, "L4: 0 leaked visible dialogs after MainWindow destroy");
    }

    // H2 regression: destroying a MainWindow within <1200 ms while the GLib main
    // loop continues past the 1200 ms warm_catalog() timer must not UAF.
    {
      auto* short_lived = new lcos::sc::MainWindow(&catalog, &state);
      app->add_window(*short_lived);
      short_lived->present();
      pump_ms(80);
      short_lived->hide();
      delete short_lived;
      pump_ms(1350);
      check(true, "H2: short-lived MainWindow destroyed <1200ms survived warm_catalog timer");
    }

    app->quit();
  });
  const int code = app->run(argc, argv);
  if (failures != 0) {
    return 1;
  }
  return code;
}
