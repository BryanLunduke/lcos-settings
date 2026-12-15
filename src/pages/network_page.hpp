// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_NETWORK_PAGE_HPP
#define LCOS_NETWORK_PAGE_HPP

#include "backends/nm_client.hpp"
#include "pages/settings_page.hpp"

#include <gtkmm/button.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/entry.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/spinbutton.h>

#include <functional>
#include <map>
#include <memory>
#include <string>

namespace lcos {

class NetworkPage : public SettingsPage {
 public:
  NetworkPage();
  ~NetworkPage() override;
  // Also read by the sidebar and search before the page is built.
  static constexpr const char* kTitle = "Network";
  static constexpr const char* kSummary = "Wi-Fi, wired, and saved connections.";
  Glib::ustring title() const override { return kTitle; }
  Glib::ustring summary() const override { return kSummary; }
  bool has_pending() const override { return form_dirty_ || !baseline_.empty(); }
  bool commit_pending() override;
  void revert_page() override;
  bool discard_pending() override;
  std::string pending_detail() const override;
  void on_page_shown() override;
  // Selects the saved connection with this UUID, or nothing if it is gone.
  void select_connection(const std::string& uuid);
  std::string selected_uuid() const { return selected_; }

 private:
  struct Baseline {
    NetConnection connection;
    bool password = false;
    std::string secret;
  };

  void refresh(bool keep_form);
  void fill_form(const NetConnection* connection);
  void mark_form();
  bool save_form();
  NetConnection edited_connection() const;
  const NetConnection* selected() const;
  void tell(const std::string& message);
  void fill_wifi();
  const WifiNetwork* selected_wifi() const;
  void sync_wifi_buttons();
  void later(std::function<void()> action);
  Gtk::ListBoxRow* wifi_row(const WifiNetwork& network);
  Gtk::ListBoxRow* saved_row(const NetConnection& connection);
  void join(const WifiNetwork& network);
  void join_hidden();
  void add_connection();
  void toggle_saved();
  // Reads NetworkManager again shortly after a connect or scan.
  void refresh_soon();
  Gtk::Window* window();
  void run_request(const std::string& note, std::function<void(NmClient::Done)> start,
                   std::function<void()> on_ok = {});
  void sync_busy();
  void watch_manager();
 public:
  void manager_changed(const std::weak_ptr<bool>& alive);
 private:

  NmClient client_;
  NetSnapshot snapshot_;
  std::string selected_;
  std::string form_uuid_;
  bool form_dirty_ = false;
  int freeze_ = 0;
  std::map<std::string, Baseline> baseline_;

  Gtk::Label* status_ = nullptr;
  Gtk::Label* wired_ = nullptr;
  Gtk::Label* wifi_ = nullptr;
  Gtk::Label* wired_pill_ = nullptr;
  Gtk::Label* wifi_pill_ = nullptr;
  Gtk::Label* editor_title_ = nullptr;
  Gtk::ListBox list_;
  Gtk::Entry name_;
  Gtk::CheckButton autoconnect_;
  Gtk::ComboBoxText method_;
  Gtk::Entry address_;
  Gtk::SpinButton prefix_;
  Gtk::Entry gateway_;
  Gtk::Entry dns_;
  Gtk::Entry password_;
  Gtk::CheckButton show_password_;
  Gtk::Box* manual_ = nullptr;
  Gtk::Box* wifi_box_ = nullptr;
  std::string password_fetched_;
  Gtk::Box* editor_ = nullptr;
  Gtk::Widget* editor_form_ = nullptr;
  Gtk::Box* edit_buttons_ = nullptr;
  Gtk::Label* form_error_ = nullptr;
  Gtk::Label* dns_note_ = nullptr;
  bool wifi_hover_ = false;
  bool wifi_resort_ = false;
  std::vector<std::string> wifi_order_;
  void show_form_error(const std::string& message);
  Gtk::Label* plugin_note_ = nullptr;

  std::string wifi_selected_;
  Gtk::ListBox wifi_list_;
  Gtk::Label* wifi_note_ = nullptr;
  Gtk::Box* wifi_frame_ = nullptr;
  Gtk::Button* rescan_ = nullptr;
  Gtk::Button* hidden_ = nullptr;
  Gtk::Button* advanced_ = nullptr;
  Gtk::ComboBoxText method6_;
  Gtk::Entry address6_;
  Gtk::SpinButton prefix6_;
  Gtk::Entry gateway6_;
  Gtk::Entry dns6_;
  Gtk::Box* manual6_ = nullptr;
  bool soon_tick();
  sigc::connection soon_;
  int soon_left_ = 0;
  bool busy_ = false;
  bool keep_none_ = false;
  std::string notice_;
  unsigned watch_id_ = 0;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace lcos

#endif
