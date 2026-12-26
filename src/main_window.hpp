// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "apt_worker.hpp"
#include "aptrate.hpp"
#include "banner.hpp"
#include "catalog.hpp"
#include "installed.hpp"
#include "navhistory.hpp"
#include "txqueue.hpp"

#include <glibmm/dispatcher.h>
#include <gtkmm/applicationwindow.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/dialog.h>
#include <gtkmm/flowbox.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/menubar.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/searchentry.h>
#include <gtkmm/spinner.h>
#include <gtkmm/stack.h>
#include <gtkmm/toolbar.h>
#include <gtkmm/toolbutton.h>
#include <gtkmm/widget.h>
#include <gtkmm/bin.h>

#include <atomic>
#include <cstdint>
#include <sigc++/connection.h>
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
  ~MainWindow() override;

  // Page keys: "home", "installed", "cat:<id>", "app:<id>", "search:<text>".
  void navigate(const std::string& key, bool record = true);
  // Opens the install/remove confirmation for an app. With progress_preview
  // the dialog skips straight to the (frozen) progress view, for screenshots.
  void begin_transaction(const std::string& app_id, bool install, double progress_preview = -1);
  // When only_if_needed is set, the dialog appears only if dpkg was interrupted.
  void offer_repair(bool only_if_needed);

  const PageHistory& history() const { return history_; }
  const TxQueue& queue() const { return queue_; }

 protected:
  bool on_delete_event(GdkEventAny* event) override;
  bool on_key_press_event(GdkEventKey* event) override;
  bool allow_close();

 private:
  struct ShownFacts {
    std::string version;
    long disk_kb = 0;
    long download_bytes = 0;
  };
  struct TileBits {
    std::string app_id;
    Gtk::Box* foot = nullptr;
    Gtk::Button* quick = nullptr;
  };
  struct DetailBits {
    std::string app_id;
    Gtk::Label* size_line = nullptr;
    Gtk::Label* version = nullptr;
    Gtk::Label* download = nullptr;
    Gtk::Label* disk = nullptr;
    Gtk::Spinner* spinner = nullptr;
    Gtk::Box* action = nullptr;
  };
  struct SearchBits {
    Gtk::Label* subtitle = nullptr;
    Gtk::Label* empty = nullptr;
    Gtk::Widget* matches_title = nullptr;
    Gtk::FlowBox* flow = nullptr;
    std::map<std::string, Gtk::Widget*> tiles;
  };

  Gtk::MenuBar* build_menu();
  Gtk::Toolbar* build_toolbar();
  Gtk::Widget* build_sidebar();
  Gtk::Widget* build_home();
  Gtk::Widget* build_category(const std::string& id);
  Gtk::Widget* build_search();
  Gtk::Widget* build_detail(const std::string& id);
  Gtk::Widget* build_installed();
  Gtk::Widget* build_grid(const std::vector<const App*>& apps, const std::string& page_key);
  Gtk::Widget* build_tile(const App& app, const std::string& page_key);
  Gtk::Widget* build_page_header(const std::string& icon, const std::string& title,
                                 const std::string& subtitle);
  Gtk::Widget* build_action_button(const App& app, bool big);
  Gtk::Button* build_quick_button(const App& app);
  void refresh_quick_button(Gtk::Button* button, const App& app);
  bool can_launch(const App& app) const;
  void launch_app(const App& app);
  Gtk::Widget* ensure_page(const std::string& key);
  void show_page(Gtk::Widget* frame);
  void drop_page(const std::string& key);
  void apply_search_filter(const std::string& text);
  bool move_grid_focus(int dx, int dy);
  void show_featured(int index, bool manual = false);
  void start_featured_timer();
  void stop_featured_timer();
  bool on_featured_tick();
  void sync_sidebar(const std::string& key);
  void update_status();
  void go_back();
  void go_forward();
  void apply_search_typed();
  ShownFacts catalog_facts(const App& app) const;
  ShownFacts merge_live(ShownFacts shown, const Candidate& live, const TransactionSize& totals) const;
  void request_detail_facts(const std::string& app_id);
  void apply_detail_facts(const std::string& app_id, const ShownFacts& facts, bool loading);
  void drain_apt_results();
  void warm_catalog();
  void refresh_after_change();
  void refresh_tile_badges();
  void refresh_action_buttons();
  void start_list_refresh();
  void process_queue();
  std::string size_line_text(const App& app, const ShownFacts& facts, bool installed) const;

  Catalog* catalog_;
  InstalledIndex* state_;
  PageHistory history_;
  std::string current_;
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
  Gtk::Stack* banner_stack_ = nullptr;
  Gtk::Widget* banner_hover_ = nullptr;
  int banner_face_ = 0;
  BannerCarousel featured_;
  sigc::connection search_debounce_;
  sigc::connection featured_timer_;
  sigc::connection warm_timer_;
  bool featured_crossfade_ = false;

  std::map<std::string, Gtk::Widget*> pages_;
  std::map<std::string, std::vector<TileBits>> page_tiles_;
  std::map<std::string, DetailBits> details_;
  SearchBits search_bits_;
  std::map<std::string, std::vector<Gtk::Widget*>> action_buttons_;

  Glib::Dispatcher apt_done_;
  std::shared_ptr<std::atomic<bool>> ui_alive_{std::make_shared<std::atomic<bool>>(true)};
  AptWorker worker_;
  std::uint64_t detail_gen_ = 0;
  std::uint64_t confirm_gen_ = 0;
  bool warmed_ = false;

  TxQueue queue_;
  std::string active_tx_;

  struct ConfirmBits {
    Gtk::Label* size_label = nullptr;
    Gtk::Box* confirm = nullptr;
    Gtk::CheckButton* cleanup = nullptr;
    bool install = true;
    std::string app_id;
  };
  ConfirmBits confirm_;

  struct Operation {
    bool closed = false;
    bool running = false;
    bool cancelling = false;
    bool can_cancel = true;
    Gtk::Dialog* dialog = nullptr;
    std::shared_ptr<HelperClient> client;
    sigc::connection pulse;
  };
  std::shared_ptr<Operation> busy_;
  AptRate live_rate_;
};

}  // namespace sc
}  // namespace lcos
