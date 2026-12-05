// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/network_page.hpp"

#include "logic/sample.hpp"
#include "pages/network_dialogs.hpp"
#include "ui_util.hpp"

#include <glibmm/main.h>

#include <gtkmm/filechooserdialog.h>
#include <gtkmm/scrolledwindow.h>

#include <fstream>

namespace lcos {
namespace {

Gtk::Box* link_row(const char* icon, const char* caption, Gtk::Label** state) {
  auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
  row->set_margin_top(2);
  row->set_margin_bottom(2);
  auto* image = Gtk::manage(new Gtk::Image());
  image->set_pixel_size(16);
  image->set_valign(Gtk::ALIGN_CENTER);
  if (auto pixbuf = load_legacy_pixbuf(icon, 16)) {
    image->set(pixbuf);
  }
  auto* title = make_label(caption);
  title->set_size_request(64, -1);
  *state = make_label("—");
  (*state)->get_style_context()->add_class("lcos-strong");
  (*state)->set_ellipsize(Pango::ELLIPSIZE_END);
  (*state)->set_hexpand(true);
  row->pack_start(*image, Gtk::PACK_SHRINK);
  row->pack_start(*title, Gtk::PACK_SHRINK);
  row->pack_start(**state, Gtk::PACK_EXPAND_WIDGET);
  return row;
}

Gtk::ListBoxRow* connection_row(const NetConnection& connection) {
  auto* row = Gtk::manage(new Gtk::ListBoxRow());
  auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 1));
  box->set_margin_top(4);
  box->set_margin_bottom(4);
  box->set_margin_start(8);
  box->set_margin_end(8);
  auto* name = make_label(connection.name);
  name->get_style_context()->add_class("lcos-strong");
  name->set_ellipsize(Pango::ELLIPSIZE_END);
  std::string detail = connection_type_label(connection.type);
  detail += connection.autoconnect ? " · Connect automatically" : " · Manual connect";
  auto* line = make_label(detail);
  line->get_style_context()->add_class("lcos-row-sub");
  line->set_ellipsize(Pango::ELLIPSIZE_END);
  box->pack_start(*name, Gtk::PACK_SHRINK);
  box->pack_start(*line, Gtk::PACK_SHRINK);
  row->add(*box);
  row->set_name(connection.uuid);
  return row;
}

Gtk::ListBoxRow* wifi_row(const WifiNetwork& network) {
  auto* row = Gtk::manage(new Gtk::ListBoxRow());
  auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
  box->set_margin_top(3);
  box->set_margin_bottom(3);
  box->set_margin_start(8);
  box->set_margin_end(8);
  auto* image = Gtk::manage(new Gtk::Image());
  image->set_pixel_size(16);
  image->set_valign(Gtk::ALIGN_CENTER);
  if (auto pixbuf = load_legacy_pixbuf(wifi_signal_icon(network.strength), 16)) {
    image->set(pixbuf);
  } else if (auto fallback = load_legacy_pixbuf("network-wireless", 16)) {
    image->set(fallback);
  }
  auto* text = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 1));
  auto* name = make_label(network.ssid);
  name->get_style_context()->add_class("lcos-strong");
  name->set_ellipsize(Pango::ELLIPSIZE_END);
  auto* line = make_label(wifi_row_detail(network));
  line->get_style_context()->add_class("lcos-row-sub");
  line->set_ellipsize(Pango::ELLIPSIZE_END);
  text->pack_start(*name, Gtk::PACK_SHRINK);
  text->pack_start(*line, Gtk::PACK_SHRINK);
  box->pack_start(*image, Gtk::PACK_SHRINK);
  box->pack_start(*text, Gtk::PACK_EXPAND_WIDGET);
  if (network.security != WifiSecurity::Open && network.security != WifiSecurity::Owe) {
    auto* lock = Gtk::manage(new Gtk::Image());
    lock->set_pixel_size(16);
    if (auto pixbuf = load_legacy_pixbuf("changes-prevent", 16)) {
      lock->set(pixbuf);
      box->pack_end(*lock, Gtk::PACK_SHRINK);
    }
  }
  row->add(*box);
  row->set_name(network.ssid);
  if (auto accessible = row->get_accessible()) {
    accessible->set_name(network.ssid + ", " + wifi_row_detail(network));
  }
  return row;
}

}  // namespace

NetworkPage::NetworkPage()
    : autoconnect_("Connect _automatically", true),
      prefix_(Gtk::Adjustment::create(24, 0, 32, 1, 4)),
      show_password_("_Show password", true),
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
  links->pack_start(*link_row("network-wired", "Wired", &wired_), Gtk::PACK_SHRINK);
  links->pack_start(*link_row("network-wireless", "Wi-Fi", &wifi_), Gtk::PACK_SHRINK);
  page->pack_start(*make_frame("Status", *links), Gtk::PACK_SHRINK);

  wifi_list_.set_selection_mode(Gtk::SELECTION_SINGLE);
  wifi_list_.set_activate_on_single_click(false);
  set_accessible_name(wifi_list_, "Wi-Fi networks");
  auto* wifi_scroll = Gtk::manage(new Gtk::ScrolledWindow());
  wifi_scroll->get_style_context()->add_class("lcos-list");
  wifi_scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
  wifi_scroll->set_shadow_type(Gtk::SHADOW_IN);
  wifi_scroll->set_size_request(-1, 150);
  wifi_scroll->set_propagate_natural_height(false);
  wifi_scroll->add(wifi_list_);
  auto* wifi_body = make_vbox(8);
  wifi_body->pack_start(*wifi_scroll, Gtk::PACK_SHRINK);
  auto* wifi_buttons = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  wifi_buttons->get_style_context()->add_class("lcos-actions");
  connect_wifi_ = Gtk::manage(new Gtk::Button("Co_nnect", true));
  disconnect_wifi_ = Gtk::manage(new Gtk::Button("_Disconnect", true));
  rescan_ = Gtk::manage(new Gtk::Button("Re_scan", true));
  hidden_ = Gtk::manage(new Gtk::Button("_Hidden network…", true));
  wifi_buttons->pack_start(*connect_wifi_, Gtk::PACK_SHRINK);
  wifi_buttons->pack_start(*disconnect_wifi_, Gtk::PACK_SHRINK);
  wifi_buttons->pack_start(*rescan_, Gtk::PACK_SHRINK);
  wifi_buttons->pack_start(*hidden_, Gtk::PACK_SHRINK);
  wifi_body->pack_start(*wifi_buttons, Gtk::PACK_SHRINK);
  wifi_note_ = make_note("Double-click a network to connect. Saved networks join without asking again.");
  wifi_body->pack_start(*wifi_note_, Gtk::PACK_SHRINK);
  wifi_frame_ = make_frame("Wi-Fi networks", *wifi_body);
  page->pack_start(*wifi_frame_, Gtk::PACK_SHRINK);
  wifi_list_.signal_row_selected().connect([this](Gtk::ListBoxRow* row) {
    if (freeze_ > 0) {
      return;
    }
    wifi_selected_ = row != nullptr ? std::string(row->get_name()) : std::string();
    sync_wifi_buttons();
  });
  wifi_list_.signal_row_activated().connect([this](Gtk::ListBoxRow* row) {
    wifi_selected_ = std::string(row->get_name());
    if (const WifiNetwork* network = selected_wifi()) {
      if (!network->active) {
        join(*network);
      }
    }
  });
  connect_wifi_->signal_clicked().connect([this] {
    if (const WifiNetwork* network = selected_wifi()) {
      join(*network);
    }
  });
  disconnect_wifi_->signal_clicked().connect([this] {
    const WifiNetwork* network = selected_wifi();
    if (network == nullptr || network->saved_uuid.empty()) {
      return;
    }
    const std::string error = client_.disconnect(network->saved_uuid);
    if (!error.empty()) {
      tell(error);
    }
    refresh_soon();
  });
  rescan_->signal_clicked().connect([this] {
    const std::string error = client_.request_scan();
    if (!error.empty()) {
      tell(error);
      return;
    }
    wifi_note_->set_text("Scanning… the list updates in a few seconds.");
    refresh_soon();
  });
  hidden_->signal_clicked().connect([this] { join_hidden(); });

  list_.set_selection_mode(Gtk::SELECTION_SINGLE);
  set_accessible_name(list_, "Network connections");
  auto* list_scroll = Gtk::manage(new Gtk::ScrolledWindow());
  list_scroll->get_style_context()->add_class("lcos-list");
  list_scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
  list_scroll->set_shadow_type(Gtk::SHADOW_IN);
  list_scroll->set_size_request(-1, 96);
  list_scroll->set_propagate_natural_height(false);
  list_scroll->add(list_);

  method_.append("auto", "Automatic (DHCP)");
  method_.append("manual", "Manual");
  method_.append("link-local", "Link-local only");
  method_.append("disabled", "Disabled");
  method6_.append("auto", "Automatic");
  method6_.append("dhcp", "Automatic, DHCPv6 only");
  method6_.append("manual", "Manual");
  method6_.append("link-local", "Link-local only");
  method6_.append("disabled", "Disabled");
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
  FormGrid form;
  form.add("Name", name_);
  form.add_control(autoconnect_);
  form.add("IPv4", method_);
  manual_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
  FormGrid manual_form;
  manual_form.add("Address", address_);
  manual_form.add("Prefix", prefix_);
  manual_form.add("Gateway", gateway_);
  manual_form.add("DNS", dns_);
  manual_->add(manual_form.grid());
  form.add_full(*manual_);
  form.add("IPv6", method6_);
  manual6_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
  FormGrid manual6_form;
  manual6_form.add("IPv6 address", address6_);
  manual6_form.add("IPv6 prefix", prefix6_);
  manual6_form.add("IPv6 gateway", gateway6_);
  manual6_form.add("IPv6 DNS", dns6_);
  manual6_->add(manual6_form.grid());
  form.add_full(*manual6_);
  wifi_box_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
  FormGrid wifi_form;
  wifi_form.add("Password", password_);
  wifi_form.add_control(show_password_);
  wifi_box_->add(wifi_form.grid());
  form.add_full(*wifi_box_);
  editor_->pack_start(form.grid(), Gtk::PACK_SHRINK);
  auto* buttons = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6));
  buttons->get_style_context()->add_class("lcos-actions");
  auto* save = Gtk::manage(new Gtk::Button("_Save", true));
  auto* forget = Gtk::manage(new Gtk::Button("_Forget", true));
  activate_ = Gtk::manage(new Gtk::Button("Connec_t", true));
  auto* add = Gtk::manage(new Gtk::Button("Add connection…", true));
  auto* import_vpn = Gtk::manage(new Gtk::Button("Import _VPN…", true));
  buttons->pack_start(*save, Gtk::PACK_SHRINK);
  buttons->pack_start(*forget, Gtk::PACK_SHRINK);
  buttons->pack_start(*activate_, Gtk::PACK_SHRINK);
  buttons->pack_start(*add, Gtk::PACK_SHRINK);
  buttons->pack_start(*import_vpn, Gtk::PACK_SHRINK);
  editor_->pack_start(*buttons, Gtk::PACK_SHRINK);
  plugin_note_ = make_note("OpenVPN and WireGuard import need those NetworkManager plugins.");
  editor_->pack_start(*plugin_note_, Gtk::PACK_SHRINK);
  editor_->pack_start(*make_note("DNS is saved with this connection, not as the system DNS."),
                      Gtk::PACK_SHRINK);

  auto* saved = make_vbox(8);
  saved->pack_start(*list_scroll, Gtk::PACK_SHRINK);
  saved->pack_start(*editor_, Gtk::PACK_SHRINK);
  page->pack_start(*make_frame("Saved connections", *saved), Gtk::PACK_SHRINK);

  list_.signal_row_selected().connect([this](Gtk::ListBoxRow* row) {
    if (freeze_ > 0) {
      return;
    }
    selected_ = row != nullptr ? std::string(row->get_name()) : std::string();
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
  activate_->signal_clicked().connect([this] { toggle_saved(); });
  add->signal_clicked().connect([this] { add_connection(); });
  method_.signal_changed().connect([this] {
    manual_->set_visible(method_.get_active_id() == "manual");
    mark_form();
  });
  autoconnect_.signal_toggled().connect(edited);
  show_password_.signal_toggled().connect([this] {
    password_.set_visibility(show_password_.get_active());
  });
  save->signal_clicked().connect([this] { save_form(); });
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
    Gtk::FileChooserDialog dialog("Import VPN", Gtk::FILE_CHOOSER_ACTION_OPEN);
    if (auto* parent = dynamic_cast<Gtk::Window*>(get_toplevel())) {
      dialog.set_transient_for(*parent);
    }
    dialog.add_button("_Cancel", Gtk::RESPONSE_CANCEL);
    dialog.add_button("_Import", Gtk::RESPONSE_ACCEPT);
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
      tell("That file could not be read.");
      return;
    }
    const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    const VpnFile file = parse_vpn_file(text, path);
    if (file.kind == VpnKind::OpenVpn && !snapshot_.plugins.openvpn) {
      tell("The NetworkManager OpenVPN plugin is not installed.");
      return;
    }
    if (file.kind == VpnKind::WireGuard && !snapshot_.plugins.wireguard) {
      tell("NetworkManager's WireGuard support is not installed.");
      return;
    }
    const std::string error = client_.import_vpn(file, vpn_connection_name(path));
    if (!error.empty()) {
      tell(error);
      return;
    }
    refresh(false);
  });
  show_all();
  manual_->hide();
  manual6_->hide();
  refresh(false);
}

void NetworkPage::on_page_shown() { refresh(form_dirty_); }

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
  const WifiNetwork* network = selected_wifi();
  const bool ready = snapshot_.available && snapshot_.wifi_device;
  connect_wifi_->set_sensitive(ready && network != nullptr && !network->active);
  disconnect_wifi_->set_sensitive(ready && network != nullptr && network->active && !network->saved_uuid.empty());
  rescan_->set_sensitive(ready);
  hidden_->set_sensitive(ready);
}

void NetworkPage::fill_wifi() {
  Freeze freeze(freeze_);
  for (auto* child : wifi_list_.get_children()) {
    wifi_list_.remove(*child);
  }
  for (const auto& network : snapshot_.wifi) {
    wifi_list_.append(*wifi_row(network));
  }
  wifi_list_.show_all();
  bool found = false;
  for (auto* child : wifi_list_.get_children()) {
    if (!wifi_selected_.empty() && child->get_name() == wifi_selected_) {
      wifi_list_.select_row(*static_cast<Gtk::ListBoxRow*>(child));
      found = true;
    }
  }
  if (!found) {
    wifi_selected_.clear();
    if (auto* row = wifi_list_.get_row_at_index(0)) {
      wifi_list_.select_row(*row);
      wifi_selected_ = std::string(row->get_name());
    }
  }
  if (!snapshot_.available) {
    wifi_note_->set_text("Wi-Fi needs NetworkManager.");
  } else if (!snapshot_.wifi_device) {
    wifi_note_->set_text("No Wi-Fi adapter was found.");
  } else if (!snapshot_.wifi_enabled) {
    wifi_note_->set_text("Wi-Fi is turned off.");
  } else if (snapshot_.wifi.empty()) {
    wifi_note_->set_text("No networks found yet. Press Rescan to look again.");
  } else if (soon_left_ == 0) {
    wifi_note_->set_text("Double-click a network to connect. Saved networks join without asking again.");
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
  std::string error;
  if (!network.saved_uuid.empty()) {
    error = client_.activate(network.saved_uuid, network.device_path, network.ap_path);
  } else {
    ConnectionDraft draft;
    draft.kind = "wifi";
    draft.ssid = network.ssid;
    draft.security = network.security;
    if (wifi_needs_secret(network.security) || network.security == WifiSecurity::Enterprise) {
      ConnectionDialog dialog(window(), ConnectionDialogMode::Join, draft, {});
      if (!dialog.ask(draft)) {
        return;
      }
    }
    error = client_.connect_wifi(network, draft);
  }
  if (!error.empty()) {
    tell(error);
  }
  refresh_soon();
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
  const std::string error = client_.connect_wifi(network, draft);
  if (!error.empty()) {
    tell(error);
  }
  refresh_soon();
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
  std::string uuid;
  const std::string error = client_.add(draft, &uuid);
  if (!error.empty()) {
    tell(error);
    return;
  }
  selected_ = uuid;
  refresh(false);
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
  const std::string error =
      connection->active ? client_.disconnect(connection->uuid) : client_.activate(connection->uuid);
  if (!error.empty()) {
    tell(error);
  }
  refresh_soon();
}

void NetworkPage::tell(const std::string& message) { report_error(*this, "Network", message); }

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
    tell("The connection needs a name.");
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
    tell(invalid);
    return false;
  }
  const bool set_password = edited.wifi && password_.get_text_length() > 0;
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
    tell(error);
    return false;
  }
  form_dirty_ = false;
  pending_changed.emit();
  refresh(false);
  return true;
}

void NetworkPage::fill_form(const NetConnection* connection) {
  Freeze freeze(freeze_);
  const bool have = connection != nullptr;
  editor_->set_sensitive(have && snapshot_.available);
  if (!have) {
    form_uuid_.clear();
    name_.set_text("");
    password_.set_text("");
    manual_->hide();
    manual6_->hide();
    wifi_box_->hide();
    activate_->set_label("Connec_t");
    return;
  }
  activate_->set_label(connection->active ? "Disconnec_t" : "Connec_t");
  activate_->set_sensitive(!connection->vpn || snapshot_.available);
  const std::string method6 = connection->ipv6_method.empty() ? "auto" : connection->ipv6_method;
  method6_.set_active_id(method6);
  if (method6_.get_active_id().empty()) {
    method6_.append(method6, method6 == "ignore" ? "Ignored" : method6);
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
  wifi_box_->set_visible(connection->wifi);
  password_.set_text("");
  show_password_.set_active(false);
  password_.set_visibility(false);
  if (connection->wifi && snapshot_.available && !settings_sample()) {
    std::string secret;
    if (client_.wifi_password(connection->uuid, secret).empty()) {
      password_.set_text(secret);
    }
  } else if (connection->wifi && settings_sample()) {
    password_.set_text("sample-secret");
  }
}

void NetworkPage::refresh(bool keep_form) {
  snapshot_ = client_.snapshot(settings_sample());
  if (!snapshot_.available) {
    status_->set_text(snapshot_.error.empty() ? "NetworkManager is not running." : snapshot_.error);
    if (auto* banner = status_->get_parent()) {
      banner->show();
    }
    wired_->set_text("Unavailable");
    wifi_->set_text("Unavailable");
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
        const std::string line = link_status_text(link);
        const auto colon = line.find(": ");
        wifi_->set_text(colon == std::string::npos ? line : line.substr(colon + 2));
        saw_wifi = true;
      } else if (link.kind != "wifi" && !saw_wired) {
        const std::string line = link_status_text(link);
        const auto colon = line.find(": ");
        wired_->set_text(colon == std::string::npos ? line : line.substr(colon + 2));
        saw_wired = true;
      }
    }
    if (!saw_wired) {
      wired_->set_text("No device");
    }
    if (!saw_wifi) {
      wifi_->set_text("No device");
    }
    editor_->set_sensitive(true);
  }
  std::string plugins;
  if (snapshot_.available && !snapshot_.plugins.openvpn) {
    plugins = "OpenVPN import needs the NetworkManager OpenVPN plugin. ";
  }
  if (snapshot_.available && !snapshot_.plugins.wireguard) {
    plugins += "WireGuard import needs NetworkManager's WireGuard support.";
  }
  if (plugins.empty()) {
    plugin_note_->set_text("OpenVPN and WireGuard import need those NetworkManager plugins.");
  } else {
    plugin_note_->set_text(plugins);
  }
  Freeze freeze(freeze_);
  for (auto* child : list_.get_children()) {
    list_.remove(*child);
  }
  for (const auto& connection : snapshot_.connections) {
    list_.append(*connection_row(connection));
  }
  list_.show_all();
  bool found = false;
  for (auto* child : list_.get_children()) {
    if (child->get_name() == selected_) {
      list_.select_row(*static_cast<Gtk::ListBoxRow*>(child));
      found = true;
    }
  }
  if (!found) {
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
  } else if (const NetConnection* current = selected()) {
    activate_->set_label(current->active ? "Disconnec_t" : "Connec_t");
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
