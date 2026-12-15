// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_LOGIC_NETWORK_MODEL_HPP
#define LCOS_LOGIC_NETWORK_MODEL_HPP

#include <string>
#include <vector>

namespace lcos {

struct NetLink {
  std::string kind;
  std::string iface;
  int state = 0;
  std::string detail;
};

struct NetAddress {
  std::string address;
  int prefix = 24;
};

struct NetConnection {
  std::string uuid;
  std::string name;
  std::string type;
  bool autoconnect = true;
  bool wifi = false;
  bool vpn = false;
  bool active = false;
  std::string ssid;  // for display (see ssid_display)
  // Wi-Fi key-mgmt: "" (open), none (WEP), wpa-psk, sae, owe, wpa-eap.
  std::string key_mgmt;
  std::string ipv4_method = "auto";
  std::vector<NetAddress> addresses;
  std::string gateway;
  std::vector<std::string> dns;
  // NetworkManager's ipv6.method: auto, dhcp, manual, link-local, disabled, ignore.
  std::string ipv6_method = "auto";
  std::vector<NetAddress> addresses6;
  std::string gateway6;
  std::vector<std::string> dns6;
  std::string ssid_bytes;  // the SSID exactly as stored
};

enum class WifiSecurity { Open, Owe, Wep, WpaPsk, Wpa3Sae, Enterprise };

// One row in the Wi-Fi list: the strongest access point for an SSID.
struct WifiNetwork {
  std::string ssid;  // for display (see ssid_display)
  std::string ap_path;
  std::string device_path;
  std::string iface;
  int strength = 0;
  int frequency = 0;
  WifiSecurity security = WifiSecurity::Open;
  bool active = false;
  std::string saved_uuid;
  // Another row has this SSID with a different kind of security (a
  // possible look-alike network).
  bool twin = false;
  std::string ssid_bytes;  // the SSID exactly as broadcast
};

// Open/OWE, WEP, WPA personal, and enterprise are different networks even
// with one name (CODE-REVIEW #13).
enum class WifiClass { Open, Wep, Personal, Enterprise };
WifiClass wifi_class(WifiSecurity security);
// From a saved connection's key-mgmt.
WifiClass wifi_class_for_key_mgmt(const std::string& key_mgmt);
// The saved connection for this SSID and kind of security.
// False for profiles Command Center does not offer, such as NetworkManager's
// own loopback ("lo") profile, which should never get a Disconnect button
// (TEST-PASS L6).
bool connection_listed(const std::string& type, const std::string& interface_name);

std::string saved_wifi_uuid(const std::vector<NetConnection>& connections, const std::string& ssid,
                            WifiSecurity security);

struct NetPlugins {
  bool openvpn = false;
  bool wireguard = false;
};

struct NetSnapshot {
  bool available = false;
  std::string error;
  std::vector<NetLink> links;
  std::vector<NetConnection> connections;
  NetPlugins plugins;
  bool wifi_device = false;
  bool wifi_enabled = true;
  std::vector<WifiNetwork> wifi;
};

struct Ipv4Edit {
  std::string method = "auto";
  std::string address;
  int prefix = 24;
  std::string gateway;
  std::string dns;
};

struct Ipv6Edit {
  std::string method = "auto";
  std::string address;
  int prefix = 64;
  std::string gateway;
  std::string dns;
};

// 802.1X for WPA/WPA2/WPA3-Enterprise Wi-Fi.
struct EapSettings {
  std::string method = "peap";  // peap, ttls, tls
  std::string phase2 = "mschapv2";  // inner method for peap and ttls
  std::string identity;
  std::string anonymous_identity;
  std::string password;
  std::string ca_cert;  // file path
  bool no_ca = false;   // the user said no CA certificate is needed
  std::string domain;   // domain-suffix-match
  std::string client_cert;
  std::string private_key;
  std::string private_key_password;
};

// A new connection from the Add connection, Hidden network, or Wi-Fi password dialogs.
struct ConnectionDraft {
  std::string kind = "wifi";  // wifi or ethernet
  std::string name;
  bool autoconnect = true;
  std::string ssid;
  // Raw SSID bytes of a scanned network. When set, the profile is built from
  // these instead of the display text, so a Latin-1 or GB2312 name still
  // matches the access point.
  std::string ssid_bytes;
  bool hidden = false;
  WifiSecurity security = WifiSecurity::Open;
  std::string secret;  // PSK, SAE password, or WEP key
  EapSettings eap;
  std::string iface;  // wired only; empty means any interface
  Ipv4Edit ipv4;
  Ipv6Edit ipv6;
};

struct WgPeer {
  std::string public_key;
  std::string preshared_key;
  std::string endpoint;
  std::vector<std::string> allowed_ips;
  int keepalive = 0;
};

struct OpenVpnProfile {
  std::string remote;
  int port = 1194;
  std::string proto = "udp";
  std::string dev = "tun";
  std::string ca;
  std::string cert;
  std::string key;
  std::string ca_pem;
  std::string cert_pem;
  std::string key_pem;
  bool user_pass = false;
  std::vector<std::string> dns;
};

struct WireGuardProfile {
  std::string private_key;
  std::vector<std::string> addresses;
  std::vector<std::string> dns;
  int listen_port = 0;
  std::vector<WgPeer> peers;
};

enum class VpnKind { Unknown, OpenVpn, WireGuard };

struct VpnFile {
  VpnKind kind = VpnKind::Unknown;
  std::string error;
  OpenVpnProfile openvpn;
  WireGuardProfile wireguard;
};

std::string link_status_text(const NetLink& link);
std::string connection_type_label(const std::string& type);
std::string format_dns_list(const std::vector<std::string>& dns);
std::vector<std::string> split_dns_list(const std::string& text);
bool ipv4_host_ok(const std::string& host);
bool ipv4_cidr_ok(const std::string& text, std::string* host, int* prefix);
// Empty when the edit can be saved. Manual checks the address, gateway, and DNS.
std::string ipv4_edit_error(const Ipv4Edit& edit);
VpnFile parse_vpn_file(const std::string& text, const std::string& filename);

bool ipv6_host_ok(const std::string& host);
// Empty when the edit can be saved. Manual checks the address, gateway, and DNS.
std::string ipv6_edit_error(const Ipv6Edit& edit);

// NM80211ApFlags, NM80211ApSecurityFlags, from the access point.
WifiSecurity wifi_security_from_flags(unsigned flags, unsigned wpa_flags, unsigned rsn_flags);
WifiSecurity wifi_security_from_key_mgmt(const std::string& key_mgmt);
std::string wifi_security_label(WifiSecurity security);
// SSIDs are bytes. Valid UTF-8 is shown as is; any other byte, a control
// character, or a bidi override is shown as \xNN so the name can't be
// mistaken for another one or reorder the text around it.
std::string ssid_display(const std::string& bytes);
// NetworkManager key-mgmt for a new connection. Empty for an open network.
std::string wifi_key_mgmt(WifiSecurity security);
bool wifi_needs_secret(WifiSecurity security);
// "network-wireless-signal-good" and so on, for 0 to 100.
std::string wifi_signal_icon(int strength);
std::string wifi_row_detail(const WifiNetwork& network);
// One row per SSID (the strongest access point, or the active one), hidden
// SSIDs dropped, active first, then by strength, then by name.
std::vector<WifiNetwork> merge_wifi_networks(const std::vector<WifiNetwork>& access_points);
// The usual order: connected first, then by signal, then by name.
std::vector<WifiNetwork> sorted_wifi(std::vector<WifiNetwork> rows);
// A key for one row (name plus kind of security, so look-alikes differ).
std::string wifi_order_key(const WifiNetwork& network);
// Puts rows in the given earlier order; new rows go after, in usual order.
void keep_wifi_order(std::vector<WifiNetwork>& rows, const std::vector<std::string>& order);
// The saved Wi-Fi connection for an SSID, preferring the active one.
std::string saved_wifi_uuid(const std::vector<NetConnection>& connections, const std::string& ssid);
// Empty when the draft can be added. Checks SSID, passwords, 802.1X, and IP fields.
std::string connection_draft_error(const ConnectionDraft& draft);
// The default name for a new connection.
std::string connection_draft_name(const ConnectionDraft& draft);
std::string vpn_connection_name(const std::string& filename);

}  // namespace lcos

#endif
