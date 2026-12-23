// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_MAIN_WINDOW_HPP
#define LCOS_MAIN_WINDOW_HPP

#include "backends/pointer_backend.hpp"
#include "backends/priv_client.hpp"
#include "backends/pulse_client.hpp"
#include "backends/xfconf_store.hpp"
#include "backends/xrandr_backend.hpp"
#include "pages/settings_page.hpp"

#include <gtkmm/applicationwindow.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/menubutton.h>
#include <gtkmm/popover.h>
#include <gtkmm/revealer.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/searchentry.h>
#include <gtkmm/stack.h>

#include <set>
#include <functional>
#include <string>
#include <vector>

namespace lcos {

class MainWindow : public Gtk::ApplicationWindow {
 public:
  // first_page ("sound", "network/wifi") is opened first instead of the page
  // from the last visit, so a --page launch builds only the page it shows.
  explicit MainWindow(XfconfStore& store, const std::string& first_page = std::string());
  ~MainWindow() override;
  void dump_pages(const std::string& directory);
  void show_page(const std::string& id);
  // Selects a saved network connection on the Network page (no selection
  // when that UUID is not saved).
  void show_connection(const std::string& uuid);
  // True once the page has been built (pages are built when first opened).
  bool page_built(const std::string& id) const;
  // Opacity of the header and page column (1 except during a page fade).
  double content_opacity() const;
  void mark_page(const std::string& id);
  // Puts live, not-yet-kept settings back. Used for SIGTERM, SIGHUP, and
  // session end, when there is no chance to ask.
  void rollback_live_changes();

 private:
  enum class PrivKind { Off, Accounts, Locale, System };

  struct NavItem {
    std::string id;
    std::string title;
    std::string icon;
    std::string keywords;
    std::string section;
    PrivKind priv = PrivKind::Off;
    // The page's own title and summary, for the sidebar and search before
    // the page exists.
    std::string page_title;
    std::string page_summary;
    // Builds the page; run once, on first use (ensure_page).
    std::function<SettingsPage*()> make;
    SettingsPage* page = nullptr;
    // This page's child in the stack: an empty placeholder until the page
    // is built, then the page itself.
    Gtk::Widget* holder = nullptr;
  };
  SettingsPage* ensure_page(std::size_t index);
  void start_page_fade();
  Gtk::Widget* content_ = nullptr;
  guint fade_tick_ = 0;
  gint64 fade_start_ = 0;
  bool pages_ready_ = false;

  void build_sidebar();
  void select_nav(int index);
  void load_icons();
  void load_search_icon();
  void load_heading_icon();
  bool search_icon_queued_ = false;
  sigc::connection icon_theme_changed_;
  sigc::connection icon_idle_;
  void update_apply();
  void apply_filter();
  void set_compact(bool compact);
  void fit_to_screen();
  void remember_page(const std::string& id);
  std::string saved_page() const;
  void tell(const std::string& message);
  void keep_changes(bool close);
  void close_keep();
  void close_revert();
  void revert_and_close();
  void infobar_revert();
  void infobar_apply();
  void sync_dirty_from_store();
  int pending_total() const;
  enum class CloseChoice { Stay, Discard, Apply };
  CloseChoice confirm_close();
  bool on_key_press_event(GdkEventKey* event) override;
  bool on_nav_key(GdkEventKey* event);
  // Tab order is the visible, sensitive, focusable widgets in tree order:
  // Search, the selected sidebar row, the page, then the footer.
  bool focus_next_stop(bool backward);
  guint tab_snooper_ = 0;
  // One sidebar Tab stop: only the selected row can take focus.
  void adopt_nav_focus(Gtk::ListBoxRow* row, bool grab);
  bool page_marked(const NavItem& item) const;
  bool page_privileged(const NavItem& item) const;
  int nav_index(const std::string& id) const;
  bool on_delete_event(GdkEventAny* event) override;
  bool dump_step();

  XfconfStore& store_;
  PrivSession privileged_;
  XrandrBackend randr_;
  PointerBackend pointers_;
  PulseClient pulse_;

  struct Shot {
    int page = 0;
    int frame = 0;
    std::string name;
    int width = 0;
    int height = 0;
    bool unsaved = false;
    bool keep = false;
  };

  std::vector<NavItem> nav_;
  std::vector<Gtk::ListBoxRow*> rows_;
  std::vector<Gtk::Label*> row_labels_;
  std::vector<Gtk::Image*> nav_images_;
  std::vector<Gtk::Label*> row_dots_;
  std::vector<Gtk::ListBoxRow*> section_rows_;
  std::set<std::string> dirty_ids_;
  Gtk::SearchEntry search_;
  // TEST-PASS H4: the icon-only sidebar keeps a search, in a popover.
  Gtk::MenuButton* compact_search_ = nullptr;
  Gtk::SearchEntry* compact_entry_ = nullptr;
  Gtk::ListBox* compact_results_ = nullptr;
  std::vector<int> compact_index_;
  void build_compact_search(Gtk::Box& side_box);
  void fill_compact_results();
  bool nav_matches(std::size_t index, const Glib::ustring& query) const;
  // "page" or "page/tab" for a search result (the tab holding the match).
  std::string search_target(std::size_t index, const Glib::ustring& text) const;
  Gtk::ListBox sidebar_;
  Gtk::Stack stack_;
  Gtk::Image heading_icon_;
  // The shown page's header button, if it has one.
  Gtk::Box head_action_;
  Gtk::Label heading_;
  Gtk::Label summary_;
  Gtk::Revealer infobar_reveal_;
  Gtk::Label infobar_detail_;
  Gtk::Button infobar_revert_;
  Gtk::Button infobar_apply_;
  Gtk::Label status_;
  Gtk::Button ok_;
  Gtk::Button apply_;
  Gtk::Button cancel_;
  Gtk::ScrolledWindow side_scroll_;
  Gtk::Widget* side_chrome_ = nullptr;
  Gtk::Widget* page_head_ = nullptr;
  bool closing_ = false;
  bool compact_ = false;
  bool filtering_ = false;
  bool suppress_save_ = false;
  int current_index_ = -1;
  int nav_depth_ = 0;
  int queued_page_ = -1;
  std::string queued_section_;
  Gtk::Label* search_empty_ = nullptr;

  std::string dump_dir_;
  std::vector<Shot> shots_;
  int shot_index_ = 0;
  int dump_phase_ = 0;
  sigc::connection dump_timer_;
};

}  // namespace lcos

#endif
