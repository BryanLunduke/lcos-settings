// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/nm_build.hpp"

#include <arpa/inet.h>

#include <cstring>

namespace lcos {
namespace {

std::string take(GError* error, const char* fallback) {
  std::string text = fallback;
  if (error != nullptr) {
    if (error->message != nullptr && error->message[0] != '\0') {
      text = error->message;
    }
    g_error_free(error);
  }
  return text;
}

std::string trim(const std::string& text) {
  const auto begin = text.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) {
    return {};
  }
  const auto end = text.find_last_not_of(" \t\r\n");
  return text.substr(begin, end - begin + 1);
}

// "fe80::1/64" or "10.0.0.2/24" with a separate prefix as the fallback.
bool split_cidr(const std::string& text, int fallback, std::string& host, int& prefix) {
  host = trim(text);
  prefix = fallback;
  const auto slash = host.find('/');
  if (slash == std::string::npos) {
    return !host.empty();
  }
  try {
    prefix = std::stoi(host.substr(slash + 1));
  } catch (const std::exception&) {
    return false;
  }
  host = host.substr(0, slash);
  return !host.empty();
}

bool fill_ip(NMSettingIPConfig* ip, int family, const std::string& method, const std::string& address,
             int prefix, const std::string& gateway, const std::string& dns, std::string* error) {
  g_object_set(ip, NM_SETTING_IP_CONFIG_METHOD, method.c_str(), nullptr);
  nm_setting_ip_config_clear_addresses(ip);
  nm_setting_ip_config_clear_dns(ip);
  g_object_set(ip, NM_SETTING_IP_CONFIG_GATEWAY, nullptr, nullptr);
  if (method != "manual") {
    return true;
  }
  std::string host;
  int bits = prefix;
  if (!split_cidr(address, prefix, host, bits)) {
    if (error != nullptr) {
      *error = "That address was not accepted.";
    }
    return false;
  }
  GError* gerror = nullptr;
  NMIPAddress* row = nm_ip_address_new(family, host.c_str(), static_cast<guint>(bits), &gerror);
  if (row == nullptr) {
    if (error != nullptr) {
      *error = take(gerror, "That address was not accepted.");
    } else if (gerror != nullptr) {
      g_error_free(gerror);
    }
    return false;
  }
  nm_setting_ip_config_add_address(ip, row);
  nm_ip_address_unref(row);
  const std::string gate = trim(gateway);
  if (!gate.empty()) {
    g_object_set(ip, NM_SETTING_IP_CONFIG_GATEWAY, gate.c_str(), nullptr);
  }
  for (const auto& server : split_dns_list(dns)) {
    nm_setting_ip_config_add_dns(ip, server.c_str());
  }
  return true;
}

void read_ip(NMSettingIPConfig* ip, std::string& method, std::vector<NetAddress>& addresses,
             std::string& gateway, std::vector<std::string>& dns) {
  if (ip == nullptr) {
    return;
  }
  const char* value = nm_setting_ip_config_get_method(ip);
  if (value != nullptr) {
    method = value;
  }
  addresses.clear();
  const guint count = nm_setting_ip_config_get_num_addresses(ip);
  for (guint index = 0; index < count; ++index) {
    NMIPAddress* address = nm_setting_ip_config_get_address(ip, index);
    NetAddress row;
    const char* text = nm_ip_address_get_address(address);
    row.address = text != nullptr ? text : "";
    row.prefix = static_cast<int>(nm_ip_address_get_prefix(address));
    addresses.push_back(std::move(row));
  }
  const char* gate = nm_setting_ip_config_get_gateway(ip);
  gateway = gate != nullptr ? gate : "";
  dns.clear();
  const guint dns_count = nm_setting_ip_config_get_num_dns(ip);
  for (guint index = 0; index < dns_count; ++index) {
    if (const char* server = nm_setting_ip_config_get_dns(ip, index)) {
      dns.emplace_back(server);
    }
  }
}

bool add_eap(NMConnection* connection, const EapSettings& eap, std::string* error) {
  NMSetting8021x* x = NM_SETTING_802_1X(nm_setting_802_1x_new());
  nm_connection_add_setting(connection, NM_SETTING(x));
  nm_setting_802_1x_add_eap_method(x, eap.method.c_str());
  g_object_set(x, NM_SETTING_802_1X_IDENTITY, eap.identity.c_str(), nullptr);
  if (!eap.anonymous_identity.empty()) {
    g_object_set(x, NM_SETTING_802_1X_ANONYMOUS_IDENTITY, eap.anonymous_identity.c_str(), nullptr);
  }
  if (!eap.domain.empty()) {
    g_object_set(x, NM_SETTING_802_1X_DOMAIN_SUFFIX_MATCH, eap.domain.c_str(), nullptr);
  }
  GError* gerror = nullptr;
  if (!eap.ca_cert.empty()) {
    if (!nm_setting_802_1x_set_ca_cert(x, eap.ca_cert.c_str(), NM_SETTING_802_1X_CK_SCHEME_PATH, nullptr,
                                       &gerror)) {
      if (error != nullptr) {
        *error = "The CA certificate was not accepted: " + take(gerror, "unknown format.");
      }
      return false;
    }
  }
  if (eap.method == "tls") {
    if (!nm_setting_802_1x_set_client_cert(x, eap.client_cert.c_str(), NM_SETTING_802_1X_CK_SCHEME_PATH,
                                           nullptr, &gerror)) {
      if (error != nullptr) {
        *error = "The user certificate was not accepted: " + take(gerror, "unknown format.");
      }
      return false;
    }
    if (!nm_setting_802_1x_set_private_key(
            x, eap.private_key.c_str(),
            eap.private_key_password.empty() ? nullptr : eap.private_key_password.c_str(),
            NM_SETTING_802_1X_CK_SCHEME_PATH, nullptr, &gerror)) {
      if (error != nullptr) {
        *error = "The private key was not accepted: " + take(gerror, "wrong password or format.");
      }
      return false;
    }
  } else {
    g_object_set(x, NM_SETTING_802_1X_PASSWORD, eap.password.c_str(), NM_SETTING_802_1X_PHASE2_AUTH,
                 eap.phase2.c_str(), nullptr);
  }
  return true;
}

}  // namespace

bool apply_ip_settings(NMConnection* connection, const Ipv4Edit& ipv4, const Ipv6Edit& ipv6,
                       std::string* error) {
  NMSettingIPConfig* ip4 = nm_connection_get_setting_ip4_config(connection);
  if (ip4 == nullptr) {
    ip4 = NM_SETTING_IP_CONFIG(nm_setting_ip4_config_new());
    nm_connection_add_setting(connection, NM_SETTING(ip4));
  }
  NMSettingIPConfig* ip6 = nm_connection_get_setting_ip6_config(connection);
  if (ip6 == nullptr) {
    ip6 = NM_SETTING_IP_CONFIG(nm_setting_ip6_config_new());
    nm_connection_add_setting(connection, NM_SETTING(ip6));
  }
  if (!fill_ip(ip4, AF_INET, ipv4.method.empty() ? "auto" : ipv4.method, ipv4.address, ipv4.prefix,
               ipv4.gateway, ipv4.dns, error)) {
    return false;
  }
  return fill_ip(ip6, AF_INET6, ipv6.method.empty() ? "auto" : ipv6.method, ipv6.address, ipv6.prefix,
                 ipv6.gateway, ipv6.dns, error);
}

NMConnection* build_connection(const ConnectionDraft& draft, std::string* error) {
  const std::string invalid = connection_draft_error(draft);
  if (!invalid.empty()) {
    if (error != nullptr) {
      *error = invalid;
    }
    return nullptr;
  }
  NMConnection* connection = nm_simple_connection_new();
  NMSettingConnection* base = NM_SETTING_CONNECTION(nm_setting_connection_new());
  char* uuid = nm_utils_uuid_generate();
  const bool wifi = draft.kind == "wifi";
  const std::string name = connection_draft_name(draft);
  g_object_set(base, NM_SETTING_CONNECTION_ID, name.c_str(), NM_SETTING_CONNECTION_UUID, uuid,
               NM_SETTING_CONNECTION_TYPE,
               wifi ? NM_SETTING_WIRELESS_SETTING_NAME : NM_SETTING_WIRED_SETTING_NAME,
               NM_SETTING_CONNECTION_AUTOCONNECT, draft.autoconnect ? TRUE : FALSE, nullptr);
  if (!wifi && !draft.iface.empty()) {
    g_object_set(base, NM_SETTING_CONNECTION_INTERFACE_NAME, draft.iface.c_str(), nullptr);
  }
  g_free(uuid);
  nm_connection_add_setting(connection, NM_SETTING(base));
  if (wifi) {
    NMSettingWireless* radio = NM_SETTING_WIRELESS(nm_setting_wireless_new());
    const std::string& raw = draft.ssid_bytes.empty() ? draft.ssid : draft.ssid_bytes;
    GBytes* ssid = g_bytes_new(raw.data(), raw.size());
    g_object_set(radio, NM_SETTING_WIRELESS_SSID, ssid, NM_SETTING_WIRELESS_MODE,
                 NM_SETTING_WIRELESS_MODE_INFRA, NM_SETTING_WIRELESS_HIDDEN, draft.hidden ? TRUE : FALSE,
                 nullptr);
    g_bytes_unref(ssid);
    nm_connection_add_setting(connection, NM_SETTING(radio));
    const std::string key_mgmt = wifi_key_mgmt(draft.security);
    if (!key_mgmt.empty()) {
      NMSettingWirelessSecurity* security = NM_SETTING_WIRELESS_SECURITY(nm_setting_wireless_security_new());
      g_object_set(security, NM_SETTING_WIRELESS_SECURITY_KEY_MGMT, key_mgmt.c_str(), nullptr);
      if (draft.security == WifiSecurity::WpaPsk || draft.security == WifiSecurity::Wpa3Sae) {
        g_object_set(security, NM_SETTING_WIRELESS_SECURITY_PSK, draft.secret.c_str(), nullptr);
      } else if (draft.security == WifiSecurity::Wep) {
        nm_setting_wireless_security_set_wep_key(security, 0, draft.secret.c_str());
        g_object_set(security, NM_SETTING_WIRELESS_SECURITY_WEP_KEY_TYPE, NM_WEP_KEY_TYPE_KEY,
                     NM_SETTING_WIRELESS_SECURITY_WEP_TX_KEYIDX, 0u, nullptr);
      }
      nm_connection_add_setting(connection, NM_SETTING(security));
      if (draft.security == WifiSecurity::Enterprise && !add_eap(connection, draft.eap, error)) {
        g_object_unref(connection);
        return nullptr;
      }
    }
  } else {
    nm_connection_add_setting(connection, nm_setting_wired_new());
  }
  if (!apply_ip_settings(connection, draft.ipv4, draft.ipv6, error)) {
    g_object_unref(connection);
    return nullptr;
  }
  GError* gerror = nullptr;
  if (!nm_connection_verify(connection, &gerror)) {
    if (error != nullptr) {
      *error = take(gerror, "NetworkManager would not accept that connection.");
    } else if (gerror != nullptr) {
      g_error_free(gerror);
    }
    g_object_unref(connection);
    return nullptr;
  }
  return connection;
}

void read_connection_details(NMConnection* connection, NetConnection& info) {
  if (NMSettingWireless* radio = nm_connection_get_setting_wireless(connection)) {
    if (GBytes* ssid = nm_setting_wireless_get_ssid(radio)) {
      gsize length = 0;
      const auto* data = static_cast<const char*>(g_bytes_get_data(ssid, &length));
      info.ssid_bytes = data != nullptr ? std::string(data, length) : std::string();
      info.ssid = ssid_display(info.ssid_bytes);
    }
  }
  if (NMSettingWirelessSecurity* security = nm_connection_get_setting_wireless_security(connection)) {
    const char* key_mgmt = nm_setting_wireless_security_get_key_mgmt(security);
    info.key_mgmt = key_mgmt != nullptr ? key_mgmt : "";
  }
  info.ipv4_method = "auto";
  read_ip(nm_connection_get_setting_ip4_config(connection), info.ipv4_method, info.addresses, info.gateway,
          info.dns);
  info.ipv6_method = "auto";
  read_ip(nm_connection_get_setting_ip6_config(connection), info.ipv6_method, info.addresses6, info.gateway6,
          info.dns6);
}

}  // namespace lcos
