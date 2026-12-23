// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_OVERVIEW_PAGE_HPP
#define LCOS_OVERVIEW_PAGE_HPP

#include "backends/priv_client.hpp"
#include "backends/pulse_client.hpp"
#include "backends/xfconf_store.hpp"
#include "logic/host_info.hpp"
#include "pages/settings_page.hpp"

#include <gtkmm/button.h>
#include <gtkmm/label.h>
#include <gtkmm/scale.h>
#include <gtkmm/switch.h>
#include <gtkmm/togglebutton.h>

#include <functional>
#include <string>

namespace lcos {

class AppearancePage;
class SoundPage;
class UsersPage;

class OverviewPage : public SettingsPage {
 public:
  OverviewPage(AppearancePage& appearance, SoundPage& sound, UsersPage& users, PulseClient& pulse,
               PrivSession& session, const std::function<void(const std::string&)>& open_page,
               const std::function<void(const std::string&)>& mark_page);
  ~OverviewPage() override;
  // Also read by the sidebar and search before the page is built.
  static constexpr const char* kTitle = "Overview";
  static constexpr const char* kSummary = "";
  Glib::ustring title() const override { return kTitle; }
  Glib::ustring summary() const override { return kSummary; }
  void on_page_shown() override;
  bool discard_pending() override;

 private:
  void refresh_host();
  // Polls for the background X server and graphics lookup, then fills in
  // those two rows (review L1).
  sigc::connection host_poll_;
  void refresh_quick();
  void open(const std::string& id);
  void rename_host();
  void copy_system_info();

  AppearancePage& appearance_;
  SoundPage& sound_;
  UsersPage& users_;
  PulseClient& pulse_;
  PrivSession& session_;
  std::function<void(const std::string&)> open_page_;
  std::function<void(const std::string&)> mark_page_;
  int freeze_ = 0;
  bool volume_dragging_ = false;

  Gtk::Image* logo_ = nullptr;
  Gtk::Label* kicker_ = nullptr;
  Gtk::Label* version_ = nullptr;
  Gtk::Label* hostname_ = nullptr;
  Gtk::Label* processor_ = nullptr;
  Gtk::Label* memory_ = nullptr;
  Gtk::Label* graphics_ = nullptr;
  Gtk::Label* storage_ = nullptr;
  Gtk::Label* kernel_ = nullptr;
  Gtk::Label* xserver_ = nullptr;
  Gtk::Label* os_version_ = nullptr;
  Gtk::Label* uptime_ = nullptr;
  Gtk::Label* resolution_ = nullptr;
  Gtk::Button* copy_info_ = nullptr;
  sigc::connection copy_reset_;
  HostFacts facts_;
  Gtk::Box* dark_row_ = nullptr;
  Gtk::Switch dark_;
  Gtk::Switch autologin_;
  Gtk::Scale volume_;
  Gtk::Label* volume_value_ = nullptr;
  Gtk::ToggleButton* volume_mute_ = nullptr;
  sigc::connection pulse_connection_;
};

}  // namespace lcos

#endif
