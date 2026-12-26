// SPDX-License-Identifier: GPL-3.0-or-later

#include "main_window.hpp"

#include "aptcache.hpp"
#include "aptinfo.hpp"
#include "aptrate.hpp"
#include "helper_client.hpp"
#include "media.hpp"
#include "plan.hpp"
#include "safety.hpp"
#include "widgets.hpp"

#include <giomm/desktopappinfo.h>

#include <glibmm/spawn.h>

#include <glibmm/main.h>
#include <glibmm/markup.h>
#include <gdkmm/rectangle.h>
#include <gdkmm/screen.h>
#include <gtkmm/aboutdialog.h>
#include <gtkmm/button.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/container.h>
#include <gtkmm/dialog.h>
#include <gtkmm/eventbox.h>
#include <gtkmm/expander.h>
#include <gtkmm/flowbox.h>
#include <gtkmm/frame.h>
#include <gtkmm/grid.h>
#include <gtkmm/icontheme.h>
#include <gtkmm/image.h>
#include <gtkmm/menu.h>
#include <gtkmm/menuitem.h>
#include <gtkmm/messagedialog.h>
#include <gtkmm/overlay.h>
#include <gtkmm/stack.h>
#include <gtkmm/progressbar.h>
#include <gtkmm/separator.h>
#include <gtkmm/separatormenuitem.h>
#include <gtkmm/separatortoolitem.h>
#include <gtkmm/spinner.h>
#include <gtkmm/textview.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/viewport.h>
#include <gtkmm/toolitem.h>

#include <gdk/gdkkeysyms.h>
#include <glib.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <set>

namespace lcos {
namespace sc {
namespace {

std::string esc(const std::string& text) { return Glib::Markup::escape_text(text); }

Gtk::Label* label(const std::string& markup, const char* css = nullptr, float xalign = 0.0f) {
  auto* l = Gtk::manage(new Gtk::Label());
  l->set_markup(markup);
  l->set_xalign(xalign);
  if (css != nullptr) {
    l->get_style_context()->add_class(css);
  }
  return l;
}

Gtk::Image* icon(const std::string& name, int px) { return make_ui_icon(name, px); }

class AdaptiveBox : public Gtk::Box {
 public:
  explicit AdaptiveBox(int threshold)
      : Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 18), threshold_(threshold) {
    set_hexpand(true);
  }

 protected:
  void get_preferred_width_vfunc(int& minimum_width, int& natural_width) const override {
    // Report the stacked width as the minimum so a wide horizontal row cannot
    // keep the window from shrinking to 800 px. The natural width stays the
    // side-by-side size used on a large window.
    minimum_width = 0;
    natural_width = 0;
    int visible = 0;
    for (const Gtk::Widget* child : get_children()) {
      if (child == nullptr || !child->get_visible()) {
        continue;
      }
      int child_min = 0;
      int child_nat = 0;
      child->get_preferred_width(child_min, child_nat);
      minimum_width = std::max(minimum_width, child_min);
      natural_width += child_nat;
      ++visible;
    }
    if (visible > 1) {
      natural_width += get_spacing() * (visible - 1);
    }
  }

  // The detail page can stay as wide as its side-by-side natural size even
  // after the window shrinks, because the viewport clips the overflow. Use
  // the visible scrolled area so a narrow window still stacks.
  int visible_width(int allocation_width) const {
    int available = allocation_width;
    for (const Gtk::Widget* parent = get_parent(); parent != nullptr;
         parent = parent->get_parent()) {
      if (dynamic_cast<const Gtk::Viewport*>(parent) == nullptr &&
          dynamic_cast<const Gtk::ScrolledWindow*>(parent) == nullptr) {
        continue;
      }
      const int parent_width = parent->get_allocated_width();
      if (parent_width > 0) {
        available = available > 0 ? std::min(available, parent_width) : parent_width;
      }
    }
    return available;
  }

  void on_size_allocate(Gtk::Allocation& allocation) override {
    const int width = visible_width(allocation.get_width());
    const bool narrow = width > 0 && width < threshold_;
    const auto orient = narrow ? Gtk::ORIENTATION_VERTICAL : Gtk::ORIENTATION_HORIZONTAL;
    if (get_orientation() != orient) {
      set_orientation(orient);
      set_spacing(narrow ? 12 : 18);
      // Orientation changes during allocation leave the parent with the old
      // height, which paints the Install button over the gallery. Ask for a
      // fresh layout on the next cycle.
      if (!resize_idle_.connected()) {
        resize_idle_ = Glib::signal_idle().connect([this] {
          queue_resize();
          return false;
        });
      }
    }
    Gtk::Box::on_size_allocate(allocation);
  }

  ~AdaptiveBox() override { resize_idle_.disconnect(); }

 private:
  int threshold_;
  sigc::connection resize_idle_;
};

Gtk::Widget* section_title(const std::string& text) {
  auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 4));
  box->pack_start(*label("<b>" + esc(text) + "</b>", "sc-section"), false, false);
  auto* sep = Gtk::manage(new Gtk::Separator());
  box->pack_start(*sep, false, false);
  box->set_margin_top(18);
  box->set_margin_bottom(10);
  return box;
}

std::string cache_key_for(const std::string& key) {
  return is_search_key(key) ? "search" : key;
}

// Preferred Software Center size on a screen with room for it.
constexpr int kDefaultWidth = 1180;
constexpr int kDefaultHeight = 740;
// Title bar and borders the window manager adds around the window. The work
// area has to hold them too, or the bottom of the window ends up below the
// screen edge at 1366x768 under the 26px top panel (LCOS#188). 34 covers the
// xfwm4 Default theme (29 + 5) and the LCOS Clearlooks themes (24 + 4), and
// still leaves the full 740 on a 1280x800 screen with the panel (774 - 34).
constexpr int kFrameAllowanceWidth = 10;
constexpr int kFrameAllowanceHeight = 34;

// Starting size: the preferred size, shrunk to fit the primary monitor's
// usable work area minus the window frame. Never grows past the preferred
// size, and never goes below a floor so a bogus work area cannot collapse it.
void fit_default_size(Gtk::Window& window) {
  int width = kDefaultWidth;
  int height = kDefaultHeight;
  auto screen = window.get_screen();
  if (!screen) {
    screen = Gdk::Screen::get_default();
  }
  if (screen) {
    const Gdk::Rectangle work = screen->get_monitor_workarea(screen->get_primary_monitor());
    if (work.get_width() > 0 && work.get_height() > 0) {
      width = std::min(width, std::max(480, work.get_width() - kFrameAllowanceWidth));
      height = std::min(height, std::max(360, work.get_height() - kFrameAllowanceHeight));
    }
  }
  window.set_default_size(width, height);
}

}  // namespace

MainWindow::MainWindow(Catalog* catalog, InstalledIndex* state)
    : catalog_(catalog), state_(state) {
  set_title("Software Install-inator");
  set_icon_name("org.lunduke.LcosSoftwareCenter");
  fit_default_size(*this);
  add(root_);
  root_.pack_start(*build_menu(), false, false);
  root_.pack_start(*build_toolbar(), false, false);

  auto* split = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 0));
  split->pack_start(*build_sidebar(), false, false);
  split->pack_start(*Gtk::manage(new Gtk::Separator(Gtk::ORIENTATION_VERTICAL)), false, false);
  content_.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
  content_.set_propagate_natural_width(false);
  content_.set_min_content_width(160);
  content_.set_min_content_height(80);
  content_.get_style_context()->add_class("sc-content");
  split->pack_start(content_, true, true);
  root_.pack_start(*split, true, true);

  auto* status = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
  status->get_style_context()->add_class("sc-statusbar");
  status_left_.set_xalign(0);
  status_left_.set_ellipsize(Pango::ELLIPSIZE_END);
  status->pack_start(status_left_, true, true);
  root_.pack_start(*Gtk::manage(new Gtk::Separator()), false, false);
  root_.pack_start(*status, false, false);
  busy_ = std::make_shared<Operation>();
  busy_->closed = true;
  apt_done_.connect([this] {
    if (ui_alive_ && ui_alive_->load()) {
      drain_apt_results();
    }
  });
  worker_.set_notify([this, alive = ui_alive_] {
    if (alive && alive->load()) {
      apt_done_.emit();
    }
  });
  show_all_children();
  navigate("home");
}

MainWindow::~MainWindow() {
  if (ui_alive_) {
    ui_alive_->store(false);
  }
  warm_timer_.disconnect();
  search_debounce_.disconnect();
  stop_featured_timer();
  if (busy_) {
    busy_->closed = true;
    busy_->running = false;
    busy_->pulse.disconnect();
    Gtk::Dialog* open_dialog = busy_->dialog;
    busy_->dialog = nullptr;
    if (busy_->client) {
      busy_->client->cancel();
    }
    busy_.reset();
    if (open_dialog != nullptr) {
      open_dialog->hide();
      delete open_dialog;
    }
  }
  worker_.shutdown();
  for (auto& entry : pages_) {
    delete entry.second;
  }
  pages_.clear();
}

bool MainWindow::allow_close() {
  if (busy_ && busy_->running && !busy_->can_cancel) {
    Gtk::MessageDialog dialog(*this, "A package change is still running", false, Gtk::MESSAGE_INFO,
                              Gtk::BUTTONS_OK, true);
    dialog.set_secondary_text(
        "Packages are being unpacked, so this window can't close until that finishes.");
    dialog.run();
    return false;
  }
  if (busy_ && busy_->running && busy_->client) {
    busy_->client->cancel();
  }
  return true;
}

bool MainWindow::on_delete_event(GdkEventAny* event) {
  if (!allow_close()) {
    return true;
  }
  return Gtk::ApplicationWindow::on_delete_event(event);
}

bool MainWindow::on_key_press_event(GdkEventKey* event) {
  if (event != nullptr && (event->state & GDK_CONTROL_MASK) != 0 &&
      (event->keyval == GDK_KEY_f || event->keyval == GDK_KEY_F)) {
    if (search_ != nullptr) {
      search_->grab_focus();
    }
    return true;
  }
  if (event != nullptr && (event->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK)) == 0) {
    int dx = 0;
    int dy = 0;
    if (event->keyval == GDK_KEY_Left) {
      dx = -1;
    } else if (event->keyval == GDK_KEY_Right) {
      dx = 1;
    } else if (event->keyval == GDK_KEY_Up) {
      dy = -1;
    } else if (event->keyval == GDK_KEY_Down) {
      dy = 1;
    }
    if ((dx != 0 || dy != 0) && move_grid_focus(dx, dy)) {
      return true;
    }
  }
  return Gtk::ApplicationWindow::on_key_press_event(event);
}

bool MainWindow::move_grid_focus(int dx, int dy) {
  Gtk::Widget* focus = get_focus();
  if (focus == nullptr) {
    return false;
  }
  Gtk::Widget* child = focus;
  Gtk::FlowBox* flow = nullptr;
  while (child != nullptr) {
    if (auto* candidate = dynamic_cast<Gtk::FlowBox*>(child->get_parent())) {
      flow = candidate;
      break;
    }
    child = child->get_parent();
  }
  if (flow == nullptr || child == nullptr) {
    return false;
  }
  std::vector<Gtk::Widget*> visible;
  Gtk::Widget* current_child = nullptr;
  for (auto* item : flow->get_children()) {
    if (!item->get_visible()) {
      continue;
    }
    if (item == child || item->is_ancestor(*focus) || focus->is_ancestor(*item)) {
      current_child = item;
    }
    visible.push_back(item);
  }
  if (visible.empty()) {
    return false;
  }
  int index = 0;
  for (size_t i = 0; i < visible.size(); ++i) {
    if (visible[i] == current_child) {
      index = static_cast<int>(i);
      break;
    }
  }
  int cols = 1;
  const int flow_w = flow->get_allocated_width();
  const int child_w = visible.front()->get_allocated_width();
  if (flow_w > 0 && child_w > 0) {
    cols = std::max(1, flow_w / std::max(child_w, 1));
  }
  int next = index + dx + dy * cols;
  if (next < 0) {
    next = 0;
  }
  if (next >= static_cast<int>(visible.size())) {
    next = static_cast<int>(visible.size()) - 1;
  }
  if (auto* bin = dynamic_cast<Gtk::Bin*>(visible[static_cast<size_t>(next)])) {
    if (Gtk::Widget* inner = bin->get_child()) {
      Gtk::Widget* tile = inner;
      if (auto* overlay = dynamic_cast<Gtk::Overlay*>(inner)) {
        if (Gtk::Widget* main = overlay->get_child()) {
          tile = main;
        }
      }
      tile->grab_focus();
      return true;
    }
  }
  visible[static_cast<size_t>(next)]->grab_focus();
  return true;
}

Gtk::MenuBar* MainWindow::build_menu() {
  auto* bar = Gtk::manage(new Gtk::MenuBar());
  auto add_menu = [bar](const char* title) {
    auto* item = Gtk::manage(new Gtk::MenuItem(title, true));
    auto* menu = Gtk::manage(new Gtk::Menu());
    item->set_submenu(*menu);
    bar->append(*item);
    return menu;
  };
  auto add_item = [](Gtk::Menu* menu, const char* title, std::function<void()> fn) {
    auto* item = Gtk::manage(new Gtk::MenuItem(title, true));
    item->signal_activate().connect(fn);
    menu->append(*item);
  };
  auto* file = add_menu("_File");
  add_item(file, "_Refresh", [this] { start_list_refresh(); });
  file->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
  add_item(file, "_Quit", [this] {
    if (allow_close()) {
      hide();
    }
  });
  auto* edit = add_menu("_Edit");
  add_item(edit, "_Find…", [this] { search_->grab_focus(); });
  auto* view = add_menu("_View");
  add_item(view, "_Home", [this] { navigate("home"); });
  add_item(view, "_Installed Software", [this] { navigate("installed"); });
  view->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
  for (const auto& cat : catalog_->categories()) {
    const std::string key = "cat:" + cat.id;
    add_item(view, cat.name.c_str(), [this, key] { navigate(key); });
  }
  auto* software = add_menu("_Software");
  add_item(software, "_Repair Package Setup…", [this] { offer_repair(false); });
  add_item(software, "Software _Sources…", [this] {
    Gtk::Dialog dialog("Software Sources", *this, true);
    dialog.add_button("_Close", Gtk::RESPONSE_CLOSE);
    dialog.set_default_size(560, 560);
    auto* area = dialog.get_content_area();
    auto* body = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
    body->set_margin_top(12);
    body->set_margin_bottom(8);
    body->set_margin_start(14);
    body->set_margin_end(14);
    auto* intro = label("Devuan archive and LCOS archive (always on)");
    intro->set_line_wrap(true);
    body->pack_start(*intro, false, false);
    auto* scroll = Gtk::manage(new Gtk::ScrolledWindow());
    scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    scroll->set_min_content_height(400);
    auto* list = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 4));
    auto add_line = [list](const std::string& text) {
      auto* line = label(esc(text));
      line->set_line_wrap(true);
      line->set_xalign(0);
      list->pack_start(*line, false, false);
    };
    for (const auto& repo : catalog_->repos()) {
      std::string line = repo.name;
      if (repo.preconfigured) {
        line += " (set up on LCOS)";
      } else {
        line += " (added when you install a program from it)";
      }
      add_line(line);
    }
    add_line("Valve Steam repository (added by Valve's steam_latest.deb)");
    scroll->add(*list);
    body->pack_start(*scroll, true, true);
    auto* foot = label("Installing or removing a program asks for your password and runs apt.",
                       "dim-label");
    foot->set_line_wrap(true);
    body->pack_start(*foot, false, false);
    area->pack_start(*body, true, true);
    dialog.show_all();
    dialog.run();
  });
  add_item(software, "Open _Synaptic (Advanced)…", [this] {
    const char* found = nullptr;
    for (const char* bin : {"/usr/bin/synaptic-pkexec", "/usr/bin/synaptic"}) {
      if (g_file_test(bin, G_FILE_TEST_IS_EXECUTABLE)) {
        found = bin;
        break;
      }
    }
    if (found == nullptr) {
      Gtk::MessageDialog dialog(*this, "Synaptic is not installed", false, Gtk::MESSAGE_INFO,
                                Gtk::BUTTONS_CLOSE, true);
      dialog.set_secondary_text(
          "Synaptic is the advanced package tool. You can add it from System Tools, then open "
          "it from the menu.");
      dialog.run();
      return;
    }
    try {
      Glib::spawn_async("", std::vector<std::string>{found}, Glib::SPAWN_SEARCH_PATH);
    } catch (const Glib::Error& ex) {
      Gtk::MessageDialog dialog(*this, "Synaptic could not be opened", false, Gtk::MESSAGE_ERROR,
                                Gtk::BUTTONS_CLOSE, true);
      dialog.set_secondary_text(ex.what());
      dialog.run();
    }
  });
  auto* help = add_menu("_Help");
  add_item(help, "_About Software Install-inator", [this] {
    Gtk::AboutDialog about;
    about.set_transient_for(*this);
    about.set_program_name("Software Install-inator");
    about.set_version(LCOS_SC_VERSION);
    about.set_logo_icon_name("org.lunduke.LcosSoftwareCenter");
    about.set_comments("Add and remove software for the Lunduke Computer Operating System.");
    about.set_license_type(Gtk::LICENSE_GPL_3_0);
    about.set_website("https://lunduke.com/lcos.html");
    about.run();
  });
  return bar;
}

Gtk::Toolbar* MainWindow::build_toolbar() {
  auto* bar = Gtk::manage(new Gtk::Toolbar());
  bar->set_toolbar_style(Gtk::TOOLBAR_BOTH_HORIZ);
  bar->get_style_context()->add_class(GTK_STYLE_CLASS_PRIMARY_TOOLBAR);
  auto add = [bar](const char* icon_name, const char* text, bool important) {
    auto* button = Gtk::manage(new Gtk::ToolButton());
    auto* image = make_ui_icon(icon_name, 24);
    image->show();
    button->set_icon_widget(*image);
    button->set_label(text);
    button->set_is_important(important);
    button->set_use_underline(true);
    bar->append(*button);
    return button;
  };
  back_button_ = add("go-previous", "_Back", true);
  back_button_->set_tooltip_text("Back");
  back_button_->signal_clicked().connect([this] { go_back(); });
  forward_button_ = add("go-next", "Forward", false);
  forward_button_->set_tooltip_text("Forward");
  forward_button_->signal_clicked().connect([this] { go_forward(); });
  bar->append(*Gtk::manage(new Gtk::SeparatorToolItem()));
  add("go-home", "Home", true)->signal_clicked().connect([this] { navigate("home"); });
  add("emblem-default", "Installed", true)->signal_clicked().connect([this] {
    navigate("installed");
  });
  auto* spacer = Gtk::manage(new Gtk::SeparatorToolItem());
  spacer->set_draw(false);
  spacer->set_expand(true);
  bar->append(*spacer);
  auto* item = Gtk::manage(new Gtk::ToolItem());
  search_ = Gtk::manage(new Gtk::SearchEntry());
  search_->set_placeholder_text("Search software");
  search_->set_width_chars(16);
  search_->set_valign(Gtk::ALIGN_CENTER);
  search_->signal_activate().connect([this] {
    search_debounce_.disconnect();
    apply_search_typed();
  });
  search_->signal_search_changed().connect([this] {
    search_debounce_.disconnect();
    search_debounce_ = Glib::signal_timeout().connect(
        [this] {
          apply_search_typed();
          return false;
        },
        250);
  });
  item->add(*search_);
  item->set_margin_end(6);
  bar->append(*item);
  return bar;
}

void MainWindow::apply_search_typed() {
  const std::string text = search_->get_text();
  history_.search_typed(text);
  const std::string key = history_.current().empty() ? "home" : history_.current();
  navigate(key, false);
}

Gtk::Widget* MainWindow::build_sidebar() {
  auto* scroller = Gtk::manage(new Gtk::ScrolledWindow());
  scroller->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
  scroller->set_size_request(160, -1);
  sidebar_list_ = Gtk::manage(new Gtk::ListBox());
  sidebar_list_->get_style_context()->add_class("sc-sidebar");
  sidebar_list_->set_selection_mode(Gtk::SELECTION_SINGLE);
  auto add_row = [this](const std::string& key, const std::string& icon_name,
                        const std::string& text, int count) {
    auto* row = Gtk::manage(new Gtk::ListBoxRow());
    auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 9));
    box->set_margin_start(12);
    box->set_margin_end(12);
    box->set_margin_top(5);
    box->set_margin_bottom(5);
    box->pack_start(*icon(icon_name, 24), false, false);
    box->pack_start(*label(esc(text)), true, true);
    if (count >= 0) {
      auto* badge = label("<small>" + std::to_string(count) + "</small>", "sc-count", 1.0f);
      box->pack_end(*badge, false, false);
    }
    row->add(*box);
    sidebar_list_->append(*row);
    row_keys_[row] = key;
  };
  auto add_header = [this](const std::string& text) {
    auto* row = Gtk::manage(new Gtk::ListBoxRow());
    row->set_selectable(false);
    row->set_activatable(false);
    auto* l = label("<small><b>" + esc(text) + "</b></small>", "sc-sidebar-heading");
    l->set_margin_start(14);
    l->set_margin_top(14);
    l->set_margin_bottom(4);
    row->add(*l);
    sidebar_list_->append(*row);
  };
  add_header("INSTALL-INATOR");
  add_row("home", "go-home", "Home", -1);
  add_row("installed", "emblem-default", "Installed", -1);
  add_header("CATEGORIES");
  for (const auto& cat : catalog_->categories()) {
    add_row("cat:" + cat.id, cat.icon, cat.name,
            static_cast<int>(catalog_->in_category(cat.id).size()));
  }
  sidebar_list_->signal_row_selected().connect([this](Gtk::ListBoxRow* row) {
    if (syncing_ || row == nullptr) {
      return;
    }
    auto it = row_keys_.find(row);
    if (it != row_keys_.end() && it->second != current_) {
      navigate(it->second);
    }
  });
  scroller->add(*sidebar_list_);
  return scroller;
}

void MainWindow::sync_sidebar(const std::string& key) {
  syncing_ = true;
  std::string target = key;
  if (key.rfind("app:", 0) == 0) {
    const App* app = catalog_->find(key.substr(4));
    target = app != nullptr ? "cat:" + app->category : "";
  }
  Gtk::ListBoxRow* found = nullptr;
  for (const auto& entry : row_keys_) {
    if (entry.second == target) {
      found = entry.first;
    }
  }
  if (found != nullptr) {
    sidebar_list_->select_row(*found);
  } else {
    sidebar_list_->unselect_all();
  }
  syncing_ = false;
}

void MainWindow::show_page(Gtk::Widget* frame) {
  if (auto* bin_child = content_.get_child()) {
    auto* viewport = dynamic_cast<Gtk::Viewport*>(bin_child);
    Gtk::Widget* previous = viewport != nullptr ? viewport->get_child() : bin_child;
    if (previous != nullptr && previous != frame) {
      if (viewport != nullptr) {
        viewport->remove();
      } else {
        content_.remove();
      }
    }
    if (previous != frame) {
      if (viewport != nullptr) {
        viewport->add(*frame);
      } else {
        content_.add(*frame);
      }
    }
  } else {
    content_.add(*frame);
  }
  content_.get_vadjustment()->set_value(0);
  content_.get_hadjustment()->set_value(0);
  content_.show_all();
  // show_all() would otherwise reveal gallery arrows that hid themselves.
  std::function<void(Gtk::Widget*)> rehide = [&](Gtk::Widget* widget) {
    if (widget == nullptr) {
      return;
    }
    if (widget->get_no_show_all()) {
      widget->hide();
    }
    if (auto* container = dynamic_cast<Gtk::Container*>(widget)) {
      for (auto* child : container->get_children()) {
        rehide(child);
      }
    }
  };
  rehide(frame);
}

Gtk::Widget* MainWindow::ensure_page(const std::string& key) {
  const std::string cache_key = cache_key_for(key);
  const auto found = pages_.find(cache_key);
  if (found != pages_.end()) {
    return found->second;
  }
  Gtk::Widget* page = nullptr;
  if (cache_key == "home") {
    page = build_home();
  } else if (cache_key == "installed") {
    page = build_installed();
  } else if (cache_key.rfind("cat:", 0) == 0) {
    page = build_category(cache_key.substr(4));
  } else if (cache_key.rfind("app:", 0) == 0) {
    page = build_detail(cache_key.substr(4));
  } else if (cache_key == "search") {
    page = build_search();
  } else {
    page = build_home();
  }
  auto* frame = new Gtk::Box(Gtk::ORIENTATION_VERTICAL);
  frame->get_style_context()->add_class("sc-page");
  frame->pack_start(*page, false, false);
  pages_[cache_key] = frame;
  return frame;
}

void MainWindow::drop_page(const std::string& key) {
  const std::string cache_key = cache_key_for(key);
  auto it = pages_.find(cache_key);
  if (it == pages_.end()) {
    return;
  }
  Gtk::Widget* frame = it->second;
  if (auto* bin_child = content_.get_child()) {
    auto* viewport = dynamic_cast<Gtk::Viewport*>(bin_child);
    Gtk::Widget* previous = viewport != nullptr ? viewport->get_child() : bin_child;
    if (previous == frame) {
      if (viewport != nullptr) {
        viewport->remove();
      } else {
        content_.remove();
      }
    }
  }
  pages_.erase(it);
  page_tiles_.erase(cache_key);
  details_.erase(cache_key);
  if (cache_key == "home") {
    banner_slot_ = nullptr;
    banner_stack_ = nullptr;
    banner_hover_ = nullptr;
  }
  delete frame;
}

void MainWindow::navigate(const std::string& key, bool record) {
  banner_slot_ = nullptr;
  history_.navigate(key, record);
  current_ = history_.current();
  ++detail_gen_;
  Gtk::Widget* frame = ensure_page(current_);
  show_page(frame);
  // show_all() in show_page() would otherwise reveal tiles the filter hid.
  if (is_search_key(current_)) {
    apply_search_filter(current_.substr(7));
  }
  if (current_ == "home") {
    banner_slot_ = nullptr;
    // The home page keeps its banner slot as the second child of the page box.
    if (auto* page = dynamic_cast<Gtk::Box*>(dynamic_cast<Gtk::Box*>(frame)->get_children().front())) {
      for (auto* child : page->get_children()) {
        if (child->get_style_context()->has_class("sc-banner-slot")) {
          banner_slot_ = dynamic_cast<Gtk::Box*>(child);
        }
      }
    }
    if (banner_slot_ != nullptr) {
      show_featured(featured_index_);
    }
    if (!warmed_) {
      warmed_ = true;
      // Let the first user-visible page finish its own apt query before
      // background warming starts, so warming cannot starve that query.
      warm_timer_.disconnect();
      warm_timer_ = Glib::signal_timeout().connect(
          [this, alive = ui_alive_] {
            if (alive && alive->load()) {
              warm_catalog();
            }
            return false;
          },
          1200);
    }
  }
  if (current_.rfind("app:", 0) == 0) {
    request_detail_facts(current_.substr(4));
  }
  sync_sidebar(current_);
  back_button_->set_sensitive(history_.can_back());
  forward_button_->set_sensitive(history_.can_forward());
  update_status();
}

void MainWindow::go_back() {
  if (!history_.can_back()) {
    return;
  }
  history_.back();
  navigate(history_.current(), false);
}

void MainWindow::go_forward() {
  if (!history_.can_forward()) {
    return;
  }
  history_.forward();
  navigate(history_.current(), false);
}

void MainWindow::update_status() {
  int available = 0;
  int installed = 0;
  for (const auto& app : catalog_->apps()) {
    if (is_protected(app)) {
      continue;
    }
    ++available;
    if (state_->installed(app.id)) {
      ++installed;
    }
  }
  std::string text = std::to_string(available) +
                     (available == 1 ? " program in the LCOS catalog  ·  " : " programs in the LCOS catalog  ·  ") +
                     std::to_string(installed) + " installed";
  if (!active_tx_.empty()) {
    const App* app = catalog_->find(active_tx_);
    text += "  ·  ";
    text += app != nullptr ? app->name : active_tx_;
    text += busy_ && busy_->running ? " in progress" : " waiting";
  }
  if (!queue_.empty()) {
    text += "  ·  " + std::to_string(queue_.size()) + " queued";
  }
  status_left_.set_text(text);
}

Gtk::Widget* MainWindow::build_page_header(const std::string& icon_name,
                                           const std::string& title,
                                           const std::string& subtitle) {
  auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 14));
  box->pack_start(*icon(icon_name, 48), false, false);
  auto* text = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
  text->set_valign(Gtk::ALIGN_CENTER);
  text->pack_start(*label("<span size='x-large' weight='bold'>" + esc(title) + "</span>"),
                   false, false);
  auto* sub = label(esc(subtitle), "dim-label");
  sub->set_line_wrap(true);
  sub->set_width_chars(18);
  sub->set_max_width_chars(72);
  sub->set_hexpand(true);
  text->pack_start(*sub, false, false);
  box->pack_start(*text, true, true);
  box->set_margin_bottom(4);
  return box;
}

MainWindow::ShownFacts MainWindow::catalog_facts(const App& app) const {
  ShownFacts shown;
  shown.version = app.version;
  shown.disk_kb = app.installed_kb;
  shown.download_bytes = app.download_bytes;
  if (state_->installed(app.id)) {
    if (state_->disk_kb(app) > 0) {
      shown.disk_kb = state_->disk_kb(app);
    }
    if (!state_->version(app).empty()) {
      shown.version = state_->version(app);
    }
  }
  return shown;
}

MainWindow::ShownFacts MainWindow::merge_live(ShownFacts shown, const Candidate& live,
                                              const TransactionSize& totals) const {
  if (!live.version.empty()) {
    shown.version = live.version;
  }
  if (totals.known) {
    if (totals.download_bytes > 0) {
      shown.download_bytes = static_cast<long>(totals.download_bytes);
    }
    if (!totals.disk_freed && totals.disk_bytes > 0) {
      shown.disk_kb = static_cast<long>(totals.disk_bytes / 1024);
    }
  } else {
    if (live.installed_kb > 0) {
      shown.disk_kb = live.installed_kb;
    }
    if (live.download_bytes > 0) {
      shown.download_bytes = live.download_bytes;
    }
  }
  return shown;
}

std::string MainWindow::size_line_text(const App& app, const ShownFacts& facts, bool installed) const {
  (void)app;
  if (installed) {
    return "Installed  ·  uses " + format_size_kb(facts.disk_kb);
  }
  if (facts.download_bytes > 0) {
    return format_size_kb(facts.download_bytes / 1024) + " download";
  }
  return format_size_kb(facts.disk_kb) + " on disk";
}

Gtk::Widget* MainWindow::build_action_button(const App& app, bool big) {
  const bool installed = state_->installed(app.id);
  auto* button = Gtk::manage(new Gtk::Button());
  auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
  box->set_halign(Gtk::ALIGN_CENTER);
  std::string text;
  std::string icon_name;
  const bool queued = queue_.contains(app.id);
  const bool active = active_tx_ == app.id;
  if (is_protected(app)) {
    text = "Part of LCOS";
    icon_name = "changes-prevent";
    button->set_sensitive(false);
    button->set_tooltip_text(app.note);
  } else if (queued) {
    text = "Queued";
    icon_name = "content-loading-symbolic";
    button->set_sensitive(false);
    button->set_tooltip_text("This change is waiting for the current one to finish.");
  } else if (active) {
    text = installed ? "Removing…" : "Installing…";
    icon_name = "content-loading-symbolic";
    button->set_sensitive(false);
  } else if (installed) {
    text = "Remove…";
    icon_name = "list-remove";
    button->get_style_context()->add_class("destructive-action");
    button->get_style_context()->add_class("sc-go");
    const std::string id = app.id;
    button->signal_clicked().connect([this, id, button] {
      button->set_sensitive(false);
      begin_transaction(id, false);
      if (!queue_.contains(id) && active_tx_ != id) {
        button->set_sensitive(true);
      }
    });
  } else {
    text = "Install";
    icon_name = "list-add";
    button->get_style_context()->add_class("suggested-action");
    button->get_style_context()->add_class("sc-go");
    const std::string id = app.id;
    button->signal_clicked().connect([this, id, button] {
      button->set_sensitive(false);
      begin_transaction(id, true);
      if (!queue_.contains(id) && active_tx_ != id) {
        button->set_sensitive(true);
      }
    });
  }
  box->pack_start(*icon(icon_name, big ? 16 : 16), false, false);
  auto* l = Gtk::manage(new Gtk::Label());
  l->set_markup(big ? "<span size='large' weight='bold'>" + text + "</span>" : text);
  box->pack_start(*l, false, false);
  button->add(*box);
  if (big) {
    button->set_size_request(176, 44);
    button->get_style_context()->add_class("sc-big-button");
  }
  action_buttons_[app.id].push_back(button);
  return button;
}

Gtk::Button* MainWindow::build_quick_button(const App& app) {
  auto* button = Gtk::manage(new Gtk::Button());
  button->get_style_context()->add_class("sc-tile-action");
  button->set_can_focus(true);
  refresh_quick_button(button, app);
  return button;
}

void MainWindow::refresh_quick_button(Gtk::Button* button, const App& app) {
  if (button == nullptr) {
    return;
  }
  const bool installed = state_->installed(app.id);
  const bool queued = queue_.contains(app.id);
  const bool active = active_tx_ == app.id;
  button->set_sensitive(true);
  if (is_protected(app)) {
    button->set_label("Part of LCOS");
    button->set_sensitive(false);
  } else if (queued) {
    button->set_label("Queued");
    button->set_sensitive(false);
  } else if (active) {
    button->set_label(installed ? "Removing…" : "Installing…");
    button->set_sensitive(false);
  } else if (installed) {
    button->set_label("Open");
    const std::string id = app.id;
    // Replace previous handlers by resetting the button label only; the
    // click handler is attached once in build_tile.
    (void)id;
  } else {
    button->set_label("Install");
  }
}

bool MainWindow::can_launch(const App& app) const {
  std::vector<std::string> ids = app.icons;
  ids.push_back(app.id);
  for (const auto& pkg : app.packages) {
    ids.push_back(pkg);
  }
  for (const auto& name : ids) {
    if (Gio::DesktopAppInfo::create(name + ".desktop")) {
      return true;
    }
  }
  return false;
}

void MainWindow::launch_app(const App& app) {
  std::vector<std::string> ids = app.icons;
  ids.push_back(app.id);
  for (const auto& pkg : app.packages) {
    ids.push_back(pkg);
  }
  for (const auto& name : ids) {
    auto info = Gio::DesktopAppInfo::create(name + ".desktop");
    if (!info) {
      continue;
    }
    try {
      info->launch(std::vector<Glib::RefPtr<Gio::File>>{});
      return;
    } catch (const Glib::Error&) {
    }
  }
  navigate("app:" + app.id);
}

Gtk::Widget* MainWindow::build_tile(const App& app, const std::string& page_key) {
  auto* overlay = Gtk::manage(new Gtk::Overlay());
  overlay->get_style_context()->add_class("sc-tile-wrap");
  auto* button = Gtk::manage(new Gtk::Button());
  button->set_relief(Gtk::RELIEF_NONE);
  button->get_style_context()->add_class("sc-tile");
  button->set_tooltip_text(app.summary);
  button->set_can_focus(true);
  auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 4));
  box->set_margin_top(12);
  box->set_margin_bottom(8);
  box->set_margin_start(6);
  box->set_margin_end(6);
  box->pack_start(*make_app_icon(app, 64), false, false, 4);
  auto* name = label("<b>" + esc(app.name) + "</b>", nullptr, 0.5f);
  name->set_ellipsize(Pango::ELLIPSIZE_END);
  name->set_max_width_chars(20);
  box->pack_start(*name, false, false);
  auto* summary = label("<small>" + esc(app.summary) + "</small>", "dim-label", 0.5f);
  summary->set_justify(Gtk::JUSTIFY_CENTER);
  summary->set_line_wrap(true);
  summary->set_lines(2);
  summary->set_ellipsize(Pango::ELLIPSIZE_END);
  summary->set_max_width_chars(24);
  summary->set_width_chars(24);
  summary->set_size_request(-1, 30);
  summary->set_valign(Gtk::ALIGN_START);
  box->pack_start(*summary, false, false);
  auto* foot = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 4));
  foot->set_halign(Gtk::ALIGN_CENTER);
  foot->set_margin_top(4);
  box->pack_start(*foot, false, false);
  button->add(*box);
  button->set_size_request(168, 182);
  const std::string id = app.id;
  auto ignore_tile_click = std::make_shared<bool>(false);
  button->signal_clicked().connect([this, id, ignore_tile_click] {
    if (*ignore_tile_click) {
      *ignore_tile_click = false;
      return;
    }
    navigate("app:" + id);
  });
  overlay->add(*button);

  auto* quick = build_quick_button(app);
  quick->set_halign(Gtk::ALIGN_END);
  quick->set_valign(Gtk::ALIGN_START);
  quick->set_margin_top(8);
  quick->set_margin_end(8);
  quick->set_no_show_all(true);
  quick->hide();
  overlay->add_overlay(*quick);
  auto show_quick = [quick](GdkEventCrossing*) {
    quick->show();
    return false;
  };
  auto hide_quick = [quick, overlay](GdkEventCrossing* event) {
    if (event != nullptr && event->detail == GDK_NOTIFY_INFERIOR) {
      return false;
    }
    if (quick->has_focus()) {
      return false;
    }
    // The Install chip sits on the overlay, not inside the tile button.
    // Moving onto it must not hide it before the click is delivered.
    int px = 0;
    int py = 0;
    overlay->get_pointer(px, py);
    const Gtk::Allocation alloc = overlay->get_allocation();
    if (px >= 0 && py >= 0 && px < alloc.get_width() && py < alloc.get_height()) {
      return false;
    }
    quick->hide();
    return false;
  };
  overlay->signal_enter_notify_event().connect(show_quick);
  overlay->signal_leave_notify_event().connect(hide_quick);
  button->signal_enter_notify_event().connect(show_quick);
  button->signal_leave_notify_event().connect(hide_quick);
  button->signal_focus_in_event().connect([quick](GdkEventFocus*) {
    quick->show();
    return false;
  });
  auto hide_if_idle = [quick, overlay]() {
    if (quick->has_focus() || overlay->has_focus()) {
      return;
    }
    if (overlay->get_state_flags() & Gtk::STATE_FLAG_PRELIGHT) {
      return;
    }
    quick->hide();
  };
  button->signal_focus_out_event().connect([hide_if_idle](GdkEventFocus*) {
    hide_if_idle();
    return false;
  });
  quick->signal_focus_out_event().connect([hide_if_idle](GdkEventFocus*) {
    hide_if_idle();
    return false;
  });
  overlay->set_overlay_pass_through(*quick, false);
  auto activate_quick = [this, id, quick, ignore_tile_click] {
    *ignore_tile_click = true;
    const App* current = catalog_->find(id);
    if (current == nullptr || is_protected(*current)) {
      return;
    }
    if (state_->installed(id)) {
      launch_app(*current);
      return;
    }
    quick->set_sensitive(false);
    begin_transaction(id, true);
    if (!queue_.contains(id) && active_tx_ != id) {
      quick->set_sensitive(true);
    }
  };
  overlay->add_events(Gdk::BUTTON_PRESS_MASK);
  overlay->signal_button_press_event().connect(
      [quick, activate_quick](GdkEventButton* event) {
        if (event == nullptr || event->button != 1 || !quick->get_visible()) {
          return false;
        }
        const Gtk::Allocation alloc = quick->get_allocation();
        if (event->x >= alloc.get_x() && event->y >= alloc.get_y() &&
            event->x < alloc.get_x() + alloc.get_width() &&
            event->y < alloc.get_y() + alloc.get_height()) {
          activate_quick();
          return true;
        }
        return false;
      });
  quick->signal_button_press_event().connect([ignore_tile_click, quick](GdkEventButton*) {
    *ignore_tile_click = true;
    quick->show();
    return false;
  });
  quick->signal_clicked().connect([activate_quick] { activate_quick(); });

  TileBits bits;
  bits.app_id = app.id;
  bits.foot = foot;
  bits.quick = quick;
  page_tiles_[page_key].push_back(bits);
  return overlay;
}

void MainWindow::refresh_tile_badges() {
  for (auto& page : page_tiles_) {
    for (auto& tile : page.second) {
      if (tile.foot == nullptr) {
        continue;
      }
      const App* app = catalog_->find(tile.app_id);
      if (app == nullptr) {
        continue;
      }
      for (auto* child : tile.foot->get_children()) {
        tile.foot->remove(*child);
      }
      if (state_->installed(app->id)) {
        tile.foot->pack_start(*icon("emblem-default", 16), false, false);
        tile.foot->pack_start(*label("<small>Installed</small>", "sc-installed"), false, false);
      } else {
        auto* chip = label("<small>" + esc(source_short(*app)) + "</small>", "sc-chip", 0.5f);
        if (app->experimental) {
          chip->get_style_context()->add_class("sc-chip-alpha");
          chip->set_markup("<small>Alpha · " + esc(source_short(*app)) + "</small>");
        } else if (app->source != SourceType::Devuan) {
          chip->get_style_context()->add_class("sc-chip-vendor");
        }
        tile.foot->pack_start(*chip, false, false);
      }
      if (tile.quick != nullptr) {
        refresh_quick_button(tile.quick, *app);
      }
      tile.foot->show_all();
    }
  }
}

Gtk::Widget* MainWindow::build_grid(const std::vector<const App*>& apps, const std::string& page_key) {
  auto* flow = Gtk::manage(new Gtk::FlowBox());
  flow->set_selection_mode(Gtk::SELECTION_NONE);
  flow->set_homogeneous(true);
  flow->set_min_children_per_line(1);
  flow->set_max_children_per_line(8);
  flow->set_column_spacing(14);
  flow->set_row_spacing(14);
  flow->set_valign(Gtk::ALIGN_START);
  flow->set_can_focus(true);
  for (const App* app : apps) {
    flow->add(*build_tile(*app, page_key));
  }
  for (auto* child : flow->get_children()) {
    child->set_can_focus(true);
  }
  return flow;
}

void MainWindow::start_featured_timer() {
  if (featured_timer_.connected()) {
    return;
  }
  featured_timer_ = Glib::signal_timeout().connect(sigc::mem_fun(*this, &MainWindow::on_featured_tick),
                                                   1000);
}

void MainWindow::stop_featured_timer() { featured_timer_.disconnect(); }

bool MainWindow::on_featured_tick() {
  if (banner_slot_ == nullptr || current_ != "home") {
    return true;
  }
  if (featured_.tick()) {
    featured_crossfade_ = true;
    show_featured(featured_.index(), false);
    featured_crossfade_ = false;
  }
  return true;
}

void MainWindow::show_featured(int index, bool manual) {
  const auto& featured = catalog_->featured();
  if (featured.empty() || banner_slot_ == nullptr) {
    return;
  }
  featured_.set_count(static_cast<int>(featured.size()));
  if (manual) {
    featured_.manual_to(index);
  } else {
    featured_.jump_to(index);
  }
  featured_index_ = featured_.index();
  const App* app = catalog_->find(featured[featured_index_]);
  if (app == nullptr) {
    return;
  }
  if (banner_stack_ == nullptr || banner_stack_->get_parent() != banner_slot_) {
    for (auto* child : banner_slot_->get_children()) {
      banner_slot_->remove(*child);
      delete child;
    }
    banner_stack_ = Gtk::manage(new Gtk::Stack());
    banner_stack_->set_transition_type(Gtk::STACK_TRANSITION_TYPE_CROSSFADE);
    banner_stack_->set_transition_duration(650);
    banner_stack_->set_homogeneous(true);
    banner_slot_->pack_start(*banner_stack_, true, true);
    banner_face_ = 0;
  }
  const int next_face = featured_crossfade_ ? 1 - banner_face_ : banner_face_;
  const std::string face_name = next_face == 0 ? "face0" : "face1";
  if (Gtk::Widget* old = banner_stack_->get_child_by_name(face_name)) {
    banner_stack_->remove(*old);
    delete old;
  }
  auto* overlay = Gtk::manage(new Gtk::Overlay());
  auto* art = Gtk::manage(new BannerArt());
  const Accent accent = banner_accent(app->id);
  art->set_artwork(banner_path(app->id), accent.r, accent.g, accent.b);
  overlay->add(*art);
  auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 26));
  row->set_margin_start(34);
  row->set_margin_end(26);
  row->set_valign(Gtk::ALIGN_CENTER);
  row->pack_start(*make_app_icon(*app, 112), false, false);
  auto* text = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
  text->set_valign(Gtk::ALIGN_CENTER);
  text->pack_start(*label("<span size='small' weight='bold' letter_spacing='1500' "
                          "foreground='#ffffffbb'>FEATURED</span>"),
                   false, false);
  text->pack_start(*label("<span size='xx-large' weight='bold' foreground='#ffffff'>" +
                          esc(app->name) + "</span>"),
                   false, false);
  auto* tag = label("<span size='large' foreground='#ffffffdd'>" + esc(app->summary) + "</span>");
  tag->set_line_wrap(true);
  tag->set_width_chars(16);
  tag->set_max_width_chars(42);
  tag->set_hexpand(true);
  text->pack_start(*tag, false, false);
  auto* buttons = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
  buttons->set_margin_top(10);
  auto* more = Gtk::manage(new Gtk::Button("More Info"));
  const std::string id = app->id;
  more->signal_clicked().connect([this, id] { navigate("app:" + id); });
  buttons->pack_start(*build_action_button(*app, false), false, false);
  buttons->pack_start(*more, false, false);
  text->pack_start(*buttons, false, false);
  row->pack_start(*text, true, true);
  auto* nav = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 4));
  nav->set_valign(Gtk::ALIGN_END);
  nav->set_margin_bottom(4);
  auto* prev = Gtk::manage(new Gtk::Button());
  prev->set_image(*make_ui_icon("go-previous", 16));
  prev->set_always_show_image(true);
  if (Gtk::Widget* image = prev->get_image()) {
    image->set_no_show_all(false);
    image->show();
  }
  prev->signal_clicked().connect([this] { show_featured(featured_index_ - 1, true); });
  auto* next = Gtk::manage(new Gtk::Button());
  next->set_image(*make_ui_icon("go-next", 16));
  next->set_always_show_image(true);
  if (Gtk::Widget* image = next->get_image()) {
    image->set_no_show_all(false);
    image->show();
  }
  next->signal_clicked().connect([this] { show_featured(featured_index_ + 1, true); });
  std::string dots;
  for (int i = 0; i < static_cast<int>(featured.size()); ++i) {
    dots += i == featured_index_ ? "● " : "○ ";
  }
  nav->pack_start(*prev, false, false);
  nav->pack_start(*label("<span foreground='#ffffffcc'>" + dots + "</span>", nullptr, 0.5f),
                  false, false, 4);
  nav->pack_start(*next, false, false);
  nav->set_halign(Gtk::ALIGN_END);
  nav->set_valign(Gtk::ALIGN_END);
  nav->set_margin_end(10);
  nav->set_margin_bottom(8);
  overlay->add_overlay(*row);
  overlay->add_overlay(*nav);
  overlay->signal_enter_notify_event().connect([this](GdkEventCrossing*) {
    featured_.set_hover(true);
    return false;
  });
  overlay->signal_leave_notify_event().connect([this](GdkEventCrossing* event) {
    if (event != nullptr && event->detail == GDK_NOTIFY_INFERIOR) {
      return false;
    }
    featured_.set_hover(false);
    return false;
  });
  banner_hover_ = overlay;
  banner_stack_->add(*overlay, face_name);
  banner_stack_->set_visible_child(face_name);
  banner_face_ = next_face;
  banner_slot_->show_all();
  start_featured_timer();
}

Gtk::Widget* MainWindow::build_home() {
  page_tiles_["home"].clear();
  auto* page = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0));
  page->pack_start(*build_page_header("system-software-install", "Welcome to Software Install-inator",
                                      "Hand-picked software for LCOS. Click a program to "
                                      "learn more, then install it with one button."),
                   false, false);
  page->get_children().back()->set_margin_bottom(16);
  banner_slot_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL));
  banner_slot_->get_style_context()->add_class("sc-banner-slot");
  page->pack_start(*banner_slot_, false, false);
  show_featured(featured_index_);
  page->pack_start(*section_title("LCOS Picks"), false, false);
  std::vector<const App*> picks;
  for (const auto& id : catalog_->picks()) {
    if (const App* app = catalog_->find(id)) {
      picks.push_back(app);
    }
  }
  page->pack_start(*build_grid(picks, "home"), false, false);
  page->pack_start(*section_title("Games"), false, false);
  auto games = catalog_->in_category("games");
  games.erase(std::remove_if(games.begin(), games.end(),
                             [](const App* a) { return a->id == "steam"; }),
              games.end());
  if (games.size() > 8) {
    games.resize(8);
  }
  page->pack_start(*build_grid(games, "home"), false, false);
  refresh_tile_badges();
  return page;
}

Gtk::Widget* MainWindow::build_category(const std::string& id) {
  const std::string page_key = "cat:" + id;
  page_tiles_[page_key].clear();
  auto* page = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0));
  const Category* cat = catalog_->category(id);
  if (cat == nullptr) {
    return page;
  }
  const auto apps = catalog_->in_category(id);
  page->pack_start(*build_page_header(cat->icon, cat->name,
                                      cat->blurb + "  " + std::to_string(apps.size()) +
                                          (apps.size() == 1 ? " program." : " programs.")),
                   false, false);
  page->pack_start(*section_title("All " + cat->name + " Software"), false, false);
  page->pack_start(*build_grid(apps, page_key), false, false);
  refresh_tile_badges();
  return page;
}

Gtk::Widget* MainWindow::build_search() {
  page_tiles_["search"].clear();
  search_bits_ = SearchBits();
  auto* page = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0));
  auto* header = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 14));
  header->pack_start(*icon("edit-find", 48), false, false);
  auto* text = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
  text->set_valign(Gtk::ALIGN_CENTER);
  text->pack_start(*label("<span size='x-large' weight='bold'>Search results</span>"), false, false);
  search_bits_.subtitle = label("", "dim-label");
  search_bits_.subtitle->set_line_wrap(true);
  search_bits_.subtitle->set_width_chars(18);
  search_bits_.subtitle->set_max_width_chars(72);
  search_bits_.subtitle->set_hexpand(true);
  text->pack_start(*search_bits_.subtitle, false, false);
  header->pack_start(*text, true, true);
  header->set_margin_bottom(4);
  page->pack_start(*header, false, false);
  search_bits_.empty = label("No matches.");
  search_bits_.empty->set_margin_top(16);
  page->pack_start(*search_bits_.empty, false, false);
  search_bits_.matches_title = section_title("Matches");
  page->pack_start(*search_bits_.matches_title, false, false);
  std::vector<const App*> all;
  for (const auto& app : catalog_->apps()) {
    all.push_back(&app);
  }
  auto* flow = Gtk::manage(new Gtk::FlowBox());
  flow->set_selection_mode(Gtk::SELECTION_NONE);
  flow->set_homogeneous(true);
  flow->set_min_children_per_line(1);
  flow->set_max_children_per_line(8);
  flow->set_column_spacing(14);
  flow->set_row_spacing(14);
  flow->set_valign(Gtk::ALIGN_START);
  flow->set_can_focus(true);
  for (const App* app : all) {
    auto* tile = build_tile(*app, "search");
    flow->add(*tile);
    search_bits_.tiles[app->id] = tile->get_parent();
  }
  for (auto* child : flow->get_children()) {
    child->set_can_focus(true);
  }
  search_bits_.flow = flow;
  page->pack_start(*flow, false, false);
  refresh_tile_badges();
  return page;
}

void MainWindow::apply_search_filter(const std::string& text) {
  if (search_bits_.flow == nullptr) {
    return;
  }
  const auto apps = catalog_->search(text);
  std::set<std::string> match;
  for (const App* app : apps) {
    match.insert(app->id);
  }
  for (auto& entry : search_bits_.tiles) {
    if (entry.second != nullptr) {
      entry.second->set_visible(match.count(entry.first) != 0);
    }
  }
  if (search_bits_.subtitle != nullptr) {
    search_bits_.subtitle->set_text(apps.empty() ? "No matches for “" + text + "”"
                                                 : std::to_string(apps.size()) +
                                                       (apps.size() == 1 ? " program matches “" : " programs match “") +
                                                       text + "”");
  }
  if (search_bits_.empty != nullptr) {
    search_bits_.empty->set_visible(apps.empty());
  }
  if (search_bits_.matches_title != nullptr) {
    search_bits_.matches_title->set_visible(!apps.empty());
  }
  search_bits_.flow->set_visible(!apps.empty());
}

Gtk::Widget* MainWindow::build_detail(const std::string& id) {
  auto* page = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0));
  const App* app = catalog_->find(id);
  if (app == nullptr) {
    return page;
  }
  const bool installed = state_->installed(app->id);
  ShownFacts facts = catalog_facts(*app);
  Candidate cached_live;
  TransactionSize cached_size;
  const std::string pkg_key = apt_packages_key(app->packages);
  const bool have_live = !installed && apt_result_cache().lookup_candidate(pkg_key, &cached_live) &&
                         apt_result_cache().lookup_install(pkg_key, &cached_size);
  if (have_live) {
    facts = merge_live(facts, cached_live, cached_size);
  }
  DetailBits bits;
  bits.app_id = app->id;
  auto* card = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 20));
  card->get_style_context()->add_class("sc-card");
  card->pack_start(*make_app_icon(*app, 96), false, false);
  auto* text = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 4));
  text->set_valign(Gtk::ALIGN_CENTER);
  text->pack_start(*label("<span size='xx-large' weight='bold'>" + esc(app->name) + "</span>"),
                   false, false);
  auto* sum = label("<span size='large'>" + esc(app->summary) + "</span>");
  sum->set_line_wrap(true);
  sum->set_width_chars(18);
  sum->set_max_width_chars(48);
  sum->set_hexpand(true);
  text->pack_start(*sum, false, false);
  auto* chips = Gtk::manage(new Gtk::FlowBox());
  chips->set_selection_mode(Gtk::SELECTION_NONE);
  chips->set_min_children_per_line(1);
  chips->set_max_children_per_line(6);
  chips->set_column_spacing(6);
  chips->set_row_spacing(4);
  chips->set_margin_top(6);
  chips->set_hexpand(true);
  auto add_chip = [chips](const std::string& t, const char* extra) {
    auto* c = label("<small>" + esc(t) + "</small>", "sc-chip", 0.5f);
    if (extra != nullptr) {
      c->get_style_context()->add_class(extra);
    }
    chips->add(*c);
  };
  add_chip(source_short(*app), app->source == SourceType::Devuan ? nullptr : "sc-chip-vendor");
  if (app->experimental) {
    add_chip("Alpha", "sc-chip-alpha");
  }
  if (app->default_install) {
    add_chip("Ships with LCOS", nullptr);
  }
  const bool proprietary = app->license.find("Proprietary") == 0 ||
                           app->source == SourceType::VendorDeb;
  add_chip(proprietary ? "Proprietary" : "Free & open source", nullptr);
  text->pack_start(*chips, false, false);
  auto* action = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
  action->set_valign(Gtk::ALIGN_CENTER);
  action->pack_start(*build_action_button(*app, true), false, false);
  auto* size_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  size_row->set_halign(Gtk::ALIGN_CENTER);
  bits.spinner = Gtk::manage(new Gtk::Spinner());
  bits.spinner->set_size_request(16, 16);
  bits.spinner->set_tooltip_text("Checking apt for the current version and size");
  bits.size_line = label("<small>" + esc(size_line_text(*app, facts, installed)) + "</small>",
                         "dim-label", 0.5f);
  size_row->pack_start(*bits.spinner, false, false);
  size_row->pack_start(*bits.size_line, false, false);
  action->pack_start(*size_row, false, false);
  bits.action = action;
  // 800x600 leaves the page about 600 px wide, so the head stacks and keeps
  // Install on screen. The default 1180x740 window leaves about 980 px, so
  // Install stays on the right of the title, matching the approved mockup.
  auto* head = Gtk::manage(new AdaptiveBox(700));
  head->pack_start(*text, true, true);
  head->pack_start(*action, false, false);
  card->pack_start(*head, true, true);
  page->pack_start(*card, false, false);

  if (!app->note.empty()) {
    auto* note = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
    note->get_style_context()->add_class(app->experimental ? "sc-note-warn" : "sc-note");
    note->pack_start(*icon(app->experimental ? "dialog-warning" : "dialog-information", 24),
                     false, false);
    auto* l = label(esc(app->note));
    l->set_line_wrap(true);
    note->pack_start(*l, true, true);
    note->set_margin_top(12);
    page->pack_start(*note, false, false);
  }

  // Same visible-width split as the head: stack Details under the gallery at
  // 800x600, and keep Details beside the screenshots at 1180x740.
  auto* body = Gtk::manage(new AdaptiveBox(760));
  body->set_margin_top(18);
  auto* shot_col = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0));
  auto* shot_frame = Gtk::manage(new Gtk::Frame());
  shot_frame->set_shadow_type(Gtk::SHADOW_IN);
  const auto shots = list_screenshots(app->id);
  if (!shots.empty()) {
    shot_frame->add(*Gtk::manage(new ScreenshotGallery(app->name, shots)));
  } else {
    shot_frame->add(*Gtk::manage(new ScreenshotArt("No screenshot available for " + app->name)));
  }
  shot_col->pack_start(*shot_frame, false, false);
  shot_col->pack_start(*section_title("About " + app->name), false, false);
  auto* desc = label(esc(app->description));
  desc->set_line_wrap(true);
  desc->set_line_wrap_mode(Pango::WRAP_WORD);
  desc->set_width_chars(20);
  desc->set_max_width_chars(70);
  desc->set_hexpand(true);
  desc->set_selectable(true);
  shot_col->pack_start(*desc, false, false);
  body->pack_start(*shot_col, true, true);

  auto* info = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0));
  info->get_style_context()->add_class("sc-card");
  info->set_hexpand(true);
  info->set_size_request(180, -1);
  info->set_valign(Gtk::ALIGN_START);
  info->pack_start(*label("<b>Details</b>"), false, false);
  auto* grid = Gtk::manage(new Gtk::Grid());
  grid->set_row_spacing(7);
  grid->set_column_spacing(14);
  grid->set_margin_top(10);
  int row = 0;
  auto add = [&](const std::string& key, const std::string& value) -> Gtk::Label* {
    auto* k = label("<small>" + esc(key) + "</small>", "dim-label", 1.0f);
    k->set_valign(Gtk::ALIGN_START);
    auto* v = label("<small>" + esc(value) + "</small>");
    v->set_line_wrap(true);
    v->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
    v->set_max_width_chars(34);
    v->set_width_chars(22);
    v->set_hexpand(true);
    v->set_selectable(true);
    v->set_tooltip_text(value);
    grid->attach(*k, 0, row, 1, 1);
    grid->attach(*v, 1, row, 1, 1);
    ++row;
    return v;
  };
  bits.version = add("Version", facts.version.empty() ? "unknown" : facts.version);
  if (!installed) {
    bits.download = add("Download", facts.download_bytes > 0 ? format_size_kb(facts.download_bytes / 1024)
                                                             : "—");
  }
  bits.disk = add("Installed size", format_size_kb(facts.disk_kb));
  add("Source", source_short(*app));
  add("Origin", source_long(*app, *catalog_));
  add(app->packages.size() > 1 ? "Packages" : "Package", join(app->packages, ", "));
  if (app->source == SourceType::VendorRepo) {
    if (const Repo* repo = catalog_->repo(app->repo_id)) {
      add("Suite", format_repo_suite(*repo));
      add("Signed by", repo->signed_by);
    }
  }
  if (app->source == SourceType::VendorDeb) {
    add("File", app->deb_url.substr(app->deb_url.find_last_of('/') + 1));
    if (!app->foreign_arch.empty()) {
      add("Needs", app->foreign_arch + " (32-bit) libraries");
    }
  }
  add("License", app->license);
  add("Website", host_of(app->website));
  info->pack_start(*grid, false, false);
  if (!app->alt_method.empty()) {
    auto* alt = label("<small><b>Also available as</b>\n" +
                      esc(app->alt_method.substr(0, app->alt_method.find(':'))) +
                      " (portable, no apt)</small>");
    alt->set_margin_top(12);
    info->pack_start(*alt, false, false);
  }
  body->pack_start(*info, false, false);
  page->pack_start(*body, false, false);
  details_["app:" + id] = bits;
  apply_detail_facts(id, facts, !installed && !have_live);
  return page;
}

void MainWindow::apply_detail_facts(const std::string& app_id, const ShownFacts& facts, bool loading) {
  auto it = details_.find("app:" + app_id);
  if (it == details_.end()) {
    return;
  }
  const App* app = catalog_->find(app_id);
  if (app == nullptr) {
    return;
  }
  const bool installed = state_->installed(app_id);
  DetailBits& bits = it->second;
  if (bits.size_line != nullptr) {
    std::string line = size_line_text(*app, facts, installed);
    if (loading) {
      line += "  ·  checking apt…";
    }
    bits.size_line->set_markup("<small>" + esc(line) + "</small>");
  }
  if (bits.version != nullptr) {
    const std::string version = facts.version.empty() ? "unknown" : facts.version;
    bits.version->set_markup("<small>" + esc(version) + "</small>");
    bits.version->set_tooltip_text(version);
  }
  if (bits.download != nullptr) {
    const std::string down =
        facts.download_bytes > 0 ? format_size_kb(facts.download_bytes / 1024) : "—";
    bits.download->set_markup("<small>" + esc(down) + "</small>");
  }
  if (bits.disk != nullptr) {
    const std::string disk = format_size_kb(facts.disk_kb);
    bits.disk->set_markup("<small>" + esc(disk) + "</small>");
  }
  if (bits.spinner != nullptr) {
    if (loading) {
      bits.spinner->show();
      bits.spinner->start();
    } else {
      bits.spinner->stop();
      bits.spinner->hide();
    }
  }
}

void MainWindow::request_detail_facts(const std::string& app_id) {
  const App* app = catalog_->find(app_id);
  if (app == nullptr || state_->installed(app_id)) {
    apply_detail_facts(app_id, app != nullptr ? catalog_facts(*app) : ShownFacts(), false);
    return;
  }
  Candidate live;
  TransactionSize size;
  const std::string key = apt_packages_key(app->packages);
  if (apt_result_cache().lookup_candidate(key, &live) &&
      apt_result_cache().lookup_install(key, &size)) {
    apply_detail_facts(app_id, merge_live(catalog_facts(*app), live, size), false);
    return;
  }
  apply_detail_facts(app_id, catalog_facts(*app), true);
  worker_.request_facts(detail_gen_, app_id, app->packages, true);
}

void MainWindow::drain_apt_results() {
  if (!ui_alive_ || !ui_alive_->load()) {
    return;
  }
  AptJobResult result;
  while (worker_.pop_result(&result)) {
    if (result.kind == AptJobKind::Facts) {
      const App* app = catalog_->find(result.app_id);
      if (app == nullptr) {
        continue;
      }
      const ShownFacts facts = merge_live(catalog_facts(*app), result.candidate, result.size);
      // Warm jobs use gen 0. Apply them when that detail page is still open.
      if (current_ == "app:" + result.app_id &&
          (result.gen == 0 || result.gen == detail_gen_)) {
        apply_detail_facts(result.app_id, facts, false);
      }
      if (result.gen != 0 && result.gen != detail_gen_ && result.gen != confirm_gen_) {
        continue;
      }
      if (result.gen == confirm_gen_ && confirm_.app_id == result.app_id &&
          confirm_.size_label != nullptr) {
        std::string size_text =
            confirm_.install ? (facts.download_bytes > 0
                                    ? format_size_kb(facts.download_bytes / 1024) + " download, "
                                    : std::string()) +
                                   format_size_kb(facts.disk_kb) + " of disk space"
                             : format_size_kb(facts.disk_kb) + " will be freed";
        confirm_.size_label->set_markup("<small>" + esc(size_text) +
                                        ".  You will be asked for your password.</small>");
      }
    } else if (result.kind == AptJobKind::Autoremove) {
      if (result.gen != confirm_gen_ || confirm_.app_id != result.app_id ||
          confirm_.confirm == nullptr) {
        continue;
      }
      if (!result.extras.empty() && confirm_.cleanup == nullptr) {
        confirm_.cleanup = Gtk::manage(new Gtk::CheckButton(
            "Also remove unused packages: " + join(result.extras, ", ")));
        confirm_.cleanup->set_active(true);
        confirm_.cleanup->set_margin_top(6);
        if (auto* lab = dynamic_cast<Gtk::Label*>(confirm_.cleanup->get_child())) {
          lab->set_line_wrap(true);
          lab->set_width_chars(28);
          lab->set_max_width_chars(46);
        }
        confirm_.confirm->pack_start(*confirm_.cleanup, false, false);
        confirm_.confirm->show_all();
      }
    }
  }
}

void MainWindow::warm_catalog() {
  auto warm_id = [this](const std::string& id) {
    const App* app = catalog_->find(id);
    if (app == nullptr || state_->installed(id) || app->packages.empty()) {
      return;
    }
    Candidate live;
    TransactionSize size;
    const std::string key = apt_packages_key(app->packages);
    if (apt_result_cache().lookup_candidate(key, &live) &&
        apt_result_cache().lookup_install(key, &size)) {
      return;
    }
    worker_.warm_facts(app->id, app->packages);
  };
  for (const auto& id : catalog_->featured()) {
    warm_id(id);
  }
  for (const auto& id : catalog_->picks()) {
    warm_id(id);
  }
}

Gtk::Widget* MainWindow::build_installed() {
  auto* page = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0));
  std::vector<const App*> mine;
  std::vector<const App*> core;
  long total = 0;
  for (const auto& app : catalog_->apps()) {
    if (!state_->installed(app.id)) {
      continue;
    }
    if (is_protected(app)) {
      core.push_back(&app);
    } else {
      mine.push_back(&app);
      const long kb = state_->disk_kb(app);
      total += kb > 0 ? kb : app.installed_kb;
    }
  }
  std::sort(mine.begin(), mine.end(), [](const App* a, const App* b) {
    return g_ascii_strcasecmp(a->name.c_str(), b->name.c_str()) < 0;
  });
  page->pack_start(*build_page_header("emblem-default", "Installed Software",
                                      std::to_string(mine.size()) +
                                          (mine.size() == 1 ? " program  ·  " : " programs  ·  ") +
                                          format_size_kb(total) +
                                          " on disk. Removing a program keeps your files."),
                   false, false);
  auto make_list = [this](const std::vector<const App*>& apps) {
    auto* list = Gtk::manage(new Gtk::ListBox());
    list->set_selection_mode(Gtk::SELECTION_NONE);
    list->get_style_context()->add_class("sc-list");
    for (const App* app : apps) {
      auto* row = Gtk::manage(new AdaptiveBox(620));
      row->set_margin_start(12);
      row->set_margin_end(12);
      row->set_margin_top(8);
      row->set_margin_bottom(8);
      auto* ident = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 14));
      ident->pack_start(*make_app_icon(*app, 40), false, false);
      auto* text = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 1));
      text->set_valign(Gtk::ALIGN_CENTER);
      auto* name = label("<b>" + esc(app->name) + "</b>");
      name->set_ellipsize(Pango::ELLIPSIZE_END);
      text->pack_start(*name, false, false);
      auto* s = label("<small>" + esc(app->summary) + "</small>", "dim-label");
      s->set_ellipsize(Pango::ELLIPSIZE_END);
      text->pack_start(*s, false, false);
      ident->pack_start(*text, true, true);
      row->pack_start(*ident, true, true);
      auto* meta = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
      auto* src = label("<small>" + esc(source_short(*app)) + "</small>", "dim-label", 1.0f);
      src->set_ellipsize(Pango::ELLIPSIZE_END);
      src->set_max_width_chars(18);
      meta->pack_start(*src, false, false);
      const long row_kb = state_->disk_kb(*app) > 0 ? state_->disk_kb(*app) : app->installed_kb;
      auto* size = label("<small>" + esc(format_size_kb(row_kb)) + "</small>", "dim-label", 1.0f);
      meta->pack_start(*size, false, false);
      if (is_protected(*app)) {
        auto* lock = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
        lock->set_size_request(118, -1);
        lock->set_halign(Gtk::ALIGN_END);
        lock->pack_start(*icon("changes-prevent", 16), false, false);
        lock->pack_start(*label("<small>Protected</small>", "dim-label"), false, false);
        lock->set_tooltip_text(app->note);
        meta->pack_start(*lock, false, false);
      } else {
        auto* actions = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
        const std::string id = app->id;
        if (can_launch(*app)) {
          auto* open = Gtk::manage(new Gtk::Button("Open"));
          open->set_valign(Gtk::ALIGN_CENTER);
          open->signal_clicked().connect([this, id] {
            if (const App* current = catalog_->find(id)) {
              launch_app(*current);
            }
          });
          open->signal_button_press_event().connect([](GdkEventButton*) { return false; });
          actions->pack_start(*open, false, false);
        }
        auto* button = Gtk::manage(new Gtk::Button("Remove…"));
        button->get_style_context()->add_class("sc-remove");
        button->set_size_request(118, -1);
        button->set_valign(Gtk::ALIGN_CENTER);
        button->signal_clicked().connect([this, id, button] {
          button->set_sensitive(false);
          begin_transaction(id, false);
          if (!queue_.contains(id) && active_tx_ != id) {
            button->set_sensitive(true);
          }
        });
        actions->pack_start(*button, false, false);
        meta->pack_start(*actions, false, false);
      }
      row->pack_start(*meta, false, false);
      auto* lrow = Gtk::manage(new Gtk::ListBoxRow());
      lrow->add(*row);
      lrow->set_can_focus(true);
      lrow->set_activatable(true);
      lrow->set_name(app->id);
      list->append(*lrow);
    }
    list->signal_row_activated().connect([this](Gtk::ListBoxRow* activated) {
      if (activated == nullptr) {
        return;
      }
      const std::string id = activated->get_name();
      if (!id.empty() && catalog_->find(id) != nullptr) {
        navigate("app:" + id);
      }
    });
    auto* frame = Gtk::manage(new Gtk::Frame());
    frame->add(*list);
    return frame;
  };
  page->pack_start(*section_title("Programs you can remove"), false, false);
  page->pack_start(*make_list(mine), false, false);
  page->pack_start(*section_title("Part of LCOS"), false, false);
  auto* hint = label("These keep LCOS running, so Software Install-inator will not remove them. "
                     "Neither will it remove anything apt marks as essential, required or important.",
                     "dim-label");
  hint->set_line_wrap(true);
  hint->set_margin_bottom(8);
  page->pack_start(*hint, false, false);
  if (core.empty()) {
    page->pack_start(*label("None of the protected LCOS components are installed on this computer.",
                            "dim-label"),
                     false, false);
  } else {
    page->pack_start(*make_list(core), false, false);
  }
  return page;
}

void MainWindow::refresh_action_buttons() {
  // Cached pages keep their original buttons. Rebuild the pages that show
  // an Install/Remove control so queued and installed state stay current.
  const std::string keep = current_;
  std::vector<std::string> drop;
  for (const auto& entry : pages_) {
    if (entry.first == "home" || entry.first.rfind("app:", 0) == 0 || entry.first == "installed") {
      drop.push_back(entry.first);
    }
  }
  action_buttons_.clear();
  for (const auto& key : drop) {
    drop_page(key);
  }
  navigate(keep, false);
}

void MainWindow::refresh_after_change() {
  state_->refresh(*catalog_);
  apt_result_cache().clear();
  refresh_tile_badges();
  refresh_action_buttons();
}

void MainWindow::process_queue() {
  if (busy_ && !busy_->closed) {
    return;
  }
  TxRequest next;
  if (!queue_.dequeue(&next)) {
    active_tx_.clear();
    update_status();
    return;
  }
  begin_transaction(next.app_id, next.install);
}

void MainWindow::start_list_refresh() {
  if (busy_ && busy_->running) {
    return;
  }
  state_->refresh(*catalog_);
  auto* dialog = new Gtk::Dialog("Refresh Package Lists", *this, true);
  dialog->set_default_size(460, -1);
  auto* area = dialog->get_content_area();
  auto* body = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
  body->set_margin_top(16);
  body->set_margin_bottom(12);
  body->set_margin_start(16);
  body->set_margin_end(16);
  auto* title = label("<span size='x-large' weight='bold'>Refreshing the package lists…</span>");
  auto* bar = Gtk::manage(new Gtk::ProgressBar());
  bar->set_show_text(true);
  bar->set_ellipsize(Pango::ELLIPSIZE_END);
  bar->pulse();
  body->pack_start(*title, false, false);
  body->pack_start(*bar, false, false);
  area->pack_start(*body, true, true);
  auto* close = dialog->add_button("_Close", Gtk::RESPONSE_CLOSE);
  close->set_sensitive(false);
  dialog->show_all();
  busy_ = std::make_shared<Operation>();
  auto tx = busy_;
  auto alive = ui_alive_;
  tx->running = true;
  tx->can_cancel = true;
  tx->dialog = dialog;
  auto finish_close = [tx, dialog]() {
    if (tx->closed) {
      return;
    }
    tx->closed = true;
    tx->running = false;
    tx->pulse.disconnect();
    tx->dialog = nullptr;
    dialog->hide();
    Glib::signal_idle().connect_once([dialog] { delete dialog; });
  };
  tx->pulse = Glib::signal_timeout().connect(
      [tx, alive, bar] {
        if (tx->closed || !alive || !alive->load()) {
          return false;
        }
        bar->pulse();
        return true;
      },
      80);
  HelperCallbacks callbacks;
  callbacks.on_log = [](const std::string&) {};
  callbacks.on_done = [=](int code, const std::string& error) {
    if (tx->closed || !alive || !alive->load()) {
      return;
    }
    tx->running = false;
    tx->pulse.disconnect();
    if (tx->cancelling || error == "Cancelled.") {
      finish_close();
      return;
    }
    close->set_sensitive(true);
    if (code == 0) {
      bar->set_fraction(1);
      title->set_markup("<span size='x-large' weight='bold'>Package lists are up to date</span>");
      bar->set_text("Done");
      apt_result_cache().clear();
      return;
    }
    bar->set_fraction(0);
    title->set_markup("<span size='x-large' weight='bold'>Could not refresh the package lists</span>");
    bar->set_text(error.empty() ? "apt-get update failed." : error);
  };
  tx->client = std::make_shared<HelperClient>(callbacks);
  std::string error;
  if (!tx->client->start("update", "", &error)) {
    tx->running = false;
    tx->pulse.disconnect();
    title->set_markup("<span size='x-large' weight='bold'>Could not start the refresh</span>");
    bar->set_text(error);
    close->set_sensitive(true);
  }
  auto request_cancel = [=]() {
    if (tx->cancelling) {
      return;
    }
    tx->cancelling = true;
    title->set_markup("<span size='x-large' weight='bold'>Cancelling…</span>");
    close->set_sensitive(false);
    if (tx->client) {
      tx->client->cancel();
    }
  };
  dialog->signal_response().connect([=](int) {
    if (tx->running) {
      request_cancel();
      return;
    }
    finish_close();
  });
  dialog->signal_delete_event().connect([=](GdkEventAny*) {
    if (tx->running) {
      request_cancel();
      return true;
    }
    finish_close();
    return true;
  });
}

void MainWindow::begin_transaction(const std::string& app_id, bool install,
                                   double progress_preview) {
  const App* app = catalog_->find(app_id);
  if (app == nullptr) {
    return;
  }
  if (progress_preview < 0 && busy_ && !busy_->closed &&
      (busy_->running || !active_tx_.empty() || confirm_.size_label != nullptr)) {
    if (active_tx_ != app_id) {
      queue_.enqueue(app_id, install);
      refresh_action_buttons();
    }
    return;
  }
  const Plan plan = install ? plan_install(*app, *catalog_) : plan_remove(*app, *catalog_, false);
  if (!plan.allowed) {
    Gtk::MessageDialog dialog(*this, plan.refusal, false, Gtk::MESSAGE_WARNING, Gtk::BUTTONS_OK,
                              true);
    dialog.run();
    return;
  }
  active_tx_ = app_id;
  update_status();
  auto* dialog = new Gtk::Dialog(install ? "Install Software" : "Remove Software", *this, true);
  dialog->set_default_size(560, -1);
  dialog->set_resizable(true);
  dialog->set_size_request(560, -1);
  auto* area = dialog->get_content_area();
  area->set_spacing(0);
  auto* body = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 10));
  body->set_margin_top(18);
  body->set_margin_bottom(12);
  body->set_margin_start(20);
  body->set_margin_end(20);
  area->pack_start(*body, true, true);
  auto* head = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 16));
  head->pack_start(*make_app_icon(*app, 64), false, false);
  auto* htext = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 4));
  htext->set_valign(Gtk::ALIGN_CENTER);
  auto* title = label("<span size='x-large' weight='bold'>" +
                      esc((install ? "Install " : "Remove ") + app->name + "?") + "</span>");
  htext->pack_start(*title, false, false);
  auto* sub = label(esc(install ? source_long(*app, *catalog_)
                                : "Your documents and settings are kept."),
                    "dim-label");
  sub->set_line_wrap(true);
  htext->pack_start(*sub, false, false);
  head->pack_start(*htext, true, true);
  body->pack_start(*head, false, false);

  auto* confirm = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
  confirm->pack_start(*label("<b>Software Install-inator will:</b>"), false, false, 4);
  int n = 1;
  for (const auto& step : plan.steps) {
    auto* line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
    line->pack_start(*label("<span weight='bold' foreground='#ffffff'> " + std::to_string(n++) +
                                " </span>",
                            "sc-step-number", 0.5f),
                     false, false);
    auto* l = label(esc(step.summary));
    l->set_line_wrap(true);
    l->set_line_wrap_mode(Pango::WRAP_WORD);
    l->set_width_chars(36);
    l->set_max_width_chars(58);
    line->pack_start(*l, true, true);
    confirm->pack_start(*line, false, false);
  }
  auto* foot = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
  foot->set_margin_top(8);
  foot->pack_start(*icon("dialog-password", 16), false, false);
  ShownFacts facts = catalog_facts(*app);
  Candidate cached_live;
  TransactionSize cached_size;
  const std::string pkg_key = apt_packages_key(app->packages);
  const bool have_live =
      install && apt_result_cache().lookup_candidate(pkg_key, &cached_live) &&
      apt_result_cache().lookup_install(pkg_key, &cached_size);
  if (have_live) {
    facts = merge_live(facts, cached_live, cached_size);
  }
  std::string size_text = install ? (facts.download_bytes > 0
                                         ? format_size_kb(facts.download_bytes / 1024) + " download, "
                                         : std::string()) +
                                        format_size_kb(facts.disk_kb) + " of disk space"
                                  : format_size_kb(facts.disk_kb) + " will be freed";
  auto* size_label = label("<small>" + esc(size_text) +
                           ".  You will be asked for your password.</small>",
                           "dim-label");
  size_label->set_line_wrap(true);
  size_label->set_width_chars(36);
  size_label->set_max_width_chars(58);
  foot->pack_start(*size_label, true, true);
  confirm->pack_start(*foot, false, false);
  body->pack_start(*confirm, false, false);

  auto* progress = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
  auto* step_label = label("");
  step_label->set_line_wrap(true);
  step_label->set_line_wrap_mode(Pango::WRAP_WORD_CHAR);
  step_label->set_width_chars(36);
  step_label->set_max_width_chars(58);
  auto* bar = Gtk::manage(new Gtk::ProgressBar());
  bar->set_show_text(true);
  bar->set_ellipsize(Pango::ELLIPSIZE_END);
  progress->pack_start(*step_label, false, false, 4);
  progress->pack_start(*bar, false, false);
  auto* expander = Gtk::manage(new Gtk::Expander("Details"));
  auto* log_view = Gtk::manage(new Gtk::TextView());
  log_view->set_editable(false);
  log_view->set_monospace(true);
  log_view->get_style_context()->add_class("sc-log");
  log_view->set_wrap_mode(Gtk::WRAP_WORD_CHAR);
  log_view->set_cursor_visible(false);
  log_view->set_left_margin(6);
  log_view->set_top_margin(4);
  auto* log_scroll = Gtk::manage(new Gtk::ScrolledWindow());
  log_scroll->set_size_request(-1, 150);
  log_scroll->set_shadow_type(Gtk::SHADOW_IN);
  log_scroll->add(*log_view);
  expander->add(*log_scroll);
  expander->set_margin_top(6);
  progress->pack_start(*expander, false, false);
  body->pack_start(*progress, false, false);

  auto* cancel = dialog->add_button("_Cancel", Gtk::RESPONSE_CANCEL);
  auto* go = dialog->add_button(install ? "_Install" : "_Remove", Gtk::RESPONSE_OK);
  go->get_style_context()->add_class(install ? "suggested-action" : "destructive-action");
  go->set_size_request(110, -1);
  go->get_style_context()->add_class("sc-go");
  cancel->set_size_request(90, -1);
  dialog->set_default_response(Gtk::RESPONSE_OK);
  progress->set_no_show_all(true);
  dialog->show_all();

  busy_ = std::make_shared<Operation>();
  auto tx = busy_;
  tx->dialog = dialog;
  const std::string verb = install ? "install" : "remove";
  const std::vector<Step> steps = plan.steps;
  const std::string id = app->id;
  const std::string name = app->name;
  const std::string first_run = app->first_run;
  const std::string helper = helper_executable();
  ++confirm_gen_;
  confirm_ = ConfirmBits();
  confirm_.size_label = size_label;
  confirm_.confirm = confirm;
  confirm_.install = install;
  confirm_.app_id = id;
  live_rate_ = AptRate();

  if (progress_preview < 0) {
    if (install && !have_live) {
      worker_.request_facts(confirm_gen_, id, app->packages, true);
    }
    if (!install) {
      std::vector<std::string> extras;
      if (apt_result_cache().lookup_autoremove(pkg_key, &extras)) {
        if (!extras.empty()) {
          confirm_.cleanup = Gtk::manage(new Gtk::CheckButton(
              "Also remove unused packages: " + join(extras, ", ")));
          confirm_.cleanup->set_active(true);
          confirm_.cleanup->set_margin_top(6);
          if (auto* lab = dynamic_cast<Gtk::Label*>(confirm_.cleanup->get_child())) {
            lab->set_line_wrap(true);
            lab->set_width_chars(28);
            lab->set_max_width_chars(46);
          }
          confirm->pack_start(*confirm_.cleanup, false, false);
          confirm->show_all();
        }
      } else {
        worker_.request_autoremove(confirm_gen_, id, app->packages);
      }
    }
  }

  auto append_log = [=](const std::string& line) {
    auto buffer = log_view->get_buffer();
    buffer->insert(buffer->end(), line + "\n");
    auto end = buffer->end();
    log_view->scroll_to(end);
  };
  auto alive = ui_alive_;
  auto close_dialog = [=](bool refresh) {
    if (tx->closed) {
      return;
    }
    tx->closed = true;
    tx->running = false;
    tx->pulse.disconnect();
    tx->dialog = nullptr;
    confirm_ = ConfirmBits();
    dialog->hide();
    Glib::signal_idle().connect_once([this, alive, dialog, refresh] {
      delete dialog;
      if (!alive || !alive->load()) {
        return;
      }
      active_tx_.clear();
      if (refresh) {
        refresh_after_change();
      } else {
        update_status();
        refresh_action_buttons();
      }
      process_queue();
    });
  };
  auto request_cancel = [=]() {
    if (tx->cancelling) {
      return;
    }
    tx->cancelling = true;
    cancel->set_sensitive(false);
    cancel->set_label("Cancelling…");
    step_label->set_markup("<b>Cancelling…</b>");
    if (tx->client) {
      tx->client->cancel();
    }
  };
  auto show_progress = [=]() {
    confirm->hide();
    progress->set_no_show_all(false);
    progress->show_all();
    go->hide();
    title->set_markup("<span size='x-large' weight='bold'>" +
                      esc((install ? "Installing " : "Removing ") + name + "…") + "</span>");
  };

  dialog->signal_delete_event().connect([=](GdkEventAny*) {
    if (tx->running && !tx->can_cancel) {
      step_label->set_markup(
          "<b>Packages are being unpacked, so this can't be cancelled.</b>");
      return true;
    }
    if (tx->running) {
      request_cancel();
      return true;
    }
    close_dialog(false);
    return true;
  });

  dialog->signal_response().connect([=](int response) {
    if (response == Gtk::RESPONSE_OK) {
      if (tx->running || progress_preview >= 0) {
        return;
      }
      go->set_sensitive(false);
      show_progress();
      append_log("$ pkexec " + helper + " " + verb + " " + id);
      step_label->set_markup("<b>Waiting for permission…</b>");
      bar->pulse();
      tx->pulse = Glib::signal_timeout().connect(
          [=]() {
            if (tx->closed || !alive || !alive->load()) {
              return false;
            }
            bar->pulse();
            return true;
          },
          80);
      HelperCallbacks callbacks;
      callbacks.on_step = [=](int step_num, int total, const std::string& summary) {
        if (tx->closed || !alive || !alive->load()) {
          return;
        }
        tx->pulse.disconnect();
        if (!tx->cancelling) {
          step_label->set_markup("<b>Step " + std::to_string(step_num) + " of " +
                                 std::to_string(total) + ":</b>  " + esc(summary));
        }
      };
      callbacks.on_progress = [=](double fraction) {
        if (tx->closed || !alive || !alive->load()) {
          return;
        }
        tx->pulse.disconnect();
        bar->set_fraction(fraction);
        bar->set_text(format_progress_caption(fraction, live_rate_));
      };
      callbacks.on_rate = [=](double bytes_per_sec, int eta_sec) {
        if (tx->closed || !alive || !alive->load()) {
          return;
        }
        live_rate_.have_speed = bytes_per_sec > 0;
        live_rate_.bytes_per_sec = bytes_per_sec;
        live_rate_.have_eta = eta_sec >= 0;
        live_rate_.eta_sec = eta_sec;
        bar->set_text(format_progress_caption(bar->get_fraction(), live_rate_));
      };
      callbacks.on_log = [=](const std::string& line) {
        if (!tx->closed && alive && alive->load()) {
          append_log(line);
        }
      };
      callbacks.on_phase = [=](const std::string& phase) {
        if (tx->closed || !alive || !alive->load() || phase != "dpkg") {
          return;
        }
        tx->can_cancel = false;
        cancel->set_sensitive(false);
        cancel->set_tooltip_text("Packages are being unpacked. This will finish on its own.");
        cancel->set_label("Can't cancel now");
      };
      callbacks.on_done = [=](int code, const std::string& error) {
        if (tx->closed || !alive || !alive->load()) {
          return;
        }
        tx->running = false;
        tx->pulse.disconnect();
        if (code == 0) {
          bar->set_fraction(1);
          bar->set_text("100%");
          close_dialog(true);
          if (install && !first_run.empty()) {
            Gtk::MessageDialog note(*this, name + " is installed", false, Gtk::MESSAGE_INFO,
                                    Gtk::BUTTONS_OK, true);
            note.set_secondary_text(first_run);
            note.run();
          }
          return;
        }
        if (tx->cancelling || error == "Cancelled.") {
          close_dialog(false);
          return;
        }
        expander->set_expanded(true);
        cancel->set_label("_Close");
        cancel->set_sensitive(true);
        title->set_markup("<span size='x-large' weight='bold'>" +
                          esc(std::string("Could not ") + (install ? "install " : "remove ") + name) +
                          "</span>");
        step_label->set_markup("<b>" + esc(error) + "</b>");
        Gtk::MessageDialog message(*dialog, install ? "Could not install " + name
                                                    : "Could not remove " + name,
                                   false, Gtk::MESSAGE_ERROR, Gtk::BUTTONS_CLOSE, true);
        message.set_secondary_text(error);
        message.run();
      };
      tx->client = std::make_shared<HelperClient>(callbacks);
      std::string error;
      const bool do_cleanup = confirm_.cleanup == nullptr || confirm_.cleanup->get_active();
      if (!tx->client->start(verb, id, &error, do_cleanup)) {
        tx->running = false;
        tx->pulse.disconnect();
        Gtk::MessageDialog message(*dialog, install ? "Could not install " + name
                                                    : "Could not remove " + name,
                                   false, Gtk::MESSAGE_ERROR, Gtk::BUTTONS_CLOSE, true);
        message.set_secondary_text(error);
        message.run();
        cancel->set_label("_Close");
        return;
      }
      tx->running = true;
      update_status();
      return;
    }
    if (tx->running && !tx->can_cancel) {
      return;
    }
    if (tx->running) {
      request_cancel();
      return;
    }
    close_dialog(false);
  });

  if (progress_preview >= 0 && !steps.empty()) {
    show_progress();
    expander->set_expanded(true);
    cancel->set_sensitive(false);
    append_log("$ pkexec " + helper + " " + verb + " " + id);
    const size_t upto =
        std::min(steps.size() - 1, static_cast<size_t>(progress_preview * steps.size()));
    for (size_t i = 0; i <= upto; ++i) {
      if (!steps[i].argv.empty()) {
        append_log("# " + shell_quote_argv(steps[i].argv));
      }
    }
    step_label->set_markup("<b>Step " + std::to_string(upto + 1) + " of " +
                           std::to_string(steps.size()) + ":</b>  " + esc(steps[upto].summary));
    bar->set_fraction(progress_preview);
    bar->set_text(format_progress_caption(progress_preview, AptRate()));
  }
}

void MainWindow::offer_repair(bool only_if_needed) {
  if (busy_ && busy_->running) {
    return;
  }
  const std::string audit = dpkg_audit_text();
  if (only_if_needed && audit.empty()) {
    return;
  }
  if (audit.empty()) {
    Gtk::MessageDialog info(*this, "Package setup is already consistent", false, Gtk::MESSAGE_INFO,
                            Gtk::BUTTONS_CLOSE, true);
    info.set_secondary_text("dpkg does not report an interrupted install.");
    info.run();
    return;
  }
  const std::string detail = truncate_utf8(audit, 700, "…");
  Gtk::MessageDialog ask(*this, "Package setup was interrupted", false, Gtk::MESSAGE_QUESTION,
                         Gtk::BUTTONS_OK_CANCEL, true);
  ask.set_secondary_text(
      "dpkg did not finish configuring packages:\n\n" + detail +
      "\n\nFinish that setup now? You will be asked for your password. "
      "This step cannot be cancelled once it starts.");
  if (ask.run() != Gtk::RESPONSE_OK) {
    return;
  }
  auto* dialog = new Gtk::Dialog("Repair Package Setup", *this, true);
  dialog->set_default_size(460, -1);
  auto* area = dialog->get_content_area();
  auto* body = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
  body->set_margin_top(16);
  body->set_margin_bottom(12);
  body->set_margin_start(16);
  body->set_margin_end(16);
  auto* title = label("<span size='x-large' weight='bold'>Finishing package setup…</span>");
  auto* bar = Gtk::manage(new Gtk::ProgressBar());
  bar->set_show_text(true);
  bar->set_ellipsize(Pango::ELLIPSIZE_END);
  bar->pulse();
  body->pack_start(*title, false, false);
  body->pack_start(*bar, false, false);
  area->pack_start(*body, true, true);
  auto* close = dialog->add_button("_Close", Gtk::RESPONSE_CLOSE);
  close->set_sensitive(false);
  dialog->show_all();
  busy_ = std::make_shared<Operation>();
  auto tx = busy_;
  auto alive = ui_alive_;
  tx->running = true;
  tx->can_cancel = false;
  tx->dialog = dialog;
  tx->pulse = Glib::signal_timeout().connect(
      [tx, alive, bar] {
        if (tx->closed || !alive || !alive->load()) {
          return false;
        }
        bar->pulse();
        return true;
      },
      80);
  HelperCallbacks callbacks;
  callbacks.on_log = [](const std::string&) {};
  callbacks.on_done = [=](int code, const std::string& error) {
    if (tx->closed || !alive || !alive->load()) {
      return;
    }
    tx->running = false;
    tx->pulse.disconnect();
    close->set_sensitive(true);
    if (code == 0) {
      bar->set_fraction(1);
      title->set_markup("<span size='x-large' weight='bold'>Package setup is finished</span>");
      bar->set_text("Done");
      return;
    }
    bar->set_fraction(0);
    title->set_markup("<span size='x-large' weight='bold'>Package setup could not be finished</span>");
    Gtk::MessageDialog message(*dialog, "Could not finish package setup", false, Gtk::MESSAGE_ERROR,
                               Gtk::BUTTONS_CLOSE, true);
    message.set_secondary_text(error.empty() ? "dpkg --configure -a failed." : error);
    message.run();
  };
  tx->client = std::make_shared<HelperClient>(callbacks);
  std::string error;
  if (!tx->client->start("recover", "", &error)) {
    tx->running = false;
    tx->pulse.disconnect();
    bar->set_fraction(0);
    title->set_markup("<span size='x-large' weight='bold'>Package setup could not be started</span>");
    close->set_sensitive(true);
    Gtk::MessageDialog message(*dialog, "Could not start the repair", false, Gtk::MESSAGE_ERROR,
                               Gtk::BUTTONS_CLOSE, true);
    message.set_secondary_text(error);
    message.run();
  }
  auto finish_close = [tx, dialog]() {
    if (tx->closed) {
      return;
    }
    tx->closed = true;
    tx->running = false;
    tx->pulse.disconnect();
    tx->dialog = nullptr;
    dialog->hide();
    Glib::signal_idle().connect_once([dialog] { delete dialog; });
  };
  dialog->signal_response().connect([=](int) {
    if (tx->running) {
      return;
    }
    finish_close();
  });
  dialog->signal_delete_event().connect([=](GdkEventAny*) {
    if (tx->running) {
      return true;
    }
    finish_close();
    return true;
  });
}

}  // namespace sc
}  // namespace lcos
