// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_NETWORK_DIALOGS_HPP
#define LCOS_NETWORK_DIALOGS_HPP

#include "logic/network_model.hpp"

#include <gtkmm/box.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/dialog.h>
#include <gtkmm/entry.h>
#include <gtkmm/expander.h>
#include <gtkmm/filechooserbutton.h>
#include <gtkmm/label.h>
#include <gtkmm/spinbutton.h>

#include <string>
#include <vector>

namespace lcos {

// Join: a network from the scan list (name and security are known).
// Hidden: a network that does not broadcast its name.
// Add: a new saved Wi-Fi or wired connection.
enum class ConnectionDialogMode { Join, Hidden, Add };

class ConnectionDialog : public Gtk::Dialog {
 public:
  ConnectionDialog(Gtk::Window* parent, ConnectionDialogMode mode, const ConnectionDraft& initial,
                   const std::vector<std::string>& wired_ifaces);

  // The draft built from the fields. validate() is connection_draft_error on it.
  ConnectionDraft draft() const;
  std::string validate() const;
  // Shows the dialog until the user confirms a valid draft or cancels.
  bool ask(ConnectionDraft& out);

  // For tests and screenshots.
  Gtk::ComboBoxText& security_combo() { return security_; }
  Gtk::ComboBoxText& eap_combo() { return eap_; }
  Gtk::ComboBoxText& kind_combo() { return kind_; }
  Gtk::Entry& secret_entry() { return secret_; }
  Gtk::Entry& identity_entry() { return identity_; }
  Gtk::Entry& eap_password_entry() { return eap_password_; }
  Gtk::Entry& ssid_entry() { return ssid_; }
  Gtk::CheckButton& no_ca_check() { return no_ca_; }
  Gtk::Expander& eap_more_expander() { return eap_more_; }
  bool enterprise_visible() const;
  bool secret_visible() const;

 private:
  void sync();

  ConnectionDialogMode mode_;
  ConnectionDraft initial_;
  Gtk::ComboBoxText kind_;
  Gtk::Entry name_;
  Gtk::Entry ssid_;
  Gtk::ComboBoxText security_;
  Gtk::Entry secret_;
  Gtk::CheckButton show_secret_;
  Gtk::ComboBoxText eap_;
  Gtk::ComboBoxText phase2_;
  Gtk::Entry identity_;
  Gtk::Entry anonymous_;
  Gtk::Entry eap_password_;
  Gtk::FileChooserButton ca_;
  Gtk::CheckButton no_ca_;
  Gtk::Entry domain_;
  Gtk::FileChooserButton client_cert_;
  Gtk::FileChooserButton private_key_;
  Gtk::Entry key_password_;
  Gtk::ComboBoxText iface_;
  Gtk::ComboBoxText ipv4_;
  Gtk::Entry address4_;
  Gtk::SpinButton prefix4_;
  Gtk::Entry gateway4_;
  Gtk::Entry dns4_;
  Gtk::ComboBoxText ipv6_;
  Gtk::Entry address6_;
  Gtk::SpinButton prefix6_;
  Gtk::Entry gateway6_;
  Gtk::Entry dns6_;
  Gtk::CheckButton autoconnect_;
  Gtk::Expander ip_expander_;
  Gtk::CheckButton show_eap_password_;
  Gtk::Expander eap_more_;
  Gtk::Label error_;
  Gtk::Box* name_box_ = nullptr;
  Gtk::Box* wifi_box_ = nullptr;
  Gtk::Box* secret_box_ = nullptr;
  Gtk::Box* eap_box_ = nullptr;
  Gtk::Box* password_box_ = nullptr;
  Gtk::Box* eap_password_box_ = nullptr;
  Gtk::Box* tls_box_ = nullptr;
  Gtk::Box* wired_box_ = nullptr;
  Gtk::Box* manual4_ = nullptr;
  Gtk::Box* manual6_ = nullptr;
  Gtk::Label* security_value_ = nullptr;
};

}  // namespace lcos

#endif
