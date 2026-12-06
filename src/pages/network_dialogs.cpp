// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/network_dialogs.hpp"
#include "i18n.hpp"

#include "ui_util.hpp"

#include <algorithm>

namespace lcos {
namespace {

const char* security_id(WifiSecurity security) {
  switch (security) {
    case WifiSecurity::Open:
      return "open";
    case WifiSecurity::Owe:
      return "owe";
    case WifiSecurity::Wep:
      return "wep";
    case WifiSecurity::WpaPsk:
      return "psk";
    case WifiSecurity::Wpa3Sae:
      return "sae";
    case WifiSecurity::Enterprise:
      return "eap";
  }
  return "open";
}

WifiSecurity security_from_id(const std::string& id) {
  if (id == "owe") {
    return WifiSecurity::Owe;
  }
  if (id == "wep") {
    return WifiSecurity::Wep;
  }
  if (id == "psk") {
    return WifiSecurity::WpaPsk;
  }
  if (id == "sae") {
    return WifiSecurity::Wpa3Sae;
  }
  if (id == "eap") {
    return WifiSecurity::Enterprise;
  }
  return WifiSecurity::Open;
}

void add_pem_filters(Gtk::FileChooserButton& button, bool key) {
  auto filter = Gtk::FileFilter::create();
  filter->set_name(key ? "Keys (*.pem, *.key, *.p12, *.pfx)" : "Certificates (*.pem, *.crt, *.cer, *.der)");
  if (key) {
    filter->add_pattern("*.pem");
    filter->add_pattern("*.key");
    filter->add_pattern("*.p12");
    filter->add_pattern("*.pfx");
  } else {
    filter->add_pattern("*.pem");
    filter->add_pattern("*.crt");
    filter->add_pattern("*.cer");
    filter->add_pattern("*.der");
  }
  button.add_filter(filter);
  auto all = Gtk::FileFilter::create();
  all->set_name("All files");
  all->add_pattern("*");
  button.add_filter(all);
}

std::string chosen(const Gtk::FileChooserButton& button) {
  return button.get_filename();
}

}  // namespace

ConnectionDialog::ConnectionDialog(Gtk::Window* parent, ConnectionDialogMode mode,
                                   const ConnectionDraft& initial, const std::vector<std::string>& wired_ifaces)
    : Gtk::Dialog(mode == ConnectionDialogMode::Add      ? "Add Connection"
                  : mode == ConnectionDialogMode::Hidden ? "Hidden Wi-Fi Network"
                                                         : "Connect to Wi-Fi",
                  true),
      mode_(mode),
      initial_(initial),
      show_secret_(_("Show pass_word"), true),
      ca_(_("Choose a CA certificate"), Gtk::FILE_CHOOSER_ACTION_OPEN),
      no_ca_(_("No CA certificate is _required"), true),
      client_cert_(_("Choose a user certificate"), Gtk::FILE_CHOOSER_ACTION_OPEN),
      private_key_(_("Choose a private key"), Gtk::FILE_CHOOSER_ACTION_OPEN),
      prefix4_(Gtk::Adjustment::create(24, 0, 32, 1, 4)),
      prefix6_(Gtk::Adjustment::create(64, 1, 128, 1, 8)),
      autoconnect_(_("Connect _automatically"), true),
      ip_expander_(_("_IP settings"), true),
      show_eap_password_(_("Show pass_word"), true),
      eap_more_(_("_More options"), true) {
  if (parent != nullptr) {
    set_transient_for(*parent);
  }
  set_resizable(false);
  begin_mnemonic_page();
  prepare_dialog(*this);
  auto* content = get_content_area();

  if (mode_ == ConnectionDialogMode::Join) {
    const std::string heading = "“" + initial_.ssid + "” needs " +
                                (initial_.security == WifiSecurity::Enterprise ? "your sign-in details."
                                                                               : "a password.");
    auto* title = make_label(heading);
    title->get_style_context()->add_class("lcos-strong");
    title->set_tooltip_text(wifi_security_label(initial_.security));
    title->set_line_wrap(true);
    title->set_max_width_chars(48);
    content->pack_start(*title, Gtk::PACK_SHRINK);
  } else if (mode_ == ConnectionDialogMode::Hidden) {
    auto* title = make_label(_("Join a Wi-Fi network that does not show its name."));
    title->get_style_context()->add_class("lcos-strong");
    title->set_line_wrap(true);
    title->set_max_width_chars(48);
    content->pack_start(*title, Gtk::PACK_SHRINK);
  }

  FormGrid top;
  kind_.append("wifi", _("Wi-Fi"));
  kind_.append("ethernet", _("Wired (Ethernet)"));
  kind_.set_active_id(initial_.kind == "ethernet" ? "ethernet" : "wifi");
  if (mode_ == ConnectionDialogMode::Add) {
    top.add(_("Type"), kind_);
  }
  content->pack_start(top.grid(), Gtk::PACK_SHRINK);

  wifi_box_ = make_vbox(8);
  FormGrid wifi;
  ssid_.set_text(initial_.ssid);
  // No max length: GTK counts characters, Wi-Fi counts bytes, and a silent
  // cut hides the problem. validate() explains it instead (TEST-PASS L23).
  security_.append("open", _("None (open)"));
  security_.append("owe", _("Open, encrypted (OWE)"));
  security_.append("wep", "WEP");
  security_.append("psk", _("WPA/WPA2 Personal"));
  security_.append("sae", _("WPA3 Personal"));
  security_.append("eap", _("WPA/WPA2/WPA3 Enterprise"));
  security_.set_active_id(security_id(initial_.security));
  if (mode_ == ConnectionDialogMode::Join) {
    // The heading already says what is needed; the suite name is detail.
    security_value_ = make_label(wifi_security_label(initial_.security));
  } else {
    wifi.add(_("Network name (SSID)"), ssid_);
    wifi.add(_("Security"), security_);
  }
  wifi_box_->pack_start(wifi.grid(), Gtk::PACK_SHRINK);
  // The connection name is optional, so it comes after the network name.
  name_box_ = make_vbox(8);
  if (mode_ != ConnectionDialogMode::Join) {
    FormGrid naming;
    name_.set_placeholder_text(_("Same as the network name"));
    name_.set_text(initial_.name);
    naming.add(_("Connection name"), name_);
    name_box_->pack_start(naming.grid(), Gtk::PACK_SHRINK);
  }

  secret_box_ = make_vbox(8);
  FormGrid secret;
  secret_.set_visibility(false);
  secret_.set_activates_default(true);
  secret_.set_text(initial_.secret);
  secret.add(_("Password"), secret_);
  secret.add_control(show_secret_);
  secret_box_->pack_start(secret.grid(), Gtk::PACK_SHRINK);
  wifi_box_->pack_start(*secret_box_, Gtk::PACK_SHRINK);

  // Enterprise: Username and Password first. The method, certificates,
  // anonymous identity, and inner authentication are behind More options.
  eap_box_ = make_vbox(8);
  FormGrid eap_main;
  identity_.set_text(initial_.eap.identity);
  eap_main.add(_("Username"), identity_);
  eap_password_box_ = make_vbox(8);
  FormGrid eap_secret;
  eap_password_.set_visibility(false);
  eap_password_.set_activates_default(true);
  eap_password_.set_text(initial_.eap.password);
  eap_secret.add(_("Password"), eap_password_);
  eap_secret.add_control(show_eap_password_);
  eap_password_box_->pack_start(eap_secret.grid(), Gtk::PACK_SHRINK);
  eap_box_->pack_start(eap_main.grid(), Gtk::PACK_SHRINK);
  eap_box_->pack_start(*eap_password_box_, Gtk::PACK_SHRINK);
  // The CA choice is needed to connect at all, so it sits with Username
  // and Password, not behind More options (TEST-PASS H2).
  FormGrid eap_ca;
  ca_.set_width_chars(22);
  add_pem_filters(ca_, false);
  if (!initial_.eap.ca_cert.empty()) {
    ca_.set_filename(initial_.eap.ca_cert);
  }
  eap_ca.add(_("CA certificate"), ca_);
  no_ca_.set_active(initial_.eap.no_ca);
  eap_ca.add_control(no_ca_);
  eap_box_->pack_start(eap_ca.grid(), Gtk::PACK_SHRINK);

  auto* more = make_vbox(8);
  more->set_margin_top(8);
  FormGrid eap;
  if (security_value_ != nullptr) {
    eap.add(_("Security"), *security_value_);
  }
  eap_.append("peap", _("Protected EAP (PEAP)"));
  eap_.append("ttls", _("Tunneled TLS (TTLS)"));
  eap_.append("tls", _("TLS (certificate)"));
  eap_.set_active_id(initial_.eap.method.empty() ? "peap" : initial_.eap.method);
  eap.add(_("Authentication"), eap_);
  anonymous_.set_text(initial_.eap.anonymous_identity);
  anonymous_.set_placeholder_text(_("Optional"));
  eap.add(_("Anonymous identity"), anonymous_);
  domain_.set_text(initial_.eap.domain);
  domain_.set_placeholder_text(_("Optional, such as example.org"));
  eap.add(_("Server domain"), domain_);
  more->pack_start(eap.grid(), Gtk::PACK_SHRINK);

  password_box_ = make_vbox(8);
  FormGrid inner;
  phase2_.append("mschapv2", _("MSCHAPv2"));
  phase2_.append("gtc", "GTC");
  phase2_.append("pap", "PAP");
  phase2_.append("chap", "CHAP");
  phase2_.append("mschap", "MSCHAP");
  phase2_.append("md5", "MD5");
  phase2_.set_active_id(initial_.eap.phase2.empty() ? "mschapv2" : initial_.eap.phase2);
  inner.add(_("Inner authentication"), phase2_);
  password_box_->pack_start(inner.grid(), Gtk::PACK_SHRINK);
  more->pack_start(*password_box_, Gtk::PACK_SHRINK);

  tls_box_ = make_vbox(8);
  FormGrid tls;
  client_cert_.set_width_chars(22);
  add_pem_filters(client_cert_, false);
  tls.add(_("User certificate"), client_cert_);
  private_key_.set_width_chars(22);
  add_pem_filters(private_key_, true);
  tls.add(_("Private key"), private_key_);
  key_password_.set_visibility(false);
  key_password_.set_placeholder_text(_("If the key is encrypted"));
  tls.add(_("Key password"), key_password_);
  tls_box_->pack_start(tls.grid(), Gtk::PACK_SHRINK);
  more->pack_start(*tls_box_, Gtk::PACK_SHRINK);
  eap_more_.add(*more);
  eap_more_.get_style_context()->add_class("lcos-more");
  // A TLS profile has no password, so its certificates must be in view.
  eap_more_.set_expanded(initial_.eap.method == "tls");
  wifi_box_->pack_start(*eap_box_, Gtk::PACK_SHRINK);
  content->pack_start(*wifi_box_, Gtk::PACK_SHRINK);

  wired_box_ = make_vbox(8);
  FormGrid wired;
  iface_.append("", _("Any wired adapter"));
  for (const auto& name : wired_ifaces) {
    iface_.append(name, name);
  }
  iface_.set_active_id(initial_.iface);
  if (iface_.get_active_row_number() < 0) {
    iface_.set_active(0);
  }
  wired.add(_("Adapter"), iface_);
  wired_box_->pack_start(wired.grid(), Gtk::PACK_SHRINK);
  content->pack_start(*wired_box_, Gtk::PACK_SHRINK);

  // The fields you always need, Connect automatically, then the
  // disclosures.
  content->pack_start(*name_box_, Gtk::PACK_SHRINK);
  FormGrid bottom;
  autoconnect_.set_active(initial_.autoconnect);
  bottom.add_control(autoconnect_);
  content->pack_start(bottom.grid(), Gtk::PACK_SHRINK);
  content->pack_start(eap_more_, Gtk::PACK_SHRINK);

  if (mode_ != ConnectionDialogMode::Join) {
    auto* ip = make_vbox(8);
    FormGrid ip_form;
    ipv4_.append("auto", _("Automatic (DHCP)"));
    ipv4_.append("manual", _("Manual"));
    ipv4_.append("link-local", _("Link-local only"));
    ipv4_.append("disabled", _("Disabled"));
    ipv4_.set_active_id(initial_.ipv4.method.empty() ? "auto" : initial_.ipv4.method);
    ip_form.add(_("IPv4"), ipv4_);
    manual4_ = make_vbox(8);
    FormGrid four;
    address4_.set_placeholder_text("192.168.1.20");
    four.add(_("IPv4 address"), address4_);
    prefix4_.set_numeric(true);
    prefix4_.set_tooltip_text(_("The network size. 24 is the same as the mask 255.255.255.0."));
    four.add(_("IPv4 subnet size"), prefix4_);
    four.add(_("IPv4 gateway"), gateway4_);
    dns4_.set_placeholder_text(_("Comma-separated"));
    four.add(_("IPv4 DNS"), dns4_);
    manual4_->pack_start(four.grid(), Gtk::PACK_SHRINK);
    ip_form.add_full(*manual4_);
    ipv6_.append("auto", _("Automatic"));
    ipv6_.append("dhcp", _("Automatic, DHCPv6 only"));
    ipv6_.append("manual", _("Manual"));
    ipv6_.append("link-local", _("Link-local only"));
    ipv6_.append("disabled", _("Disabled"));
    ipv6_.set_active_id(initial_.ipv6.method.empty() ? "auto" : initial_.ipv6.method);
    ip_form.add(_("IPv6"), ipv6_);
    manual6_ = make_vbox(8);
    FormGrid six;
    address6_.set_placeholder_text("2001:db8::20");
    six.add(_("IPv6 address"), address6_);
    prefix6_.set_numeric(true);
    prefix6_.set_tooltip_text(_("The network size. Most networks use 64."));
    six.add(_("IPv6 subnet size"), prefix6_);
    six.add(_("IPv6 gateway"), gateway6_);
    dns6_.set_placeholder_text(_("Comma-separated"));
    six.add(_("IPv6 DNS"), dns6_);
    manual6_->pack_start(six.grid(), Gtk::PACK_SHRINK);
    ip_form.add_full(*manual6_);
    ip->pack_start(ip_form.grid(), Gtk::PACK_SHRINK);
    ip_expander_.add(*ip);
    content->pack_start(ip_expander_, Gtk::PACK_SHRINK);
  }


  error_.set_xalign(0);
  error_.set_line_wrap(true);
  error_.set_max_width_chars(52);
  error_.get_style_context()->add_class("lcos-error");
  content->pack_start(error_, Gtk::PACK_SHRINK);

  add_button(_("_Cancel"), Gtk::RESPONSE_CANCEL);
  add_button(mode_ == ConnectionDialogMode::Add ? "_Save" : "Co_nnect", Gtk::RESPONSE_OK);
  set_default_response(Gtk::RESPONSE_OK);

  auto changed = [this] { sync(); };
  kind_.signal_changed().connect(changed);
  security_.signal_changed().connect(changed);
  eap_.signal_changed().connect(changed);
  no_ca_.signal_toggled().connect(changed);
  ipv4_.signal_changed().connect(changed);
  ipv6_.signal_changed().connect(changed);
  show_secret_.signal_toggled().connect([this] { secret_.set_visibility(show_secret_.get_active()); });
  show_eap_password_.signal_toggled().connect(
      [this] { eap_password_.set_visibility(show_eap_password_.get_active()); });
  show_all();
  error_.hide();
  sync();
  uniquify_mnemonics(*this);
  // Reserve the width of More options up front so the dialog doesn't widen
  // when it opens (TEST-PASS L24).
  if (eap_more_.get_visible() || mode_ != ConnectionDialogMode::Join) {
    const bool was = eap_more_.get_expanded();
    const bool shown = eap_more_.get_visible();
    eap_more_.set_visible(true);
    eap_more_.set_expanded(true);
    int minimum = 0;
    int natural = 0;
    content->get_preferred_width(minimum, natural);
    eap_more_.set_expanded(was);
    eap_more_.set_visible(shown);
    content->set_size_request(std::max(minimum, natural), -1);
  }
}

bool ConnectionDialog::enterprise_visible() const { return eap_box_->get_visible() && wifi_box_->get_visible(); }

bool ConnectionDialog::secret_visible() const { return secret_box_->get_visible() && wifi_box_->get_visible(); }

void ConnectionDialog::sync() {
  const bool wifi = mode_ != ConnectionDialogMode::Add || kind_.get_active_id() == "wifi";
  wifi_box_->set_visible(wifi);
  wired_box_->set_visible(!wifi);
  name_box_->set_visible(mode_ != ConnectionDialogMode::Join);
  const WifiSecurity security =
      mode_ == ConnectionDialogMode::Join ? initial_.security : security_from_id(security_.get_active_id());
  secret_box_->set_visible(wifi_needs_secret(security));
  eap_box_->set_visible(security == WifiSecurity::Enterprise);
  eap_more_.set_visible(wifi && security == WifiSecurity::Enterprise);
  const bool tls = eap_.get_active_id() == "tls";
  password_box_->set_visible(!tls);
  eap_password_box_->set_visible(!tls);
  tls_box_->set_visible(tls);
  ca_.set_sensitive(!no_ca_.get_active());
  if (manual4_ != nullptr) {
    manual4_->set_visible(ipv4_.get_active_id() == "manual");
  }
  if (manual6_ != nullptr) {
    manual6_->set_visible(ipv6_.get_active_id() == "manual");
  }
  resize(1, 1);
}

ConnectionDraft ConnectionDialog::draft() const {
  ConnectionDraft draft = initial_;
  if (mode_ == ConnectionDialogMode::Add) {
    draft.kind = kind_.get_active_id();
  } else {
    draft.kind = "wifi";
  }
  if (mode_ != ConnectionDialogMode::Join) {
    draft.name = name_.get_text();
    draft.ssid = ssid_.get_text();
    draft.ssid_bytes.clear();
    draft.security = security_from_id(security_.get_active_id());
  }
  draft.hidden = mode_ == ConnectionDialogMode::Hidden || initial_.hidden;
  draft.secret = secret_.get_text();
  draft.eap.method = eap_.get_active_id();
  draft.eap.phase2 = phase2_.get_active_id();
  draft.eap.identity = identity_.get_text();
  draft.eap.anonymous_identity = anonymous_.get_text();
  draft.eap.password = eap_password_.get_text();
  draft.eap.no_ca = no_ca_.get_active();
  draft.eap.ca_cert = draft.eap.no_ca ? std::string() : chosen(ca_);
  draft.eap.domain = domain_.get_text();
  draft.eap.client_cert = chosen(client_cert_);
  draft.eap.private_key = chosen(private_key_);
  draft.eap.private_key_password = key_password_.get_text();
  draft.iface = draft.kind == "ethernet" ? std::string(iface_.get_active_id()) : std::string();
  draft.autoconnect = autoconnect_.get_active();
  if (mode_ != ConnectionDialogMode::Join) {
    draft.ipv4.method = ipv4_.get_active_id();
    draft.ipv4.address = address4_.get_text();
    draft.ipv4.prefix = static_cast<int>(prefix4_.get_value());
    draft.ipv4.gateway = gateway4_.get_text();
    draft.ipv4.dns = dns4_.get_text();
    draft.ipv6.method = ipv6_.get_active_id();
    draft.ipv6.address = address6_.get_text();
    draft.ipv6.prefix = static_cast<int>(prefix6_.get_value());
    draft.ipv6.gateway = gateway6_.get_text();
    draft.ipv6.dns = dns6_.get_text();
  }
  return draft;
}

std::string ConnectionDialog::validate() const { return connection_draft_error(draft()); }

bool ConnectionDialog::ask(ConnectionDraft& out) {
  while (true) {
    if (run() != Gtk::RESPONSE_OK) {
      hide();
      return false;
    }
    const std::string error = validate();
    if (error.empty()) {
      out = draft();
      hide();
      return true;
    }
    error_.set_text(error);
    error_.show();
    // A problem with a field behind More options opens it, as Add Printer
    // does.
    if (eap_more_.get_visible() && !eap_more_.get_expanded() &&
        (error.find("certificate") != std::string::npos || error.find("key") != std::string::npos ||
         error.find("domain") != std::string::npos || error.find("identity") != std::string::npos)) {
      eap_more_.set_expanded(true);
    }
  }
}

}  // namespace lcos
