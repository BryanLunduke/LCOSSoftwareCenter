// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog.hpp"
#include "installed.hpp"

#include <gtkmm/applicationwindow.h>
#include <gtkmm/box.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/menubar.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/searchentry.h>
#include <gtkmm/toolbar.h>
#include <gtkmm/toolbutton.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace lcos {
namespace sc {

class HelperClient;

class MainWindow : public Gtk::ApplicationWindow {
 public:
  MainWindow(Catalog* catalog, InstalledIndex* state);

  // Page keys: "home", "installed", "cat:<id>", "app:<id>", "search:<text>".
  void navigate(const std::string& key, bool record = true);
  // Opens the install/remove confirmation for an app. With progress_preview
  // the dialog skips straight to the (frozen) progress view, for screenshots.
  void begin_transaction(const std::string& app_id, bool install, double progress_preview = -1);
  // When only_if_needed is set, the dialog appears only if dpkg was interrupted.
  void offer_repair(bool only_if_needed);

 protected:
  bool on_delete_event(GdkEventAny* event) override;

 private:
  Gtk::MenuBar* build_menu();
  Gtk::Toolbar* build_toolbar();
  Gtk::Widget* build_sidebar();
  Gtk::Widget* build_home();
  Gtk::Widget* build_category(const std::string& id);
  Gtk::Widget* build_search(const std::string& text);
  Gtk::Widget* build_detail(const std::string& id);
  Gtk::Widget* build_installed();
  Gtk::Widget* build_grid(const std::vector<const App*>& apps);
  Gtk::Widget* build_tile(const App& app);
  Gtk::Widget* build_page_header(const std::string& icon, const std::string& title,
                                 const std::string& subtitle);
  Gtk::Widget* build_action_button(const App& app, bool big);
  void show_featured(int index);
  void sync_sidebar(const std::string& key);
  void update_status();
  void go_back();
  void go_forward();

  Catalog* catalog_;
  InstalledIndex* state_;
  std::string current_;
  std::vector<std::string> back_;
  std::vector<std::string> forward_;
  Gtk::Box root_{Gtk::ORIENTATION_VERTICAL};
  Gtk::ScrolledWindow content_;
  Gtk::ListBox* sidebar_list_ = nullptr;
  std::map<Gtk::ListBoxRow*, std::string> row_keys_;
  bool syncing_ = false;
  Gtk::ToolButton* back_button_ = nullptr;
  Gtk::ToolButton* forward_button_ = nullptr;
  Gtk::SearchEntry* search_ = nullptr;
  Gtk::Label status_left_;
  int featured_index_ = 0;
  Gtk::Box* banner_slot_ = nullptr;
  sigc::connection search_debounce_;

  struct Operation {
    bool closed = false;
    bool running = false;
    bool can_cancel = true;
    std::shared_ptr<HelperClient> client;
    sigc::connection pulse;
  };
  std::shared_ptr<Operation> busy_;
};

}  // namespace sc
}  // namespace lcos
