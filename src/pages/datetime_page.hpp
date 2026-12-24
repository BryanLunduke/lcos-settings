// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_DATETIME_PAGE_HPP
#define LCOS_DATETIME_PAGE_HPP

#include "backends/priv_client.hpp"
#include "backends/xfconf_store.hpp"
#include "pages/settings_page.hpp"

#include <gtkmm/calendar.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/entry.h>
#include <gtkmm/label.h>
#include <gtkmm/liststore.h>
#include <gtkmm/radiobutton.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/spinbutton.h>
#include <gtkmm/treeview.h>

#include <string>
#include <vector>

namespace lcos {

class DateTimePage : public SettingsPage {
 public:
  DateTimePage(XfconfStore& store, PrivSession& session, Gtk::Window& parent);
  ~DateTimePage() override;

  // Also read by the sidebar and search before the page is built.
  static constexpr const char* kTitle = "Date and Time";
  static constexpr const char* kSummary =
      "Time zone, clock, and whether the time is set automatically.";
  Glib::ustring title() const override { return kTitle; }
  Glib::ustring summary() const override { return kSummary; }
  void on_page_shown() override;
  void reload_from_store() override { on_page_shown(); }
  bool discard_pending() override;

 private:
  class ZoneColumns : public Gtk::TreeModel::ColumnRecord {
   public:
    ZoneColumns() { add(name); }
    Gtk::TreeModelColumn<Glib::ustring> name;
  };

  void load_zones();
  void show_zones();
  void scroll_to_zone(const Gtk::TreeModel::iterator& row);
  void snap_zone_rows();
  void fit_zone_viewport();
  void ensure_selected_zone_visible();
  void tick_clock();
  void load_clock();
  void apply_zone(const std::string& zone);
  void tell(const std::string& message);
  bool chrony_enabled() const;

  XfconfStore& store_;
  PrivSession& session_;
  Gtk::Window& parent_;
  int freeze_ = 0;
  std::vector<std::string> zones_;
  std::string clock_property_;
  bool clock_seconds_ = false;
  std::string current_zone() const;

  Gtk::Label* now_ = nullptr;
  Gtk::Label* zone_now_ = nullptr;
  Gtk::Label* clock_note_ = nullptr;
  Gtk::Entry search_;
  ZoneColumns zone_columns_;
  Glib::RefPtr<Gtk::ListStore> zone_store_;
  Gtk::TreeView zones_view_;
  Gtk::ScrolledWindow* zone_scroll_ = nullptr;
  Gtk::CheckButton ntp_;
  Gtk::Calendar calendar_;
  Gtk::Widget* manual_time_ = nullptr;
  Gtk::Widget* set_time_ = nullptr;
  Gtk::SpinButton hour_;
  Gtk::SpinButton minute_;
  Gtk::SpinButton second_;
  Gtk::RadioButton hour24_;
  Gtk::RadioButton hour12_;
  sigc::connection clock_timer_;
  sigc::connection zones_idle_;
  sigc::connection zone_snap_idle_;
  bool zones_listed_ = false;
  std::string listed_query_;
  // The system time zone the list's selection was last moved to.
  std::string shown_zone_;
  Gtk::TreeModel::Path pending_scroll_;
  int scroll_tries_ = 0;
  // False until the selected zone has been placed fully inside the list.
  // Later visits keep the user's scroll position (TEST-PASS L1).
  bool zone_placed_ = false;
};

}  // namespace lcos

#endif
