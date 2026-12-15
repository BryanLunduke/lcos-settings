// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_BLUETOOTH_PAGE_HPP
#define LCOS_BLUETOOTH_PAGE_HPP

#include "backends/bluez_client.hpp"
#include "pages/settings_page.hpp"

#include <gtkmm/button.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/entry.h>
#include <gtkmm/label.h>
#include <gtkmm/listbox.h>
#include <gtkmm/switch.h>

#include <gtkmm/comboboxtext.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <gio/gio.h>

namespace lcos {

class BluetoothPage : public SettingsPage {
 public:
  BluetoothPage();
  ~BluetoothPage() override;
  // Also read by the sidebar and search before the page is built.
  static constexpr const char* kTitle = "Bluetooth";
  static constexpr const char* kSummary = "Turn Bluetooth on, pair devices, and send files.";
  Glib::ustring title() const override { return kTitle; }
  Glib::ustring summary() const override { return kSummary; }
  // A live page: changes take effect at once, nothing is pending.
  void on_page_shown() override;
  void refresh_soon();

 private:
  void refresh();
  void rebuild();
  void tell(const std::string& message);
  void apply_name();
  void watch_bluez();
  void run_device(const std::string& path, const std::string& note, std::function<void(BluezClient::Done)> start);
  void set_status(const std::string& text);
  bool blueman_running() const;
  const BtDevice* find(const std::string& path) const;
  void later(std::function<void()> action);
  void pair_device(const std::string& path);
  void connect_device(const std::string& path, bool on);
  void set_trust(const std::string& path, bool trusted);
  void remove_device(const std::string& path);
  Gtk::ListBoxRow* device_row(const BtDevice& device);
  void rebuild_devices();
  bool scan_tick();
  void ensure_agent();
  void rename_device(const std::string& path);
  void send_file(const std::string& path);
  bool transfer_tick();
  void sync_device_buttons();

  BluezClient client_;
  BtSnapshot snapshot_;
  std::map<std::string, std::string> busy_;
  static constexpr int kTransferStallPolls = 240;  // 2 minutes at 500 ms
  int transfer_stalled_ = 0;
  bool transfer_polling_ = false;
  bool stale_ = false;
  sigc::connection soon_;
  unsigned watch_id_ = 0;
  GDBusConnection* bus_ = nullptr;
  std::vector<unsigned> signal_ids_;
  int freeze_ = 0;
  int scans_left_ = 0;
  sigc::connection scan_timer_;
  sigc::connection transfer_timer_;
  std::string transfer_;
  std::string transfer_session_;
  std::string transfer_name_;
  unsigned long long transfer_sent_ = 0;
  unsigned long long transfer_size_ = 0;
  bool pairing_ = false;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);

  Gtk::Label* status_ = nullptr;
  Gtk::Switch powered_;
  Gtk::Switch discoverable_;
  Gtk::Entry name_;
  Gtk::ListBox devices_;
  Gtk::Button scan_;
  Gtk::ComboBoxText timeout_;
  Gtk::Label* agent_note_ = nullptr;
  Gtk::Label* name_note_ = nullptr;
  Gtk::Label* transfer_note_ = nullptr;
  Gtk::Box* body_ = nullptr;
};

}  // namespace lcos

#endif
