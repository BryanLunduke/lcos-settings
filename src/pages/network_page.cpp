// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/network_page.hpp"
#include "i18n.hpp"

#include "logic/sample.hpp"
#include "pages/network_dialogs.hpp"
#include "ui_util.hpp"

#include <glibmm/main.h>

#include <gtkmm/filechooserdialog.h>
#include <gtkmm/scrolledwindow.h>

#include <fstream>

namespace lcos {
namespace {

Gtk::Image* small_icon(const char* name, const char* fallback = nullptr) {
  auto* image = Gtk::manage(new Gtk::Image());
  image->set_pixel_size(24);
  image->set_valign(Gtk::ALIGN_CENTER);
  if (auto pixbuf = load_legacy_pixbuf(name, 24)) {
    image->set(pixbuf);
  } else if (fallback != nullptr) {
    if (auto other = load_legacy_pixbuf(fallback, 24)) {
      image->set(other);
    }
  }
  return image;
}

// Icon, a dim kind ("Wired"), the connection name, and one state pill.
// The names share one width, so the pills of both rows start at the same x
// even when one row has no connection name.
Gtk::Box* link_row(const char* icon, const char* caption, Gtk::Label** title, Gtk::Label** pill,
                   const Glib::RefPtr<Gtk::SizeGroup>& names) {
  auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
  row->set_margin_top(2);
  row->set_margin_bottom(2);
  auto* kind = make_label(caption);
  kind->get_style_context()->add_class("lcos-faint");
  kind->set_size_request(56, -1);
  *title = make_label("—");
  (*title)->get_style_context()->add_class("lcos-strong");
  (*title)->set_ellipsize(Pango::ELLIPSIZE_END);
  names->add_widget(**title);
  *pill = make_pill({"—", PillTone::Neutral});
  row->pack_start(*small_icon(icon), Gtk::PACK_SHRINK);
  row->pack_start(*kind, Gtk::PACK_SHRINK);
  row->pack_start(**title, Gtk::PACK_SHRINK);
  row->pack_start(**pill, Gtk::PACK_SHRINK);
  return row;
}

const char* connection_icon(const NetConnection& connection) {
  if (connection.wifi) {
    return "network-wireless";
  }
  if (connection.vpn || connection.type == "wireguard") {
    return "network-vpn";
  }
  return "network-wired";
}

Gtk::ScrolledWindow* row_scroll(Gtk::ListBox& list) {
  auto* scroll = Gtk::manage(new Gtk::ScrolledWindow());
  scroll->get_style_context()->add_class("lcos-list");
  // The list is as tall as its rows and only the page scrolls, so the
  // mouse wheel is never caught by a small inner box (TEST-PASS L17).
  scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_NEVER);
  scroll->set_shadow_type(Gtk::SHADOW_IN);

  scroll->add(list);
  return scroll;
}

}  // namespace

NetworkPage::NetworkPage()
    : autoconnect_(_("Connect _automatically"), true),
      prefix_(Gtk::Adjustment::create(24, 0, 32, 1, 4)),
      show_password_(_("_Show password"), true),
      prefix6_(Gtk::Adjustment::create(64, 1, 128, 1, 8)) {
  begin_mnemonic_page();
  auto* scroll = Gtk::manage(new Gtk::ScrolledWindow());
  prepare_page_scroll(*scroll);
  auto* page = make_vbox(8);
  scroll->add(*page);
  pack_start(*scroll, Gtk::PACK_EXPAND_WIDGET);

  auto* banner = make_empty_state("network-wired", "Looking for NetworkManager…", &status_);
  page->pack_start(*banner, Gtk::PACK_SHRINK);
  page->set_margin_bottom(16);
  auto* links = make_vbox(4);
  auto link_names = Gtk::SizeGroup::create(Gtk::SIZE_GROUP_HORIZONTAL);
  links->pack_start(*link_row("network-wired", "Wired", &wired_, &wired_pill_, link_names), Gtk::PACK_SHRINK);
  links->pack_start(*link_row("network-wireless", "Wi-Fi", &wifi_, &wifi_pill_, link_names),
                    Gtk::PACK_SHRINK);
  page->pack_start(*make_frame(_("Status"), *links), Gtk::PACK_SHRINK);

  // Each row carries its own Connect or Disconnect; double-click still joins.
  wifi_list_.set_selection_mode(Gtk::SELECTION_NONE);
  wifi_list_.set_activate_on_single_click(false);
  set_accessible_name(wifi_list_, "Wi-Fi networks");
  auto* wifi_body = make_vbox(8);
  wifi_body->pack_start(*row_scroll(wifi_list_), Gtk::PACK_SHRINK);
  auto* wifi_buttons = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  wifi_buttons->get_style_context()->add_class("lcos-actions");
  rescan_ = Gtk::manage(new Gtk::Button("Re_scan", true));
  hidden_ = Gtk::manage(new Gtk::Button("_Hidden network…", true));
  wifi_buttons->pack_start(*rescan_, Gtk::PACK_SHRINK);
  wifi_buttons->pack_start(*hidden_, Gtk::PACK_SHRINK);
  // The full editor for what this page does not cover (TEST-PASS follow-up).
  advanced_ = make_advanced_button(_("Advanced…"), AdvancedTool::Network,
                                   [this](const std::string& error) { tell(error); });
  wifi_buttons->pack_end(*advanced_, Gtk::PACK_SHRINK);
  wifi_body->pack_start(*wifi_buttons, Gtk::PACK_SHRINK);
  wifi_note_ = make_note(_("Saved networks join without asking again."));
  wifi_body->pack_start(*wifi_note_, Gtk::PACK_SHRINK);
  wifi_frame_ = make_frame(_("Wi-Fi networks"), *wifi_body);
  page->pack_start(*wifi_frame_, Gtk::PACK_SHRINK);
  wifi_list_.signal_row_activated().connect([this](Gtk::ListBoxRow* row) {
    wifi_selected_ = std::string(row->get_name());
    if (const WifiNetwork* network = selected_wifi()) {
      if (!network->active) {
        join(*network);
      }
    }
  });
  rescan_->signal_clicked().connect([this] {
    const std::string error = client_.request_scan();
    if (!error.empty()) {
      tell(error);
      return;
    }
    wifi_note_->set_text(_("Scanning… the list updates in a few seconds."));
    refresh_soon();
  });
  hidden_->signal_clicked().connect([this] { join_hidden(); });
  wifi_list_.add_events(Gdk::ENTER_NOTIFY_MASK | Gdk::LEAVE_NOTIFY_MASK);
  wifi_list_.signal_enter_notify_event().connect([this](GdkEventCrossing*) {
    wifi_hover_ = true;
    return false;
  });
  wifi_list_.signal_leave_notify_event().connect([this](GdkEventCrossing* event) {
    if (event->detail == GDK_NOTIFY_INFERIOR) {
      return false;
    }
    wifi_hover_ = false;
    if (wifi_resort_) {
      wifi_resort_ = false;
      later([this] {
        snapshot_.wifi = sorted_wifi(snapshot_.wifi);
        fill_wifi();
      });
    }
    return false;
  });

  list_.set_selection_mode(Gtk::SELECTION_SINGLE);
  list_.get_style_context()->add_class("lcos-select");
  set_accessible_name(list_, "Network connections");
  auto* list_scroll = row_scroll(list_);

  method_.append("auto", _("Automatic (DHCP)"));
  method_.append("manual", _("Manual"));
  method_.append("link-local", _("Link-local only"));
  method_.append("disabled", _("Disabled"));
  method6_.append("auto", _("Automatic"));
  method6_.append("dhcp", _("Automatic, DHCPv6 only"));
  method6_.append("manual", _("Manual"));
  method6_.append("link-local", _("Link-local only"));
  method6_.append("disabled", _("Disabled"));
  address6_.set_hexpand(true);
  gateway6_.set_hexpand(true);
  dns6_.set_hexpand(true);
  prefix6_.set_numeric(true);
  prefix6_.set_digits(0);
  name_.set_hexpand(true);
  address_.set_hexpand(true);
  gateway_.set_hexpand(true);
  dns_.set_hexpand(true);
  password_.set_hexpand(true);
  password_.set_visibility(false);
  prefix_.set_numeric(true);
  prefix_.set_digits(0);

  editor_ = make_vbox(8);
  editor_title_ = make_label("");
  editor_title_->get_style_context()->add_class("lcos-strong");
  editor_title_->set_margin_top(4);
  editor_->pack_start(*editor_title_, Gtk::PACK_SHRINK);
  FormGrid form;
  form.add(_("Name"), name_);
  form.add_control(autoconnect_);
  form.add(_("IPv4"), method_);
  manual_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
  FormGrid manual_form;
  manual_form.add(_("Address"), address_);
  prefix_.set_tooltip_text(_("The network size. 24 is the same as the mask 255.255.255.0."));
  manual_form.add(_("Subnet size"), prefix_);
  manual_form.add(_("Gateway"), gateway_);
  manual_form.add("DNS", dns_);
  manual_->add(manual_form.grid());
  form.add_full(*manual_);
  form.add(_("IPv6"), method6_);
  manual6_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
  FormGrid manual6_form;
  manual6_form.add(_("IPv6 address"), address6_);
  manual6_form.add(_("IPv6 prefix"), prefix6_);
  manual6_form.add(_("IPv6 gateway"), gateway6_);
  manual6_form.add(_("IPv6 DNS"), dns6_);
  manual6_->add(manual6_form.grid());
  form.add_full(*manual6_);
  wifi_box_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
  FormGrid wifi_form;
  wifi_form.add(_("Password"), password_);
  wifi_form.add_control(show_password_);
  wifi_box_->add(wifi_form.grid());
  form.add_full(*wifi_box_);
  editor_->pack_start(form.grid(), Gtk::PACK_SHRINK);
  auto* buttons = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  buttons->get_style_context()->add_class("lcos-actions");
  auto* forget = Gtk::manage(new Gtk::Button("_Forget", true));
  auto* add = Gtk::manage(new Gtk::Button("_Add connection…", true));
  auto* import_vpn = Gtk::manage(new Gtk::Button("Import _VPN…", true));
  buttons->pack_start(*forget, Gtk::PACK_SHRINK);
  editor_form_ = &form.grid();
  edit_buttons_ = buttons;
  // Mistakes in the form are shown here, next to it, not in a message box
  // (TEST-PASS L21).
  form_error_ = make_label("");
  form_error_->get_style_context()->add_class("lcos-error");
  form_error_->set_line_wrap(true);
  form_error_->set_no_show_all(true);
  editor_->pack_start(*form_error_, Gtk::PACK_SHRINK);
  editor_->pack_start(*buttons, Gtk::PACK_SHRINK);
  auto* list_buttons = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  list_buttons->get_style_context()->add_class("lcos-actions");
  list_buttons->pack_start(*add, Gtk::PACK_SHRINK);
  list_buttons->pack_start(*import_vpn, Gtk::PACK_SHRINK);
  plugin_note_ = make_note(_("OpenVPN and WireGuard import need those NetworkManager plugins."));
  plugin_note_->set_no_show_all(true);
  editor_->pack_start(*plugin_note_, Gtk::PACK_SHRINK);
  dns_note_ = make_note(_("DNS servers entered here are used only with this connection."));
  editor_->pack_start(*dns_note_, Gtk::PACK_SHRINK);

  auto* saved = make_vbox(8);
  saved->pack_start(*list_scroll, Gtk::PACK_SHRINK);
  saved->pack_start(*list_buttons, Gtk::PACK_SHRINK);
  saved->pack_start(*editor_, Gtk::PACK_SHRINK);
  page->pack_start(*make_frame(_("Saved connections"), *saved), Gtk::PACK_SHRINK);

  list_.signal_row_selected().connect([this](Gtk::ListBoxRow* row) {
    if (freeze_ > 0) {
      return;
    }
    selected_ = row != nullptr ? std::string(row->get_name()) : std::string();
    keep_none_ = false;
    form_dirty_ = false;
    fill_form(selected());
  });
  auto edited = [this] { mark_form(); };
  name_.signal_changed().connect(edited);
  address_.signal_changed().connect(edited);
  gateway_.signal_changed().connect(edited);
  dns_.signal_changed().connect(edited);
  password_.signal_changed().connect(edited);
  prefix_.signal_value_changed().connect(edited);
  address6_.signal_changed().connect(edited);
  gateway6_.signal_changed().connect(edited);
  dns6_.signal_changed().connect(edited);
  prefix6_.signal_value_changed().connect(edited);
  method6_.signal_changed().connect([this] {
    manual6_->set_visible(method6_.get_active_id() == "manual");
    mark_form();
  });
  add->signal_clicked().connect([this] { add_connection(); });
  method_.signal_changed().connect([this] {
    manual_->set_visible(method_.get_active_id() == "manual");
    mark_form();
  });
  autoconnect_.signal_toggled().connect(edited);
  // The saved password is fetched only when asked for (CODE-REVIEW #6):
  // browsing the page never prompts for it or puts it in a widget.
  show_password_.signal_toggled().connect([this] {
    password_.set_visibility(show_password_.get_active());
    if (show_password_.get_active() && password_.get_text_length() == 0 && !form_uuid_.empty() &&
        snapshot_.available) {
      std::string secret;
      if (settings_sample()) {
        secret = "sample-secret";
      } else if (!client_.wifi_password(form_uuid_, secret).empty()) {
        secret.clear();
      }
      if (!secret.empty()) {
        Freeze freeze(freeze_);
        password_.set_text(secret);
        password_fetched_ = secret;
      }
    }
  });
  forget->signal_clicked().connect([this] {
    const NetConnection* connection = selected();
    if (connection == nullptr) {
      return;
    }
    if (!confirm_action(*this, "Forget " + connection->name + "?",
                        "This removes the saved connection.", "_Forget")) {
      return;
    }
    const std::string error = client_.forget(connection->uuid);
    if (!error.empty()) {
      tell(error);
      return;
    }
    baseline_.erase(connection->uuid);
    if (selected_ == connection->uuid) {
      selected_.clear();
      form_uuid_.clear();
      form_dirty_ = false;
    }
    pending_changed.emit();
    refresh(false);
  });
  import_vpn->signal_clicked().connect([this] {
    Gtk::FileChooserDialog dialog(_("Import VPN"), Gtk::FILE_CHOOSER_ACTION_OPEN);
    if (auto* parent = dynamic_cast<Gtk::Window*>(get_toplevel())) {
      dialog.set_transient_for(*parent);
    }
    dialog.add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
    dialog.add_button(_("_Import"), Gtk::RESPONSE_ACCEPT);
    auto filter = Gtk::FileFilter::create();
    filter->set_name("OpenVPN and WireGuard");
    filter->add_pattern("*.ovpn");
    filter->add_pattern("*.conf");
    dialog.add_filter(filter);
    if (dialog.run() != Gtk::RESPONSE_ACCEPT) {
      return;
    }
    const std::string path = dialog.get_filename();
    dialog.hide();
    std::ifstream input(path);
    if (!input) {
      tell(_("That file could not be read."));
      return;
    }
    const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    const VpnFile file = parse_vpn_file(text, path);
    if (file.kind == VpnKind::OpenVpn && !snapshot_.plugins.openvpn) {
      tell(_("The NetworkManager OpenVPN plugin is not installed."));
      return;
    }
    if (file.kind == VpnKind::WireGuard && !snapshot_.plugins.wireguard) {
      tell(_("NetworkManager's WireGuard support is not installed."));
      return;
    }
    const std::string name = vpn_connection_name(path);
    run_request("Saving " + name + "…", [this, file, name](NmClient::Done done) {
      client_.import_vpn_async(file, name, std::move(done));
    });
  });
  show_all();
  manual_->hide();
  manual6_->hide();
  if (settings_sample()) {
    refresh(false);
  } else {
    fill_form(nullptr);
    // Opening the page must not wait for NetworkManager (CODE-REVIEW #5):
    // the list fills in when the shared client is ready.
    std::weak_ptr<bool> alive = alive_;
    NmClient::prepare_shared([this, alive] {
      if (!alive.expired()) {
        refresh(form_dirty_);
      }
    });
  }
  watch_manager();
}

NetworkPage::~NetworkPage() {
  alive_.reset();
  if (watch_id_ != 0) {
    g_bus_unwatch_name(watch_id_);
  }
}

// The page follows NetworkManager starting and stopping, so a stopped
// service never leaves "Connected" rows and live Connect buttons behind.
void NetworkPage::watch_manager() {
  if (settings_sample()) {
    return;
  }
  using Watch = std::pair<NetworkPage*, std::weak_ptr<bool>>;
  watch_id_ = g_bus_watch_name(
      G_BUS_TYPE_SYSTEM, "org.freedesktop.NetworkManager", G_BUS_NAME_WATCHER_FLAGS_NONE,
      [](GDBusConnection*, const gchar*, const gchar*, gpointer user) {
        auto* watch = static_cast<Watch*>(user);
        if (!watch->second.expired()) {
          watch->first->manager_changed(watch->second);
        }
      },
      [](GDBusConnection*, const gchar*, gpointer user) {
        auto* watch = static_cast<Watch*>(user);
        if (!watch->second.expired()) {
          watch->first->manager_changed(watch->second);
        }
      },
      new Watch(this, alive_), [](gpointer user) { delete static_cast<Watch*>(user); });
}

void NetworkPage::manager_changed(const std::weak_ptr<bool>& alive) {
  if (alive.expired() || !get_mapped()) {
    return;
  }
  refresh(form_dirty_);
}

void NetworkPage::on_page_shown() { refresh(form_dirty_); }

void NetworkPage::select_connection(const std::string& uuid) {
  if (form_dirty_) {
    return;  // never drop an edit in progress
  }
  snapshot_ = client_.snapshot(settings_sample());
  selected_.clear();
  for (const auto& connection : snapshot_.connections) {
    if (connection.uuid == uuid) {
      selected_ = uuid;
    }
  }
  // A UUID that is not saved (any more) leaves nothing selected rather
  // than quietly opening some other connection.
  keep_none_ = selected_.empty();
  refresh(false);
}

Gtk::Window* NetworkPage::window() { return dynamic_cast<Gtk::Window*>(get_toplevel()); }

const WifiNetwork* NetworkPage::selected_wifi() const {
  for (const auto& network : snapshot_.wifi) {
    if (network.ssid == wifi_selected_) {
      return &network;
    }
  }
  return nullptr;
}

void NetworkPage::sync_wifi_buttons() {
  const bool ready = snapshot_.available && snapshot_.wifi_device && !busy_;
  rescan_->set_sensitive(ready);
  hidden_->set_sensitive(ready);
}

// Row buttons run after their click returns, because the action rebuilds
// the list and so destroys the row that was clicked.
void NetworkPage::later(std::function<void()> action) {
  Glib::signal_idle().connect_once(sigc::track_obj(action, *this));
}

Gtk::ListBoxRow* NetworkPage::wifi_row(const WifiNetwork& network) {
  const std::string icon = wifi_signal_icon(network.strength);
  RowParts parts = make_action_row(small_icon(icon.c_str(), "network-wireless"), network.ssid, wifi_pills(network),
                                   wifi_row_summary(network));
  parts.row->set_name(network.ssid);
  // No row tooltip (TEST-PASS L25): it lingered over dialogs, and the row
  // already shows the security and band.
  const bool ready = snapshot_.available && snapshot_.wifi_device;
  const std::string ssid = network.ssid;
  if (network.active) {
    if (!network.saved_uuid.empty()) {
      auto* off = make_row_button(_("Disconnect"), "Disconnect from " + ssid);
      off->set_sensitive(ready);
      const std::string uuid = network.saved_uuid;
      off->signal_clicked().connect([this, uuid] {
        later([this, uuid] {
          run_request("Disconnecting…", [this, uuid](NmClient::Done done) {
            client_.disconnect_async(uuid, std::move(done));
          });
        });
      });
      parts.actions->pack_start(*off, Gtk::PACK_SHRINK);
    }
  } else {
    auto* on = make_row_button(_("Connect"), "Connect to " + ssid);
    on->set_sensitive(ready);
    on->signal_clicked().connect([this, ssid] {
      later([this, ssid] {
        wifi_selected_ = ssid;
        if (const WifiNetwork* current = selected_wifi()) {
          join(*current);
        }
      });
    });
    parts.actions->pack_start(*on, Gtk::PACK_SHRINK);
  }
  return parts.row;
}

Gtk::ListBoxRow* NetworkPage::saved_row(const NetConnection& connection) {
  RowParts parts = make_action_row(small_icon(connection_icon(connection), "network-wired"), connection.name,
                                   connection_pills(connection), connection_row_summary(connection));
  parts.row->set_name(connection.uuid);
  const std::string uuid = connection.uuid;
  auto* toggle = make_row_button(connection.active ? "Disconnect" : "Connect",
                                 (connection.active ? "Disconnect " : "Connect ") + connection.name);
  toggle->set_sensitive(snapshot_.available);
  toggle->signal_clicked().connect([this, uuid] {
    later([this, uuid] {
      // Same as choosing the row, then its Connect.
      for (auto* child : list_.get_children()) {
        if (child->get_name() == uuid) {
          list_.select_row(*static_cast<Gtk::ListBoxRow*>(child));
        }
      }
      if (selected_ == uuid) {
        toggle_saved();
      }
    });
  });
  parts.actions->pack_start(*toggle, Gtk::PACK_SHRINK);
  return parts.row;
}

void NetworkPage::fill_wifi() {
  Freeze freeze(freeze_);
  // While the pointer is over the list, rows keep their places so a click
  // lands on the row it was aimed at (TEST-PASS L18). The usual order comes
  // back when the pointer leaves.
  if (wifi_hover_ && !wifi_order_.empty()) {
    keep_wifi_order(snapshot_.wifi, wifi_order_);
    wifi_resort_ = true;
  }
  wifi_order_.clear();
  for (const auto& network : snapshot_.wifi) {
    wifi_order_.push_back(wifi_order_key(network));
  }
  for (auto* child : wifi_list_.get_children()) {
    wifi_list_.remove(*child);
  }
  for (const auto& network : snapshot_.wifi) {
    wifi_list_.append(*wifi_row(network));
  }
  wifi_list_.show_all();
  fit_list_height(wifi_list_, 100000);
  if (!snapshot_.available) {
    wifi_note_->set_text(_("Wi-Fi needs NetworkManager."));
  } else if (!snapshot_.wifi_device) {
    wifi_note_->set_text(_("No Wi-Fi adapter was found."));
  } else if (!snapshot_.wifi_enabled) {
    wifi_note_->set_text(_("Wi-Fi is turned off."));
  } else if (snapshot_.wifi.empty()) {
    wifi_note_->set_text(_("No networks found yet. Press Rescan to look again."));
  } else if (!notice_.empty()) {
    wifi_note_->set_text(notice_);
  } else if (soon_left_ == 0) {
    wifi_note_->set_text(_("Saved networks join without asking again."));
  }
  sync_wifi_buttons();
}

bool NetworkPage::soon_tick() {
  refresh(true);
  if (--soon_left_ <= 0) {
    soon_left_ = 0;
    fill_wifi();
    return false;
  }
  return true;
}

void NetworkPage::refresh_soon() {
  refresh(form_dirty_);
  soon_.disconnect();
  soon_left_ = 3;
  soon_ = Glib::signal_timeout().connect_seconds(sigc::mem_fun(*this, &NetworkPage::soon_tick), 2);
}

void NetworkPage::join(const WifiNetwork& network) {
  if (network.active) {
    return;
  }
  if (busy_) {
    return;
  }
  if (!network.saved_uuid.empty()) {
    const WifiNetwork copy = network;
    run_request("Joining " + network.ssid + "…", [this, copy](NmClient::Done done) {
      client_.activate_async(copy.saved_uuid, copy.device_path, copy.ap_path, std::move(done));
    });
  } else {
    ConnectionDraft draft;
    draft.kind = "wifi";
    draft.ssid = network.ssid;
    draft.ssid_bytes = network.ssid_bytes;
    draft.security = network.security;
    if (wifi_needs_secret(network.security) || network.security == WifiSecurity::Enterprise) {
      ConnectionDialog dialog(window(), ConnectionDialogMode::Join, draft, {});
      if (!dialog.ask(draft)) {
        return;
      }
    }
    const WifiNetwork copy = network;
    run_request("Joining " + network.ssid + "…", [this, copy, draft](NmClient::Done done) {
      client_.connect_wifi_async(copy, draft, std::move(done));
    });
  }
}

void NetworkPage::join_hidden() {
  ConnectionDraft draft;
  draft.kind = "wifi";
  draft.hidden = true;
  draft.security = WifiSecurity::WpaPsk;
  ConnectionDialog dialog(window(), ConnectionDialogMode::Hidden, draft, {});
  if (!dialog.ask(draft)) {
    return;
  }
  WifiNetwork network;
  network.ssid = draft.ssid;
  run_request("Joining " + draft.ssid + "…", [this, network, draft](NmClient::Done done) {
    client_.connect_wifi_async(network, draft, std::move(done));
  });
}

void NetworkPage::add_connection() {
  std::vector<std::string> wired;
  for (const auto& link : snapshot_.links) {
    if (link.kind == "wired" && !link.iface.empty()) {
      wired.push_back(link.iface);
    }
  }
  ConnectionDraft draft;
  draft.kind = snapshot_.wifi_device ? "wifi" : "ethernet";
  draft.security = WifiSecurity::WpaPsk;
  ConnectionDialog dialog(window(), ConnectionDialogMode::Add, draft, wired);
  if (!dialog.ask(draft)) {
    return;
  }
  auto uuid = std::make_shared<std::string>();
  run_request(
      "Saving the connection…",
      [this, draft, uuid](NmClient::Done done) { client_.add_async(draft, std::move(done), uuid.get()); },
      [this, uuid] {
        selected_ = *uuid;
        refresh(false);
      });
}

void NetworkPage::toggle_saved() {
  const NetConnection* connection = selected();
  if (connection == nullptr) {
    return;
  }
  if (form_dirty_ && !save_form()) {
    return;
  }
  connection = selected();
  if (connection == nullptr) {
    return;
  }
  const std::string uuid = connection->uuid;
  if (connection->active) {
    run_request("Disconnecting…", [this, uuid](NmClient::Done done) {
      client_.disconnect_async(uuid, std::move(done));
    });
  } else {
    run_request("Connecting " + connection->name + "…", [this, uuid](NmClient::Done done) {
      client_.activate_async(uuid, {}, {}, std::move(done));
    });
  }
}

// One NetworkManager request at a time. The page stays responsive but its
// actions are off until the reply (or the timeout) comes back; the reply is
// dropped if the page has gone away meanwhile.
void NetworkPage::run_request(const std::string& note, std::function<void(NmClient::Done)> start,
                              std::function<void()> on_ok) {
  if (busy_) {
    return;
  }
  busy_ = true;
  notice_ = note;
  sync_busy();
  const std::weak_ptr<bool> alive = alive_;
  start([this, alive, on_ok](const NmResult& result) {
    if (alive.expired()) {
      return;
    }
    busy_ = false;
    notice_.clear();
    if (result.timed_out) {
      notice_ = result.error;
    } else if (!result.error.empty()) {
      tell(result.error);
    } else if (on_ok) {
      on_ok();
    }
    sync_busy();
    refresh_soon();
  });
}

void NetworkPage::sync_busy() {
  wifi_list_.set_sensitive(!busy_);
  list_.set_sensitive(!busy_);
  if (editor_ != nullptr) {
    editor_->set_sensitive(!busy_);
  }
  sync_wifi_buttons();
  if (wifi_note_ != nullptr && !notice_.empty()) {
    wifi_note_->set_text(notice_);
  }
}

void NetworkPage::tell(const std::string& message) { report_error(*this, "Network", message); }

void NetworkPage::show_form_error(const std::string& message) {
  form_error_->set_text(message);
  form_error_->show();
  if (!get_mapped()) {
    tell(message);  // kept from another page or on Close: say it there
  }
}

const NetConnection* NetworkPage::selected() const {
  for (const auto& connection : snapshot_.connections) {
    if (connection.uuid == selected_) {
      return &connection;
    }
  }
  return nullptr;
}

void NetworkPage::mark_form() {
  if (freeze_ > 0 || form_uuid_.empty()) {
    return;
  }
  form_error_->hide();
  if (!form_dirty_) {
    form_dirty_ = true;
    pending_changed.emit();
  }
}

NetConnection NetworkPage::edited_connection() const {
  NetConnection edited;
  if (const NetConnection* current = selected()) {
    edited = *current;
  }
  edited.uuid = form_uuid_;
  edited.name = name_.get_text();
  edited.autoconnect = autoconnect_.get_active();
  const std::string method = method_.get_active_id();
  edited.ipv4_method = method.empty() ? edited.ipv4_method : std::string(method);
  edited.addresses.clear();
  edited.gateway.clear();
  edited.dns.clear();
  if (edited.ipv4_method == "manual") {
    NetAddress address;
    std::string host = address_.get_text();
    int prefix = static_cast<int>(prefix_.get_value());
    if (host.find('/') != std::string::npos) {
      ipv4_cidr_ok(host, &host, &prefix);
    }
    address.address = host;
    address.prefix = prefix;
    edited.addresses.push_back(address);
    edited.gateway = gateway_.get_text();
    edited.dns = split_dns_list(dns_.get_text());
  }
  const std::string method6 = method6_.get_active_id();
  edited.ipv6_method = method6.empty() ? edited.ipv6_method : std::string(method6);
  edited.addresses6.clear();
  edited.gateway6.clear();
  edited.dns6.clear();
  if (edited.ipv6_method == "manual") {
    NetAddress address;
    std::string host = address6_.get_text();
    int prefix = static_cast<int>(prefix6_.get_value());
    const auto slash = host.find('/');
    if (slash != std::string::npos) {
      try {
        prefix = std::stoi(host.substr(slash + 1));
      } catch (const std::exception&) {
      }
      host = host.substr(0, slash);
    }
    address.address = host;
    address.prefix = prefix;
    edited.addresses6.push_back(address);
    edited.gateway6 = gateway6_.get_text();
    edited.dns6 = split_dns_list(dns6_.get_text());
  }
  return edited;
}

bool NetworkPage::save_form() {
  if (form_uuid_.empty()) {
    return true;
  }
  const NetConnection edited = edited_connection();
  if (edited.name.empty()) {
    show_form_error(_("The connection needs a name."));
    return false;
  }
  Ipv4Edit check;
  check.method = edited.ipv4_method;
  if (!edited.addresses.empty()) {
    check.address = edited.addresses.front().address;
    check.prefix = edited.addresses.front().prefix;
  }
  check.gateway = edited.gateway;
  check.dns = format_dns_list(edited.dns);
  std::string invalid = ipv4_edit_error(check);
  if (invalid.empty()) {
    Ipv6Edit six;
    six.method = edited.ipv6_method;
    if (!edited.addresses6.empty()) {
      six.address = edited.addresses6.front().address;
      six.prefix = edited.addresses6.front().prefix;
    }
    six.gateway = edited.gateway6;
    six.dns = format_dns_list(edited.dns6);
    invalid = ipv6_edit_error(six);
  }
  if (!invalid.empty()) {
    show_form_error(invalid);
    return false;
  }
  // Empty means unchanged, and so does the shown saved password itself.
  const bool set_password = edited.wifi && password_.get_text_length() > 0 &&
                            std::string(password_.get_text()) != password_fetched_;
  if (baseline_.count(edited.uuid) == 0) {
    if (const NetConnection* current = selected()) {
      Baseline baseline;
      baseline.connection = *current;
      if (set_password) {
        std::string secret;
        if (client_.wifi_password(edited.uuid, secret).empty()) {
          baseline.password = true;
          baseline.secret = secret;
        }
      }
      baseline_[edited.uuid] = baseline;
    }
  }
  const std::string error = client_.save(edited, password_.get_text(), set_password);
  if (!error.empty()) {
    show_form_error(error);
    return false;
  }
  form_error_->hide();
  form_dirty_ = false;
  pending_changed.emit();
  refresh(false);
  return true;
}

void NetworkPage::fill_form(const NetConnection* connection) {
  Freeze freeze(freeze_);
  const bool have = connection != nullptr;
  editor_->set_sensitive(have && snapshot_.available);
  form_error_->hide();
  editor_form_->set_visible(have);
  edit_buttons_->set_visible(have);
  dns_note_->set_visible(have);
  if (!have) {
    form_uuid_.clear();
    name_.set_text("");
    password_.set_text("");
    manual_->hide();
    manual6_->hide();
    wifi_box_->hide();
    editor_title_->set_text(_("Choose a saved connection above to change it."));
    editor_title_->get_style_context()->remove_class("lcos-strong");
    editor_title_->get_style_context()->add_class("lcos-dim");
    editor_->set_sensitive(true);
    return;
  }
  editor_title_->get_style_context()->remove_class("lcos-dim");
  editor_title_->get_style_context()->add_class("lcos-strong");
  editor_title_->set_text("Edit " + connection->name);
  const std::string method6 = connection->ipv6_method.empty() ? "auto" : connection->ipv6_method;
  method6_.set_active_id(method6);
  if (method6_.get_active_id().empty()) {
    method6_.append(method6, method6 == "ignore" ? "Not managed by NetworkManager" : method6);
    method6_.set_active_id(method6);
  }
  manual6_->set_visible(method6_.get_active_id() == "manual");
  if (!connection->addresses6.empty()) {
    address6_.set_text(connection->addresses6.front().address);
    prefix6_.set_value(connection->addresses6.front().prefix);
  } else {
    address6_.set_text("");
    prefix6_.set_value(64);
  }
  gateway6_.set_text(connection->gateway6);
  dns6_.set_text(format_dns_list(connection->dns6));
  form_uuid_ = connection->uuid;
  name_.set_text(connection->name);
  autoconnect_.set_active(connection->autoconnect);
  const std::string method = connection->ipv4_method.empty() ? "auto" : connection->ipv4_method;
  method_.set_active_id(method);
  if (method_.get_active_id().empty()) {
    method_.append(method, method);
    method_.set_active_id(method);
  }
  manual_->set_visible(method_.get_active_id() == "manual");
  if (!connection->addresses.empty()) {
    address_.set_text(connection->addresses.front().address);
    prefix_.set_value(connection->addresses.front().prefix);
  } else {
    address_.set_text("");
    prefix_.set_value(24);
  }
  gateway_.set_text(connection->gateway);
  dns_.set_text(format_dns_list(connection->dns));
  // Only networks with a password get the field; an open network is not
  // turned into a WPA one by typing here (CODE-REVIEW #7).
  const WifiClass kind = wifi_class_for_key_mgmt(connection->key_mgmt);
  wifi_box_->set_visible(connection->wifi && kind != WifiClass::Open);
  password_.set_text("");
  password_fetched_.clear();
  password_.set_placeholder_text(_("Leave empty to keep the saved password"));
  show_password_.set_active(false);
  password_.set_visibility(false);
}

void NetworkPage::refresh(bool keep_form) {
  snapshot_ = client_.snapshot(settings_sample());
  if (!snapshot_.available) {
    status_->set_text(snapshot_.error.empty() ? "NetworkManager is not running." : snapshot_.error);
    if (auto* banner = status_->get_parent()) {
      banner->show();
    }
    wired_->set_text("");
    wifi_->set_text("");
    set_pill(*wired_pill_, {"Unavailable", PillTone::Neutral});
    set_pill(*wifi_pill_, {"Unavailable", PillTone::Neutral});
    editor_->set_sensitive(false);
  } else {
    status_->set_text("");
    if (auto* banner = status_->get_parent()) {
      banner->hide();
    }
    bool saw_wired = false;
    bool saw_wifi = false;
    for (const auto& link : snapshot_.links) {
      if (link.kind == "wifi" && !saw_wifi) {
        wifi_->set_text(link_title(link));
        set_pill(*wifi_pill_, link_pill(link));
        wifi_->set_tooltip_text(link_status_text(link));
        saw_wifi = true;
      } else if (link.kind != "wifi" && !saw_wired) {
        wired_->set_text(link_title(link));
        set_pill(*wired_pill_, link_pill(link));
        wired_->set_tooltip_text(link_status_text(link));
        saw_wired = true;
      }
    }
    if (!saw_wired) {
      wired_->set_text("");
      set_pill(*wired_pill_, {"No device", PillTone::Neutral});
    }
    if (!saw_wifi) {
      wifi_->set_text("");
      set_pill(*wifi_pill_, {"No device", PillTone::Neutral});
    }
    editor_->set_sensitive(true);
  }
  // Only say something when an import would fail, and say what to
  // install (TEST-PASS L20).
  std::string plugins;
  if (snapshot_.available && !snapshot_.plugins.openvpn) {
    plugins = "To import OpenVPN files, install network-manager-openvpn. ";
  }
  if (snapshot_.available && !snapshot_.plugins.wireguard) {
    plugins += "WireGuard files cannot be imported on this computer.";
  }
  plugin_note_->set_text(plugins);
  plugin_note_->set_visible(!plugins.empty());
  Freeze freeze(freeze_);
  for (auto* child : list_.get_children()) {
    list_.remove(*child);
  }
  for (const auto& connection : snapshot_.connections) {
    list_.append(*saved_row(connection));
  }
  list_.show_all();
  fit_list_height(list_, 100000);
  bool found = false;
  for (auto* child : list_.get_children()) {
    if (child->get_name() == selected_) {
      list_.select_row(*static_cast<Gtk::ListBoxRow*>(child));
      found = true;
    }
  }
  if (!found && keep_none_) {
    selected_.clear();
    list_.unselect_all();
  } else if (!found) {
    if (!snapshot_.connections.empty()) {
      selected_ = snapshot_.connections.front().uuid;
      if (auto* row = list_.get_row_at_index(0)) {
        list_.select_row(*row);
      }
    } else {
      selected_.clear();
    }
  }
  if (!keep_form) {
    form_dirty_ = false;
    fill_form(selected());
  }
  fill_wifi();
}

bool NetworkPage::commit_pending() {
  if (form_dirty_ && !save_form()) {
    return false;
  }
  baseline_.clear();
  form_dirty_ = false;
  pending_changed.emit();
  return true;
}

void NetworkPage::revert_page() {
  for (const auto& item : baseline_) {
    client_.save(item.second.connection, item.second.secret, item.second.password);
  }
  baseline_.clear();
  form_dirty_ = false;
  pending_changed.emit();
}

bool NetworkPage::discard_pending() {
  if (!has_pending()) {
    return false;
  }
  revert_page();
  refresh(false);
  return true;
}

std::string NetworkPage::pending_detail() const {
  if (!has_pending()) {
    return {};
  }
  return form_dirty_ ? "This connection has not been saved." : "Network changes have not been kept.";
}

}  // namespace lcos
