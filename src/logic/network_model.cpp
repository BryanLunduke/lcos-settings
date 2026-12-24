// SPDX-License-Identifier: GPL-3.0-or-later

#include "logic/network_model.hpp"

#include <glib.h>

#include <arpa/inet.h>

#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>

namespace lcos {
namespace {

bool parse_u16(const std::string& value, int& out) {
  if (value.empty()) {
    return false;
  }
  try {
    std::size_t used = 0;
    const long parsed = std::stol(value, &used);
    if (used != value.size() || parsed < 0 || parsed > 65535) {
      return false;
    }
    out = static_cast<int>(parsed);
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

std::string trim(const std::string& text) {
  std::size_t begin = 0;
  while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin]))) {
    ++begin;
  }
  std::size_t end = text.size();
  while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) {
    --end;
  }
  return text.substr(begin, end - begin);
}

std::vector<std::string> words(const std::string& text) {
  std::vector<std::string> parts;
  std::string current;
  for (char character : text) {
    if (std::isspace(static_cast<unsigned char>(character))) {
      if (!current.empty()) {
        parts.push_back(current);
        current.clear();
      }
    } else {
      current.push_back(character);
    }
  }
  if (!current.empty()) {
    parts.push_back(current);
  }
  return parts;
}

std::vector<std::string> split_commas(const std::string& text) {
  std::vector<std::string> parts;
  std::string current;
  for (char character : text) {
    if (character == ',' || std::isspace(static_cast<unsigned char>(character))) {
      const std::string item = trim(current);
      if (!item.empty()) {
        parts.push_back(item);
      }
      current.clear();
    } else {
      current.push_back(character);
    }
  }
  const std::string item = trim(current);
  if (!item.empty()) {
    parts.push_back(item);
  }
  return parts;
}

bool octet(const std::string& text, int& value) {
  if (text.empty() || text.size() > 3) {
    return false;
  }
  value = 0;
  for (char character : text) {
    if (character < '0' || character > '9') {
      return false;
    }
    value = value * 10 + (character - '0');
  }
  return value <= 255;
}

std::string filename_stem(const std::string& filename) {
  std::string name = filename;
  const auto slash = name.find_last_of("/\\");
  if (slash != std::string::npos) {
    name = name.substr(slash + 1);
  }
  const auto dot = name.find_last_of('.');
  if (dot != std::string::npos && dot > 0) {
    name = name.substr(0, dot);
  }
  std::string clean;
  for (char character : name) {
    const unsigned char value = static_cast<unsigned char>(character);
    if (std::isalnum(value) || character == '-' || character == '_' || character == ' ') {
      clean.push_back(character);
    }
  }
  clean = trim(clean);
  return clean.empty() ? "VPN" : clean;
}

bool looks_like_wireguard(const std::string& text) {
  return text.find("[Interface]") != std::string::npos && text.find("PrivateKey") != std::string::npos;
}

bool looks_like_openvpn(const std::string& text, const std::string& filename) {
  if (filename.size() >= 5) {
    const std::string tail = filename.substr(filename.size() - 5);
    if (tail == ".ovpn" || tail == ".OVPN") {
      return true;
    }
  }
  return text.find("\nremote ") != std::string::npos || text.rfind("remote ", 0) == 0 ||
         text.find("<ca>") != std::string::npos || text.find("\nclient") != std::string::npos ||
         text.rfind("client", 0) == 0;
}

VpnFile parse_openvpn(const std::string& text) {
  VpnFile file;
  file.kind = VpnKind::OpenVpn;
  std::string block;
  std::string block_body;
  std::istringstream lines(text);
  std::string line;
  while (std::getline(lines, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    const std::string trimmed = trim(line);
    if (block.empty() && (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';')) {
      continue;
    }
    if (block.empty() && trimmed.size() > 2 && trimmed.front() == '<' && trimmed.back() == '>' &&
        trimmed[1] != '/') {
      block = trimmed.substr(1, trimmed.size() - 2);
      block_body.clear();
      continue;
    }
    if (!block.empty()) {
      if (trimmed == "</" + block + ">") {
        if (!block_body.empty() && block_body.back() == '\n') {
          block_body.pop_back();
        }
        if (block == "ca") {
          file.openvpn.ca_pem = block_body;
        } else if (block == "cert") {
          file.openvpn.cert_pem = block_body;
        } else if (block == "key") {
          file.openvpn.key_pem = block_body;
        }
        block.clear();
      } else {
        block_body += line;
        block_body.push_back('\n');
      }
      continue;
    }
    const auto tokens = words(trimmed);
    if (tokens.empty()) {
      continue;
    }
    const std::string& key = tokens[0];
    if (key == "remote" && tokens.size() >= 2) {
      file.openvpn.remote = tokens[1];
      if (tokens.size() >= 3) {
        try {
          file.openvpn.port = std::stoi(tokens[2]);
        } catch (const std::exception&) {
          file.openvpn.port = 1194;
        }
      }
      if (tokens.size() >= 4) {
        file.openvpn.proto = tokens[3];
      }
    } else if (key == "proto" && tokens.size() >= 2) {
      file.openvpn.proto = tokens[1];
    } else if (key == "port" && tokens.size() >= 2) {
      try {
        file.openvpn.port = std::stoi(tokens[1]);
      } catch (const std::exception&) {
      }
    } else if (key == "dev" && tokens.size() >= 2) {
      file.openvpn.dev = tokens[1];
    } else if (key == "ca" && tokens.size() >= 2) {
      file.openvpn.ca = tokens[1];
    } else if (key == "cert" && tokens.size() >= 2) {
      file.openvpn.cert = tokens[1];
    } else if (key == "key" && tokens.size() >= 2) {
      file.openvpn.key = tokens[1];
    } else if (key == "auth-user-pass") {
      file.openvpn.user_pass = true;
    } else if (key == "dhcp-option" && tokens.size() >= 3 &&
               (tokens[1] == "DNS" || tokens[1] == "dns")) {
      file.openvpn.dns.push_back(tokens[2]);
    }
  }
  if (file.openvpn.remote.empty()) {
    file.kind = VpnKind::Unknown;
    file.error = "That OpenVPN file has no remote server.";
  } else if (file.openvpn.port < 1 || file.openvpn.port > 65535) {
    file.kind = VpnKind::Unknown;
    file.error = "That OpenVPN file has a port Command Center cannot use.";
  }
  return file;
}

VpnFile parse_wireguard(const std::string& text) {
  VpnFile file;
  file.kind = VpnKind::WireGuard;
  std::string section;
  WgPeer peer;
  bool have_peer = false;
  bool bad_listen_port = false;
  bool bad_keepalive = false;
  auto finish_peer = [&]() {
    if (!have_peer) {
      return;
    }
    if (!peer.public_key.empty()) {
      file.wireguard.peers.push_back(peer);
    }
    peer = {};
    have_peer = false;
  };
  std::istringstream lines(text);
  std::string line;
  while (std::getline(lines, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    const std::string trimmed = trim(line);
    if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';') {
      continue;
    }
    if (trimmed.front() == '[' && trimmed.back() == ']') {
      finish_peer();
      section = trimmed.substr(1, trimmed.size() - 2);
      if (section == "Peer") {
        have_peer = true;
        peer = {};
      }
      continue;
    }
    const auto equal = trimmed.find('=');
    if (equal == std::string::npos) {
      continue;
    }
    const std::string key = trim(trimmed.substr(0, equal));
    const std::string value = trim(trimmed.substr(equal + 1));
    if (section == "Interface") {
      if (key == "PrivateKey") {
        file.wireguard.private_key = value;
      } else if (key == "Address") {
        for (const auto& address : split_commas(value)) {
          file.wireguard.addresses.push_back(address);
        }
      } else if (key == "DNS") {
        for (const auto& dns : split_commas(value)) {
          file.wireguard.dns.push_back(dns);
        }
      } else if (key == "ListenPort") {
        int port = 0;
        if (!parse_u16(value, port)) {
          bad_listen_port = true;
        } else {
          file.wireguard.listen_port = port;
        }
      }
    } else if (section == "Peer") {
      have_peer = true;
      if (key == "PublicKey") {
        peer.public_key = value;
      } else if (key == "PresharedKey") {
        peer.preshared_key = value;
      } else if (key == "Endpoint") {
        peer.endpoint = value;
      } else if (key == "AllowedIPs") {
        peer.allowed_ips = split_commas(value);
      } else if (key == "PersistentKeepalive") {
        int keepalive = 0;
        if (!parse_u16(value, keepalive)) {
          bad_keepalive = true;
        } else {
          peer.keepalive = keepalive;
        }
      }
    }
  }
  finish_peer();
  if (file.wireguard.private_key.empty()) {
    file.kind = VpnKind::Unknown;
    file.error = "That WireGuard file has no private key.";
  } else if (file.wireguard.peers.empty()) {
    file.kind = VpnKind::Unknown;
    file.error = "That WireGuard file has no peer.";
  } else if (file.wireguard.addresses.empty()) {
    file.kind = VpnKind::Unknown;
    file.error = "That WireGuard file has no address.";
  } else if (bad_listen_port) {
    file.kind = VpnKind::Unknown;
    file.error = "That WireGuard file has a listen port Command Center cannot use.";
  } else if (bad_keepalive) {
    file.kind = VpnKind::Unknown;
    file.error = "That WireGuard file has a keepalive Command Center cannot use.";
  }
  return file;
}

}  // namespace

std::string link_status_text(const NetLink& link) {
  std::string state = "Not connected";
  if (link.state == 100) {
    state = "Connected";
  } else if (link.state == 30) {
    state = "Disconnected";
  } else if (link.state == 20) {
    state = "Unavailable";
  } else if (link.state == 10) {
    state = "Unmanaged";
  } else if (link.state == 120) {
    state = "Failed";
  } else if (link.state == 60) {
    state = "Needs a password";
  } else if (link.state >= 40 && link.state < 100) {
    state = "Connecting";
  }
  std::string text = link.kind == "wifi" ? "Wi-Fi" : "Wired";
  if (!link.iface.empty()) {
    text += " (" + link.iface + ")";
  }
  text += ": " + state;
  if (link.state == 100 && !link.detail.empty()) {
    text += " — " + link.detail;
  }
  return text;
}

std::string connection_type_label(const std::string& type) {
  if (type == "802-11-wireless") {
    return "Wi-Fi";
  }
  if (type == "802-3-ethernet") {
    return "Wired";
  }
  if (type == "vpn") {
    return "VPN";
  }
  if (type == "wireguard") {
    return "WireGuard";
  }
  if (type == "tun" || type == "gsm" || type == "bluetooth") {
    return type;
  }
  return type.empty() ? "Connection" : type;
}

std::string format_dns_list(const std::vector<std::string>& dns) {
  std::string text;
  for (const auto& item : dns) {
    if (item.empty()) {
      continue;
    }
    if (!text.empty()) {
      text += ", ";
    }
    text += item;
  }
  return text;
}

std::vector<std::string> split_dns_list(const std::string& text) { return split_commas(text); }

bool ipv4_host_ok(const std::string& host) {
  int octets[4] = {};
  std::size_t start = 0;
  for (int index = 0; index < 4; ++index) {
    const auto dot = host.find('.', start);
    const std::string part =
        host.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
    if (!octet(part, octets[index])) {
      return false;
    }
    if (index < 3) {
      if (dot == std::string::npos) {
        return false;
      }
      start = dot + 1;
    } else if (dot != std::string::npos) {
      return false;
    }
  }
  return true;
}

bool ipv4_cidr_ok(const std::string& text, std::string* host, int* prefix) {
  const auto slash = text.find('/');
  const std::string address = slash == std::string::npos ? text : text.substr(0, slash);
  if (!ipv4_host_ok(address)) {
    return false;
  }
  int bits = 24;
  if (slash != std::string::npos) {
    const std::string tail = text.substr(slash + 1);
    if (tail.empty()) {
      return false;
    }
    bits = 0;
    for (char character : tail) {
      if (character < '0' || character > '9') {
        return false;
      }
      bits = bits * 10 + (character - '0');
    }
    if (bits > 32) {
      return false;
    }
  }
  if (host != nullptr) {
    *host = address;
  }
  if (prefix != nullptr) {
    *prefix = bits;
  }
  return true;
}

std::string ipv4_edit_error(const Ipv4Edit& edit) {
  if (edit.method != "manual") {
    return {};
  }
  if (edit.address.empty()) {
    return "Enter an IPv4 address such as 192.168.1.20.";
  }
  std::string host;
  int prefix = edit.prefix;
  if (edit.address.find('/') != std::string::npos) {
    if (!ipv4_cidr_ok(edit.address, &host, &prefix)) {
      return "Enter an IPv4 address such as 192.168.1.20/24.";
    }
  } else if (!ipv4_host_ok(edit.address)) {
    return "Enter an IPv4 address such as 192.168.1.20.";
  }
  if (prefix < 0 || prefix > 32) {
    return "The network prefix must be from 0 to 32.";
  }
  if (!edit.gateway.empty() && !ipv4_host_ok(edit.gateway)) {
    return "The gateway must be an IPv4 address.";
  }
  for (const auto& dns : split_dns_list(edit.dns)) {
    if (!ipv4_host_ok(dns)) {
      return "Each DNS server must be an IPv4 address.";
    }
  }
  return {};
}

VpnFile parse_vpn_file(const std::string& text, const std::string& filename) {
  if (looks_like_wireguard(text)) {
    return parse_wireguard(text);
  }
  if (looks_like_openvpn(text, filename)) {
    return parse_openvpn(text);
  }
  VpnFile file;
  file.error = "Command Center can import OpenVPN and WireGuard files.";
  return file;
}

std::string vpn_connection_name(const std::string& filename) { return filename_stem(filename); }


bool ipv6_host_ok(const std::string& host) {
  if (host.empty() || host.find(':') == std::string::npos) {
    return false;
  }
  in6_addr address{};
  return inet_pton(AF_INET6, host.c_str(), &address) == 1;
}

std::string ipv6_edit_error(const Ipv6Edit& edit) {
  if (edit.method != "manual") {
    return {};
  }
  std::string host = trim(edit.address);
  int prefix = edit.prefix;
  if (host.empty()) {
    return "Enter an IPv6 address such as 2001:db8::20.";
  }
  const auto slash = host.find('/');
  if (slash != std::string::npos) {
    const std::string bits = host.substr(slash + 1);
    host = host.substr(0, slash);
    if (bits.empty() || bits.size() > 3 ||
        !std::all_of(bits.begin(), bits.end(), [](char c) { return c >= '0' && c <= '9'; })) {
      return "Enter an IPv6 address such as 2001:db8::20/64.";
    }
    prefix = std::stoi(bits);
  }
  if (!ipv6_host_ok(host)) {
    return "Enter an IPv6 address such as 2001:db8::20.";
  }
  if (prefix < 1 || prefix > 128) {
    return "The IPv6 prefix must be from 1 to 128.";
  }
  if (!trim(edit.gateway).empty() && !ipv6_host_ok(trim(edit.gateway))) {
    return "The IPv6 gateway must be an IPv6 address.";
  }
  for (const auto& dns : split_dns_list(edit.dns)) {
    if (!ipv6_host_ok(dns)) {
      return "Each IPv6 DNS server must be an IPv6 address.";
    }
  }
  return {};
}

namespace {

// NM80211ApSecurityFlags
constexpr unsigned kSecKeyMgmtPsk = 0x100;
constexpr unsigned kSecKeyMgmt8021x = 0x200;
constexpr unsigned kSecKeyMgmtSae = 0x400;
constexpr unsigned kSecKeyMgmtOwe = 0x800;
constexpr unsigned kSecKeyMgmtOweTm = 0x1000;
constexpr unsigned kSecKeyMgmtEapSuiteB = 0x2000;
constexpr unsigned kApFlagPrivacy = 0x1;

bool hex_text(const std::string& text) {
  return std::all_of(text.begin(), text.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
}

}  // namespace

WifiSecurity wifi_security_from_flags(unsigned flags, unsigned wpa_flags, unsigned rsn_flags) {
  const unsigned both = wpa_flags | rsn_flags;
  if ((both & (kSecKeyMgmt8021x | kSecKeyMgmtEapSuiteB)) != 0) {
    return WifiSecurity::Enterprise;
  }
  if ((rsn_flags & kSecKeyMgmtSae) != 0 && (both & kSecKeyMgmtPsk) == 0) {
    return WifiSecurity::Wpa3Sae;
  }
  if ((both & kSecKeyMgmtPsk) != 0) {
    return WifiSecurity::WpaPsk;
  }
  if ((rsn_flags & kSecKeyMgmtSae) != 0) {
    return WifiSecurity::Wpa3Sae;
  }
  if ((rsn_flags & (kSecKeyMgmtOwe | kSecKeyMgmtOweTm)) != 0) {
    return WifiSecurity::Owe;
  }
  if ((flags & kApFlagPrivacy) != 0 && both == 0) {
    return WifiSecurity::Wep;
  }
  if ((flags & kApFlagPrivacy) != 0) {
    // Privacy with only cipher bits and no key management: treat as WPA Personal.
    return WifiSecurity::WpaPsk;
  }
  return WifiSecurity::Open;
}

WifiSecurity wifi_security_from_key_mgmt(const std::string& key_mgmt) {
  if (key_mgmt == "wpa-psk") {
    return WifiSecurity::WpaPsk;
  }
  if (key_mgmt == "sae") {
    return WifiSecurity::Wpa3Sae;
  }
  if (key_mgmt == "owe") {
    return WifiSecurity::Owe;
  }
  if (key_mgmt == "none" || key_mgmt == "ieee8021x") {
    return WifiSecurity::Wep;
  }
  if (key_mgmt.rfind("wpa-eap", 0) == 0) {
    return WifiSecurity::Enterprise;
  }
  return WifiSecurity::Open;
}

std::string ssid_display(const std::string& bytes) {
  std::string out;
  const char* at = bytes.data();
  const char* end = at + bytes.size();
  auto escape = [&out](unsigned char byte) {
    static const char* hex = "0123456789ABCDEF";
    out += "\\x";
    out.push_back(hex[byte >> 4]);
    out.push_back(hex[byte & 15]);
  };
  while (at < end) {
    const gunichar ch = g_utf8_get_char_validated(at, end - at);
    if (ch == static_cast<gunichar>(-1) || ch == static_cast<gunichar>(-2)) {
      escape(static_cast<unsigned char>(*at));
      ++at;
      continue;
    }
    const char* next = g_utf8_next_char(at);
    const bool bidi = (ch >= 0x202A && ch <= 0x202E) || (ch >= 0x2066 && ch <= 0x2069) || ch == 0x200E ||
                      ch == 0x200F || ch == 0x061C;
    if (ch < 0x20 || ch == 0x7F || bidi) {
      for (const char* byte = at; byte < next; ++byte) {
        escape(static_cast<unsigned char>(*byte));
      }
    } else {
      out.append(at, next);
    }
    at = next;
  }
  return out;
}

std::string wifi_security_label(WifiSecurity security) {
  switch (security) {
    case WifiSecurity::Open:
      return "Open";
    case WifiSecurity::Owe:
      return "Open, encrypted";
    case WifiSecurity::Wep:
      return "WEP";
    case WifiSecurity::WpaPsk:
      return "WPA/WPA2 Personal";
    case WifiSecurity::Wpa3Sae:
      return "WPA3 Personal";
    case WifiSecurity::Enterprise:
      return "WPA/WPA2/WPA3 Enterprise";
  }
  return "Open";
}

std::string wifi_key_mgmt(WifiSecurity security) {
  switch (security) {
    case WifiSecurity::Open:
      return {};
    case WifiSecurity::Owe:
      return "owe";
    case WifiSecurity::Wep:
      return "none";
    case WifiSecurity::WpaPsk:
      return "wpa-psk";
    case WifiSecurity::Wpa3Sae:
      return "sae";
    case WifiSecurity::Enterprise:
      return "wpa-eap";
  }
  return {};
}

bool wifi_needs_secret(WifiSecurity security) {
  return security == WifiSecurity::Wep || security == WifiSecurity::WpaPsk ||
         security == WifiSecurity::Wpa3Sae;
}

std::string wifi_signal_icon(int strength) {
  if (strength >= 75) {
    return "network-wireless-signal-excellent";
  }
  if (strength >= 50) {
    return "network-wireless-signal-good";
  }
  if (strength >= 25) {
    return "network-wireless-signal-ok";
  }
  if (strength > 0) {
    return "network-wireless-signal-weak";
  }
  return "network-wireless-signal-none";
}

std::string wifi_row_detail(const WifiNetwork& network) {
  std::string detail = wifi_security_label(network.security);
  detail += " · " + std::to_string(std::clamp(network.strength, 0, 100)) + "%";
  if (network.frequency >= 5925) {
    detail += " · 6 GHz";
  } else if (network.frequency >= 4900) {
    detail += " · 5 GHz";
  } else if (network.frequency > 0) {
    detail += " · 2.4 GHz";
  }
  if (network.active) {
    detail += " · Connected";
  } else if (!network.saved_uuid.empty()) {
    detail += " · Saved";
  }
  if (network.twin) {
    detail += " · Another network uses this name";
  }
  return detail;
}

WifiClass wifi_class(WifiSecurity security) {
  switch (security) {
    case WifiSecurity::Open:
    case WifiSecurity::Owe:
      return WifiClass::Open;
    case WifiSecurity::Wep:
      return WifiClass::Wep;
    case WifiSecurity::WpaPsk:
    case WifiSecurity::Wpa3Sae:
      return WifiClass::Personal;
    case WifiSecurity::Enterprise:
      return WifiClass::Enterprise;
  }
  return WifiClass::Open;
}

WifiClass wifi_class_for_key_mgmt(const std::string& key_mgmt) {
  if (key_mgmt == "none" || key_mgmt == "ieee8021x") {
    return WifiClass::Wep;
  }
  if (key_mgmt == "wpa-psk" || key_mgmt == "sae") {
    return WifiClass::Personal;
  }
  if (key_mgmt == "wpa-eap" || key_mgmt == "wpa-eap-suite-b-192") {
    return WifiClass::Enterprise;
  }
  return WifiClass::Open;
}

bool connection_listed(const std::string& type, const std::string& interface_name) {
  return type != "loopback" && interface_name != "lo";
}

std::string saved_wifi_uuid(const std::vector<NetConnection>& connections, const std::string& ssid,
                            WifiSecurity security) {
  std::vector<NetConnection> same;
  for (const auto& connection : connections) {
    if (connection.wifi && wifi_class_for_key_mgmt(connection.key_mgmt) == wifi_class(security)) {
      same.push_back(connection);
    }
  }
  return saved_wifi_uuid(same, ssid);
}

std::vector<WifiNetwork> merge_wifi_networks(const std::vector<WifiNetwork>& access_points) {
  std::vector<WifiNetwork> merged;
  for (const auto& point : access_points) {
    if (point.ssid.empty()) {
      continue;
    }
    // One row per name and kind of security: an open access point with a
    // secured network's name never takes over that row.
    auto found = std::find_if(merged.begin(), merged.end(), [&](const WifiNetwork& have) {
      return have.ssid == point.ssid && wifi_class(have.security) == wifi_class(point.security);
    });
    if (found == merged.end()) {
      merged.push_back(point);
      continue;
    }
    const bool take = (point.active && !found->active) ||
                      (point.active == found->active && point.strength > found->strength);
    const std::string saved = found->saved_uuid.empty() ? point.saved_uuid : found->saved_uuid;
    const bool active = found->active || point.active;
    if (take) {
      *found = point;
    }
    found->saved_uuid = saved;
    found->active = active;
  }
  for (auto& row : merged) {
    for (const auto& other : merged) {
      if (&row != &other && row.ssid == other.ssid) {
        row.twin = true;
      }
    }
  }
  return sorted_wifi(std::move(merged));
}

std::vector<WifiNetwork> sorted_wifi(std::vector<WifiNetwork> rows) {
  std::stable_sort(rows.begin(), rows.end(), [](const WifiNetwork& a, const WifiNetwork& b) {
    if (a.active != b.active) {
      return a.active;
    }
    if (a.strength != b.strength) {
      return a.strength > b.strength;
    }
    return a.ssid < b.ssid;
  });
  return rows;
}

std::string wifi_order_key(const WifiNetwork& network) {
  return network.ssid + '\x01' + std::to_string(static_cast<int>(wifi_class(network.security)));
}

void keep_wifi_order(std::vector<WifiNetwork>& rows, const std::vector<std::string>& order) {
  auto place = [&order](const WifiNetwork& network) {
    const std::string key = wifi_order_key(network);
    for (std::size_t at = 0; at < order.size(); ++at) {
      if (order[at] == key) {
        return at;
      }
    }
    return order.size();
  };
  std::stable_sort(rows.begin(), rows.end(),
                   [&place](const WifiNetwork& a, const WifiNetwork& b) { return place(a) < place(b); });
}

std::string saved_wifi_uuid(const std::vector<NetConnection>& connections, const std::string& ssid) {
  std::string uuid;
  for (const auto& connection : connections) {
    if (!connection.wifi || connection.ssid != ssid) {
      continue;
    }
    if (connection.active) {
      return connection.uuid;
    }
    if (uuid.empty()) {
      uuid = connection.uuid;
    }
  }
  return uuid;
}

std::string connection_draft_error(const ConnectionDraft& draft) {
  if (draft.kind == "wifi") {
    const std::string& raw = draft.ssid_bytes.empty() ? draft.ssid : draft.ssid_bytes;
    if (raw.empty()) {
      return "Enter the network name (SSID).";
    }
    if (raw.size() > 32) {
      return "That network name is too long. Wi-Fi names can be at most 32 bytes, which is fewer "
             "letters when they are accented or not Latin.";
    }
    const std::string& secret = draft.secret;
    if (draft.security == WifiSecurity::WpaPsk) {
      const bool hex64 = secret.size() == 64 && hex_text(secret);
      if (!hex64 && (secret.size() < 8 || secret.size() > 63)) {
        return "The Wi-Fi password must be 8 to 63 characters long.";
      }
    } else if (draft.security == WifiSecurity::Wpa3Sae) {
      if (secret.empty()) {
        return "Enter the WPA3 password.";
      }
    } else if (draft.security == WifiSecurity::Wep) {
      const bool ascii = secret.size() == 5 || secret.size() == 13;
      const bool hex = (secret.size() == 10 || secret.size() == 26) && hex_text(secret);
      if (!ascii && !hex) {
        return "A WEP key has 5 or 13 characters, or 10 or 26 hex digits.";
      }
    } else if (draft.security == WifiSecurity::Enterprise) {
      const EapSettings& eap = draft.eap;
      if (eap.method != "peap" && eap.method != "ttls" && eap.method != "tls") {
        return "Choose PEAP, TTLS, or TLS.";
      }
      if (eap.identity.empty()) {
        return "Enter the identity (user name).";
      }
      if (eap.method == "tls") {
        if (eap.client_cert.empty()) {
          return "TLS needs a user certificate.";
        }
        if (eap.private_key.empty()) {
          return "TLS needs a private key.";
        }
      } else {
        if (eap.password.empty()) {
          return "Enter the password.";
        }
        if (eap.phase2.empty()) {
          return "Choose the inner authentication.";
        }
      }
      if (eap.ca_cert.empty() && !eap.no_ca) {
        return "Choose a CA certificate, or tick that none is required.";
      }
    }
  } else if (draft.kind != "ethernet") {
    return "Choose Wi-Fi or Wired.";
  }
  if (draft.ipv4.method != "auto" && draft.ipv4.method != "manual" && draft.ipv4.method != "disabled" &&
      draft.ipv4.method != "link-local" && draft.ipv4.method != "shared") {
    return "Choose an IPv4 method.";
  }
  const std::string ipv4 = ipv4_edit_error(draft.ipv4);
  if (!ipv4.empty()) {
    return ipv4;
  }
  const std::string& six = draft.ipv6.method;
  if (six != "auto" && six != "dhcp" && six != "manual" && six != "link-local" && six != "disabled" &&
      six != "ignore") {
    return "Choose an IPv6 method.";
  }
  return ipv6_edit_error(draft.ipv6);
}

std::string connection_draft_name(const ConnectionDraft& draft) {
  if (!draft.name.empty()) {
    return draft.name;
  }
  if (draft.kind == "wifi") {
    return draft.ssid;
  }
  return draft.iface.empty() ? "Wired connection" : "Wired connection (" + draft.iface + ")";
}

}  // namespace lcos
