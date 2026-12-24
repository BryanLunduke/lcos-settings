// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/nm_client.hpp"

#include "backends/nm_build.hpp"

#include "logic/atomic_file.hpp"
#include "logic/sample.hpp"

#include <NetworkManager.h>

#include <gio/gio.h>

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>
#include <cstring>

namespace lcos {
namespace {

std::string take_error(GError* error, const char* fallback) {
  std::string text = fallback;
  if (error != nullptr) {
    if (error->message != nullptr) {
      text = error->message;
    }
    g_error_free(error);
  }
  return text;
}

bool name_is_owned(const char* name) {
  GError* error = nullptr;
  GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &error);
  if (bus == nullptr) {
    if (error != nullptr) {
      g_error_free(error);
    }
    return false;
  }
  GVariant* reply = g_dbus_connection_call_sync(
      bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameHasOwner",
      g_variant_new("(s)", name), G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NONE, 1500, nullptr,
      &error);
  g_object_unref(bus);
  if (reply == nullptr) {
    if (error != nullptr) {
      g_error_free(error);
    }
    return false;
  }
  gboolean owned = FALSE;
  g_variant_get(reply, "(b)", &owned);
  g_variant_unref(reply);
  return owned != FALSE;
}

bool plugin_file_exists(const char* needle) {
  const char* roots[] = {"/usr/lib/NetworkManager", "/usr/lib/x86_64-linux-gnu/NetworkManager",
                         "/usr/lib/aarch64-linux-gnu/NetworkManager"};
  for (const char* root : roots) {
    GDir* directory = g_dir_open(root, 0, nullptr);
    if (directory == nullptr) {
      continue;
    }
    const char* name = nullptr;
    while ((name = g_dir_read_name(directory)) != nullptr) {
      if (std::strstr(name, needle) != nullptr) {
        g_dir_close(directory);
        return true;
      }
      const std::string child = std::string(root) + "/" + name;
      GDir* nested = g_dir_open(child.c_str(), 0, nullptr);
      if (nested == nullptr) {
        continue;
      }
      const char* inner = nullptr;
      while ((inner = g_dir_read_name(nested)) != nullptr) {
        if (std::strstr(inner, needle) != nullptr) {
          g_dir_close(nested);
          g_dir_close(directory);
          return true;
        }
      }
      g_dir_close(nested);
    }
    g_dir_close(directory);
  }
  return false;
}

NetPlugins detect_plugins() {
  NetPlugins plugins;
  GSList* list = nm_vpn_plugin_info_list_load();
  if (nm_vpn_plugin_info_list_find_by_service(list, "org.freedesktop.NetworkManager.openvpn") !=
          nullptr ||
      nm_vpn_plugin_info_list_find_by_name(list, "openvpn") != nullptr) {
    plugins.openvpn = true;
  }
  g_slist_free_full(list, g_object_unref);
  if (!plugins.openvpn) {
    plugins.openvpn = plugin_file_exists("openvpn");
  }
  plugins.wireguard = plugin_file_exists("wireguard");
  return plugins;
}

std::string ssid_bytes(GBytes* ssid) {
  if (ssid == nullptr) {
    return {};
  }
  gsize length = 0;
  const char* data = static_cast<const char*>(g_bytes_get_data(ssid, &length));
  return data != nullptr ? std::string(data, length) : std::string();
}

// Display text for an SSID (CODE-REVIEW #25): UTF-8 as is, other bytes escaped.
std::string ssid_text(GBytes* ssid) { return ssid_display(ssid_bytes(ssid)); }

NMRemoteConnection* connection_by_uuid(NMClient* client, const std::string& uuid) {
  if (client == nullptr || uuid.empty()) {
    return nullptr;
  }
  return nm_client_get_connection_by_uuid(client, uuid.c_str());
}

// One NMClient for the whole app (CODE-REVIEW #5), made without blocking by
// NmClient::prepare_shared(). libnm keeps it current from the main loop.
// Until it is ready (and in programs that never ask for it, such as the
// service tests) each call opens its own client as before.
NMClient* g_shared_client = nullptr;
bool g_shared_starting = false;
std::vector<std::function<void()>>& shared_waiters() {
  static std::vector<std::function<void()>> waiters;
  return waiters;
}

NMClient* shared_ready() {
  return g_shared_client != nullptr && nm_client_get_nm_running(g_shared_client) ? g_shared_client : nullptr;
}

NMClient* open_client(std::string* error) {
  if (NMClient* shared = shared_ready()) {
    return NM_CLIENT(g_object_ref(shared));
  }
  if (!name_is_owned("org.freedesktop.NetworkManager")) {
    if (error != nullptr) {
      *error = "NetworkManager is not running.";
    }
    return nullptr;
  }
  GError* gerror = nullptr;
  NMClient* client = nm_client_new(nullptr, &gerror);
  if (client == nullptr || !nm_client_get_nm_running(client)) {
    if (error != nullptr) {
      *error = take_error(gerror, "NetworkManager is not running.");
    } else if (gerror != nullptr) {
      g_error_free(gerror);
    }
    if (client != nullptr) {
      g_object_unref(client);
    }
    return nullptr;
  }
  return client;
}

// Inline OpenVPN keys go to a file named after the connection's UUID, so two
// profiles whose names look alike never share (or overwrite) a key file.
bool write_pem(const std::string& uuid, const char* leaf, const std::string& pem, std::string* path,
               std::string* error) {
  path->clear();
  if (pem.empty()) {
    return true;
  }
  const char* config = g_get_user_config_dir();
  const std::string root = config != nullptr ? config : "/tmp";
  const std::string directory = root + "/lcos-settings/vpn";
  if (g_mkdir_with_parents(directory.c_str(), 0700) != 0) {
    *error = "Could not save the VPN's keys in " + directory + ".";
    return false;
  }
  const std::string target = directory + "/" + uuid + "-" + leaf + ".pem";
  ReplaceRequest request;
  request.mode_if_new = 0600;
  std::string why;
  if (!replace_regular_file(target, pem + "\n", request, &why)) {
    *error = "Could not save the VPN's keys: " + why;
    return false;
  }
  *path = target;
  return true;
}

bool ipv6_text(const std::string& text) { return text.find(':') != std::string::npos; }

// One libnm request in flight. The state lives on the heap and is shared by
// the reply callback and the timeout, so a reply that arrives after we gave
// up (or after the caller is gone) only touches this object, never a stack
// frame. The request carries a GCancellable that the timeout cancels.
int g_reply_timeout_ms = 25000;

enum class OpKind { Activate, Deactivate, AddAndActivate, Add };

struct NmOp {
  OpKind kind = OpKind::Activate;
  GCancellable* cancel = g_cancellable_new();
  guint timer = 0;
  bool finished = false;
  const char* fallback = "";
  NmClient::Done done;
  GObject* client = nullptr;
  ~NmOp() {
    g_object_unref(cancel);
    if (client != nullptr) {
      g_object_unref(client);
    }
  }
};
using OpRef = std::shared_ptr<NmOp>;

void op_finish(const OpRef& op, const NmResult& result) {
  if (op->finished) {
    return;
  }
  op->finished = true;
  if (op->timer != 0) {
    g_source_remove(op->timer);
    op->timer = 0;
  }
  NmClient::Done done = std::move(op->done);
  op->done = nullptr;
  if (done) {
    done(result);
  }
}

void op_reply(GObject* source, GAsyncResult* result, gpointer user) {
  std::unique_ptr<OpRef> box(static_cast<OpRef*>(user));
  const OpRef op = *box;
  GError* error = nullptr;
  GObject* object = nullptr;
  bool ok = false;
  switch (op->kind) {
    case OpKind::Activate:
      object = G_OBJECT(nm_client_activate_connection_finish(NM_CLIENT(source), result, &error));
      ok = object != nullptr;
      break;
    case OpKind::Deactivate:
      ok = nm_client_deactivate_connection_finish(NM_CLIENT(source), result, &error) != FALSE;
      break;
    case OpKind::AddAndActivate:
      object = G_OBJECT(nm_client_add_and_activate_connection_finish(NM_CLIENT(source), result, &error));
      ok = object != nullptr;
      break;
    case OpKind::Add:
      object = G_OBJECT(nm_client_add_connection_finish(NM_CLIENT(source), result, &error));
      ok = object != nullptr;
      break;
  }
  if (object != nullptr) {
    g_object_unref(object);
  }
  NmResult outcome;
  if (!ok) {
    if (error != nullptr && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
      // Our own timeout cancelled it and has already reported.
      g_error_free(error);
      return;
    }
    outcome.error = take_error(error, op->fallback);
  } else if (error != nullptr) {
    g_error_free(error);
  }
  op_finish(op, outcome);
}

gboolean op_timeout(gpointer user) {
  const OpRef op = *static_cast<OpRef*>(user);
  op->timer = 0;  // GLib removes this source when we return.
  g_cancellable_cancel(op->cancel);
  NmResult outcome;
  outcome.timed_out = true;
  outcome.error = "NetworkManager is still working on it. The list updates when it finishes.";
  op_finish(op, outcome);
  return G_SOURCE_REMOVE;
}

void delete_op_box(gpointer user) { delete static_cast<OpRef*>(user); }

OpRef start_op(NMClient* client, OpKind kind, const char* fallback, NmClient::Done done) {
  auto op = std::make_shared<NmOp>();
  op->client = G_OBJECT(g_object_ref(client));
  op->kind = kind;
  op->fallback = fallback;
  op->done = std::move(done);
  op->timer = g_timeout_add_full(G_PRIORITY_DEFAULT, static_cast<guint>(g_reply_timeout_ms), op_timeout,
                                 new OpRef(op), delete_op_box);
  return op;
}

gpointer reply_box(const OpRef& op) { return new OpRef(op); }

// Reports on the next main-loop turn, so callers always see the same order
// (start returns, then done runs) whether or not a request was sent.
void post_result(NmClient::Done done, const NmResult& result) {
  if (!done) {
    return;
  }
  auto* box = new std::pair<NmClient::Done, NmResult>(std::move(done), result);
  g_idle_add_full(
      G_PRIORITY_DEFAULT_IDLE,
      [](gpointer user) -> gboolean {
        auto* pair = static_cast<std::pair<NmClient::Done, NmResult>*>(user);
        pair->first(pair->second);
        return G_SOURCE_REMOVE;
      },
      box, [](gpointer user) { delete static_cast<std::pair<NmClient::Done, NmResult>*>(user); });
}

NmResult error_result(const std::string& text) {
  NmResult result;
  result.error = text;
  return result;
}

// The blocking forms, kept for scripts and tests: run the async request and
// a private loop until it reports. The loop and the result live on the heap.
template <typename Start>
std::string run_blocking(Start start) {
  struct State {
    GMainLoop* loop = nullptr;
    bool done = false;
    std::string error;
  };
  auto state = std::make_shared<State>();
  GMainContext* context = g_main_context_get_thread_default();
  state->loop = g_main_loop_new(context, FALSE);
  start([state](const NmResult& result) {
    state->error = result.error;
    state->done = true;
    if (state->loop != nullptr) {
      g_main_loop_quit(state->loop);
    }
  });
  if (!state->done) {
    g_main_loop_run(state->loop);
  }
  g_main_loop_unref(state->loop);
  state->loop = nullptr;
  return state->error;
}

NMDevice* first_device(NMClient* client, NMDeviceType type) {
  const GPtrArray* devices = nm_client_get_devices(client);
  for (guint index = 0; devices != nullptr && index < devices->len; ++index) {
    auto* device = NM_DEVICE(g_ptr_array_index(devices, index));
    if (nm_device_get_device_type(device) == type) {
      return device;
    }
  }
  return nullptr;
}

NMDevice* device_by_path(NMClient* client, const std::string& path) {
  if (path.empty()) {
    return nullptr;
  }
  const GPtrArray* devices = nm_client_get_devices(client);
  for (guint index = 0; devices != nullptr && index < devices->len; ++index) {
    auto* device = NM_DEVICE(g_ptr_array_index(devices, index));
    const char* own = nm_object_get_path(NM_OBJECT(device));
    if (own != nullptr && path == own) {
      return device;
    }
  }
  return nullptr;
}

void add_connection_async(NMClient* client, NMConnection* connection, NmClient::Done done) {
  OpRef op = start_op(client, OpKind::Add, "NetworkManager did not save that connection.", std::move(done));
  nm_client_add_connection_async(client, connection, TRUE, op->cancel, op_reply, reply_box(op));
}

NetSnapshot sample_snapshot() {
  NetSnapshot snapshot;
  snapshot.available = true;
  snapshot.plugins.openvpn = true;
  snapshot.plugins.wireguard = true;
  NetLink wired;
  wired.kind = "wired";
  wired.iface = "eth0";
  wired.state = 100;
  wired.detail = "Office";
  NetLink wifi;
  wifi.kind = "wifi";
  wifi.iface = "wlan0";
  wifi.state = 100;
  wifi.detail = "LCOS";
  snapshot.links.push_back(wired);
  snapshot.links.push_back(wifi);
  NetConnection home;
  home.uuid = "sample-wifi";
  home.name = "LCOS";
  home.type = "802-11-wireless";
  home.wifi = true;
  home.autoconnect = true;
  home.ipv4_method = "auto";
  NetConnection desk;
  desk.uuid = "sample-wired";
  desk.name = "Office";
  desk.type = "802-3-ethernet";
  desk.autoconnect = true;
  desk.ipv4_method = "manual";
  desk.addresses.push_back({"192.168.1.20", 24});
  desk.gateway = "192.168.1.1";
  desk.dns = {"192.168.1.1"};
  home.ssid = "LCOS";
  home.key_mgmt = "wpa-psk";
  home.active = true;
  desk.active = true;
  desk.ipv6_method = "auto";
  snapshot.connections.push_back(home);
  snapshot.connections.push_back(desk);
  snapshot.wifi_device = true;
  struct Row {
    const char* ssid;
    int strength;
    int frequency;
    WifiSecurity security;
  };
  const Row rows[] = {{"LCOS", 82, 5180, WifiSecurity::WpaPsk},
                      {"Lunduke Journal Guest", 64, 2437, WifiSecurity::Open},
                      {"Campus-Secure", 58, 5745, WifiSecurity::Enterprise},
                      {"Neighbor 6E", 31, 5955, WifiSecurity::Wpa3Sae},
                      {"Printer-Direct", 18, 2412, WifiSecurity::WpaPsk}};
  int number = 0;
  for (const Row& row : rows) {
    WifiNetwork network;
    network.ssid = row.ssid;
    network.strength = row.strength;
    network.frequency = row.frequency;
    network.security = row.security;
    network.iface = "wlan0";
    network.device_path = "/sample/wlan0";
    network.ap_path = "/sample/ap/" + std::to_string(number++);
    network.active = network.ssid == "LCOS";
    network.saved_uuid = saved_wifi_uuid(snapshot.connections, network.ssid, network.security);
    snapshot.wifi.push_back(network);
  }
  return snapshot;
}

}  // namespace

NetSnapshot NmClient::snapshot(bool sample) const {
  if (sample) {
    return sample_snapshot();
  }
  NetSnapshot snapshot;
  std::string error;
  NMClient* client = open_client(&error);
  if (client == nullptr) {
    snapshot.error = error.empty() ? "NetworkManager is not running." : error;
    return snapshot;
  }
  snapshot.available = true;
  snapshot.plugins = detect_plugins();
  snapshot.wifi_enabled = nm_client_wireless_get_enabled(client) != FALSE;
  std::vector<WifiNetwork> raw_wifi;
  const GPtrArray* devices = nm_client_get_devices(client);
  if (devices != nullptr) {
    for (guint index = 0; index < devices->len; ++index) {
      auto* device = NM_DEVICE(g_ptr_array_index(devices, index));
      const NMDeviceType type = nm_device_get_device_type(device);
      if (type != NM_DEVICE_TYPE_ETHERNET && type != NM_DEVICE_TYPE_WIFI) {
        continue;
      }
      NetLink link;
      link.kind = type == NM_DEVICE_TYPE_WIFI ? "wifi" : "wired";
      const char* iface = nm_device_get_iface(device);
      link.iface = iface != nullptr ? iface : "";
      link.state = static_cast<int>(nm_device_get_state(device));
      if (NM_IS_DEVICE_WIFI(device)) {
        NMAccessPoint* point = nm_device_wifi_get_active_access_point(NM_DEVICE_WIFI(device));
        if (point != nullptr) {
          link.detail = ssid_text(nm_access_point_get_ssid(point));
        }
        snapshot.wifi_device = true;
        const char* device_path = nm_object_get_path(NM_OBJECT(device));
        const GPtrArray* points = nm_device_wifi_get_access_points(NM_DEVICE_WIFI(device));
        for (guint at = 0; points != nullptr && at < points->len; ++at) {
          auto* ap = NM_ACCESS_POINT(g_ptr_array_index(points, at));
          WifiNetwork network;
          network.ssid_bytes = ssid_bytes(nm_access_point_get_ssid(ap));
          network.ssid = ssid_display(network.ssid_bytes);
          const char* ap_path = nm_object_get_path(NM_OBJECT(ap));
          network.ap_path = ap_path != nullptr ? ap_path : "";
          network.device_path = device_path != nullptr ? device_path : "";
          network.iface = link.iface;
          network.strength = nm_access_point_get_strength(ap);
          network.frequency = static_cast<int>(nm_access_point_get_frequency(ap));
          network.security = wifi_security_from_flags(nm_access_point_get_flags(ap),
                                                      nm_access_point_get_wpa_flags(ap),
                                                      nm_access_point_get_rsn_flags(ap));
          network.active = point != nullptr && ap == point;
          raw_wifi.push_back(std::move(network));
        }
      }
      if (link.detail.empty()) {
        NMActiveConnection* active = nm_device_get_active_connection(device);
        if (active != nullptr && nm_active_connection_get_id(active) != nullptr) {
          link.detail = nm_active_connection_get_id(active);
        }
      }
      snapshot.links.push_back(std::move(link));
    }
  }
  std::vector<std::string> active_uuids;
  if (const GPtrArray* actives = nm_client_get_active_connections(client)) {
    for (guint index = 0; index < actives->len; ++index) {
      auto* active = NM_ACTIVE_CONNECTION(g_ptr_array_index(actives, index));
      if (const char* uuid = nm_active_connection_get_uuid(active)) {
        active_uuids.emplace_back(uuid);
      }
    }
  }
  const GPtrArray* connections = nm_client_get_connections(client);
  if (connections != nullptr) {
    for (guint index = 0; index < connections->len; ++index) {
      auto* remote = NM_REMOTE_CONNECTION(g_ptr_array_index(connections, index));
      NMSettingConnection* setting = nm_connection_get_setting_connection(NM_CONNECTION(remote));
      if (setting == nullptr) {
        continue;
      }
      NetConnection info;
      const char* uuid = nm_setting_connection_get_uuid(setting);
      const char* name = nm_setting_connection_get_id(setting);
      const char* type = nm_setting_connection_get_connection_type(setting);
      info.uuid = uuid != nullptr ? uuid : "";
      info.name = name != nullptr ? name : info.uuid;
      info.type = type != nullptr ? type : "";
      info.autoconnect = nm_setting_connection_get_autoconnect(setting) != FALSE;
      info.wifi = info.type == NM_SETTING_WIRELESS_SETTING_NAME;
      info.vpn = info.type == NM_SETTING_VPN_SETTING_NAME || info.type == NM_SETTING_WIREGUARD_SETTING_NAME;
      read_connection_details(NM_CONNECTION(remote), info);
      info.active = std::find(active_uuids.begin(), active_uuids.end(), info.uuid) != active_uuids.end();
      const char* interface_name = nm_connection_get_interface_name(NM_CONNECTION(remote));
      if (!info.uuid.empty() && connection_listed(info.type, interface_name != nullptr ? interface_name : "")) {
        snapshot.connections.push_back(std::move(info));
      }
    }
  }
  for (auto& network : raw_wifi) {
    network.saved_uuid = saved_wifi_uuid(snapshot.connections, network.ssid, network.security);
    for (const auto& connection : snapshot.connections) {
      if (connection.wifi && connection.active && connection.ssid == network.ssid &&
          wifi_class_for_key_mgmt(connection.key_mgmt) == wifi_class(network.security)) {
        network.active = true;
      }
    }
  }
  snapshot.wifi = merge_wifi_networks(raw_wifi);
  g_object_unref(client);
  return snapshot;
}

std::string NmClient::save(const NetConnection& edited, const std::string& password,
                           bool set_password) {
  if (edited.uuid.rfind("sample-", 0) == 0) {
    return {};
  }
  std::string error;
  NMClient* client = open_client(&error);
  if (client == nullptr) {
    return error;
  }
  NMRemoteConnection* remote = connection_by_uuid(client, edited.uuid);
  if (remote == nullptr) {
    g_object_unref(client);
    return "That connection is no longer saved.";
  }
  NMSettingConnection* setting = nm_connection_get_setting_connection(NM_CONNECTION(remote));
  if (setting == nullptr) {
    g_object_unref(client);
    return "That connection cannot be edited.";
  }
  g_object_set(setting, NM_SETTING_CONNECTION_ID, edited.name.c_str(), NM_SETTING_CONNECTION_AUTOCONNECT,
               edited.autoconnect ? TRUE : FALSE, nullptr);
  NMSettingIPConfig* ip4 = nm_connection_get_setting_ip4_config(NM_CONNECTION(remote));
  if (ip4 == nullptr) {
    ip4 = NM_SETTING_IP_CONFIG(nm_setting_ip4_config_new());
    nm_connection_add_setting(NM_CONNECTION(remote), NM_SETTING(ip4));
  }
  const bool manual = edited.ipv4_method == "manual";
  const char* method = manual ? NM_SETTING_IP4_CONFIG_METHOD_MANUAL
                              : (edited.ipv4_method == "auto" ? NM_SETTING_IP4_CONFIG_METHOD_AUTO
                                                             : edited.ipv4_method.c_str());
  g_object_set(ip4, NM_SETTING_IP_CONFIG_METHOD, method, nullptr);
  nm_setting_ip_config_clear_addresses(ip4);
  nm_setting_ip_config_clear_dns(ip4);
  if (manual) {
    g_object_set(ip4, NM_SETTING_IP_CONFIG_GATEWAY,
                 edited.gateway.empty() ? nullptr : edited.gateway.c_str(), nullptr);
    for (const auto& address : edited.addresses) {
      GError* gerror = nullptr;
      NMIPAddress* row =
          nm_ip_address_new(AF_INET, address.address.c_str(), static_cast<guint>(address.prefix), &gerror);
      if (row == nullptr) {
        error = take_error(gerror, "That address was not accepted.");
        g_object_unref(client);
        return error;
      }
      nm_setting_ip_config_add_address(ip4, row);
      nm_ip_address_unref(row);
    }
    for (const auto& dns : edited.dns) {
      nm_setting_ip_config_add_dns(ip4, dns.c_str());
    }
  } else {
    g_object_set(ip4, NM_SETTING_IP_CONFIG_GATEWAY, nullptr, nullptr);
  }
  {
    NMSettingIPConfig* ip6 = nm_connection_get_setting_ip6_config(NM_CONNECTION(remote));
    if (ip6 == nullptr) {
      ip6 = NM_SETTING_IP_CONFIG(nm_setting_ip6_config_new());
      nm_connection_add_setting(NM_CONNECTION(remote), NM_SETTING(ip6));
    }
    const std::string six = edited.ipv6_method.empty() ? "auto" : edited.ipv6_method;
    g_object_set(ip6, NM_SETTING_IP_CONFIG_METHOD, six.c_str(), nullptr);
    nm_setting_ip_config_clear_addresses(ip6);
    nm_setting_ip_config_clear_dns(ip6);
    g_object_set(ip6, NM_SETTING_IP_CONFIG_GATEWAY, nullptr, nullptr);
    if (six == "manual") {
      for (const auto& address : edited.addresses6) {
        GError* gerror = nullptr;
        NMIPAddress* row =
            nm_ip_address_new(AF_INET6, address.address.c_str(), static_cast<guint>(address.prefix), &gerror);
        if (row == nullptr) {
          error = take_error(gerror, "That IPv6 address was not accepted.");
          g_object_unref(client);
          return error;
        }
        nm_setting_ip_config_add_address(ip6, row);
        nm_ip_address_unref(row);
      }
      if (!edited.gateway6.empty()) {
        g_object_set(ip6, NM_SETTING_IP_CONFIG_GATEWAY, edited.gateway6.c_str(), nullptr);
      }
      for (const auto& dns : edited.dns6) {
        nm_setting_ip_config_add_dns(ip6, dns.c_str());
      }
    } else {
      for (const auto& dns : edited.dns6) {
        nm_setting_ip_config_add_dns(ip6, dns.c_str());
      }
    }
  }
  if (set_password && edited.wifi) {
    // The password goes where this kind of network keeps it (CODE-REVIEW
    // #7): WPA personal in psk, WEP in wep-key0, enterprise in 802.1X.
    // An open network is never converted.
    NMSettingWirelessSecurity* security =
        nm_connection_get_setting_wireless_security(NM_CONNECTION(remote));
    const char* key_mgmt = security != nullptr ? nm_setting_wireless_security_get_key_mgmt(security) : nullptr;
    const WifiClass kind = wifi_class_for_key_mgmt(key_mgmt != nullptr ? key_mgmt : "");
    if (security == nullptr || kind == WifiClass::Open) {
      g_object_unref(client);
      return "This network is open and has no password. To use a password, forget it and join the secured "
             "network.";
    }
    if (kind == WifiClass::Wep) {
      g_object_set(security, NM_SETTING_WIRELESS_SECURITY_WEP_KEY0, password.c_str(), nullptr);
    } else if (kind == WifiClass::Enterprise) {
      NMSetting8021x* eap = nm_connection_get_setting_802_1x(NM_CONNECTION(remote));
      if (eap == nullptr) {
        g_object_unref(client);
        return "This network's sign-in settings are missing. Forget it and join it again.";
      }
      g_object_set(eap, NM_SETTING_802_1X_PASSWORD, password.c_str(), nullptr);
    } else {
      g_object_set(security, NM_SETTING_WIRELESS_SECURITY_PSK, password.c_str(), nullptr);
    }
  }
  GError* gerror = nullptr;
  if (!nm_remote_connection_commit_changes(remote, TRUE, nullptr, &gerror)) {
    error = take_error(gerror, "NetworkManager did not save that connection.");
  }
  g_object_unref(client);
  return error;
}

std::string NmClient::forget(const std::string& uuid) {
  if (uuid.rfind("sample-", 0) == 0) {
    return {};
  }
  std::string error;
  NMClient* client = open_client(&error);
  if (client == nullptr) {
    return error;
  }
  NMRemoteConnection* remote = connection_by_uuid(client, uuid);
  if (remote == nullptr) {
    g_object_unref(client);
    return {};
  }
  GError* gerror = nullptr;
  if (!nm_remote_connection_delete(remote, nullptr, &gerror)) {
    error = take_error(gerror, "NetworkManager did not forget that connection.");
  }
  g_object_unref(client);
  return error;
}

std::string NmClient::wifi_password(const std::string& uuid, std::string& password) const {
  password.clear();
  if (uuid.rfind("sample-", 0) == 0) {
    password = "sample-secret";
    return {};
  }
  std::string error;
  NMClient* client = open_client(&error);
  if (client == nullptr) {
    return error;
  }
  NMRemoteConnection* remote = connection_by_uuid(client, uuid);
  if (remote == nullptr) {
    g_object_unref(client);
    return "That connection is no longer saved.";
  }
  GError* gerror = nullptr;
  GVariant* secrets = nm_remote_connection_get_secrets(
      remote, NM_SETTING_WIRELESS_SECURITY_SETTING_NAME, nullptr, &gerror);
  if (secrets != nullptr) {
    nm_connection_update_secrets(NM_CONNECTION(remote), NM_SETTING_WIRELESS_SECURITY_SETTING_NAME, secrets,
                                 nullptr);
    g_variant_unref(secrets);
  } else if (gerror != nullptr) {
    error = take_error(gerror, "The Wi-Fi password is not available.");
    g_object_unref(client);
    return error;
  }
  NMSettingWirelessSecurity* security =
      nm_connection_get_setting_wireless_security(NM_CONNECTION(remote));
  if (security != nullptr && nm_setting_wireless_security_get_psk(security) != nullptr) {
    password = nm_setting_wireless_security_get_psk(security);
  }
  g_object_unref(client);
  return {};
}

void NmClient::import_vpn_async(const VpnFile& file, const std::string& name, Done done) {
  if (file.kind == VpnKind::Unknown) {
    post_result(std::move(done), error_result(file.error.empty() ? "That file is not an OpenVPN or WireGuard profile."
                                                                 : file.error));
    return;
  }
  std::string error;
  NMClient* client = open_client(&error);
  if (client == nullptr) {
    post_result(std::move(done), error_result(error));
    return;
  }
  const NetPlugins plugins = detect_plugins();
  NMConnection* connection = nm_simple_connection_new();
  NMSettingConnection* setting = NM_SETTING_CONNECTION(nm_setting_connection_new());
  char* uuid = nm_utils_uuid_generate();
  const std::string id = name.empty() ? "VPN" : name;
  nm_connection_add_setting(connection, NM_SETTING(setting));
  if (file.kind == VpnKind::OpenVpn) {
    if (!plugins.openvpn) {
      g_free(uuid);
      g_object_unref(connection);
      g_object_unref(client);
      post_result(std::move(done), error_result("The NetworkManager OpenVPN plugin is not installed."));
      return;
    }
    g_object_set(setting, NM_SETTING_CONNECTION_ID, id.c_str(), NM_SETTING_CONNECTION_UUID, uuid,
                 NM_SETTING_CONNECTION_TYPE, NM_SETTING_VPN_SETTING_NAME, NM_SETTING_CONNECTION_AUTOCONNECT,
                 FALSE, nullptr);
    NMSettingVpn* vpn = NM_SETTING_VPN(nm_setting_vpn_new());
    g_object_set(vpn, NM_SETTING_VPN_SERVICE_TYPE, "org.freedesktop.NetworkManager.openvpn", nullptr);
    std::string ca = file.openvpn.ca;
    std::string cert = file.openvpn.cert;
    std::string key = file.openvpn.key;
    std::string pem_error;
    if ((!file.openvpn.ca_pem.empty() && !write_pem(uuid, "ca", file.openvpn.ca_pem, &ca, &pem_error)) ||
        (!file.openvpn.cert_pem.empty() && !write_pem(uuid, "cert", file.openvpn.cert_pem, &cert, &pem_error)) ||
        (!file.openvpn.key_pem.empty() && !write_pem(uuid, "key", file.openvpn.key_pem, &key, &pem_error))) {
      g_free(uuid);
      g_object_unref(vpn);
      g_object_unref(connection);
      g_object_unref(client);
      post_result(std::move(done), error_result(pem_error));
      return;
    }
    const char* vpn_type = "tls";
    if (file.openvpn.user_pass && !cert.empty()) {
      vpn_type = "password-tls";
    } else if (file.openvpn.user_pass) {
      vpn_type = "password";
    }
    nm_setting_vpn_add_data_item(vpn, "connection-type", vpn_type);
    nm_setting_vpn_add_data_item(vpn, "remote", file.openvpn.remote.c_str());
    nm_setting_vpn_add_data_item(vpn, "port", std::to_string(file.openvpn.port).c_str());
    if (!file.openvpn.dev.empty()) {
      nm_setting_vpn_add_data_item(vpn, "dev", file.openvpn.dev.c_str());
    }
    if (file.openvpn.proto.rfind("tcp", 0) == 0) {
      nm_setting_vpn_add_data_item(vpn, "proto-tcp", "yes");
    }
    if (!ca.empty()) {
      nm_setting_vpn_add_data_item(vpn, "ca", ca.c_str());
    }
    if (!cert.empty()) {
      nm_setting_vpn_add_data_item(vpn, "cert", cert.c_str());
    }
    if (!key.empty()) {
      nm_setting_vpn_add_data_item(vpn, "key", key.c_str());
    }
    nm_connection_add_setting(connection, NM_SETTING(vpn));
    NMSetting* ip4 = nm_setting_ip4_config_new();
    g_object_set(ip4, NM_SETTING_IP_CONFIG_METHOD, NM_SETTING_IP4_CONFIG_METHOD_AUTO, nullptr);
    if (!file.openvpn.dns.empty()) {
      for (const auto& dns : file.openvpn.dns) {
        if (!ipv6_text(dns)) {
          nm_setting_ip_config_add_dns(NM_SETTING_IP_CONFIG(ip4), dns.c_str());
        }
      }
    }
    nm_connection_add_setting(connection, ip4);
  } else {
    if (!plugins.wireguard) {
      g_free(uuid);
      g_object_unref(connection);
      g_object_unref(client);
      post_result(std::move(done), error_result("NetworkManager's WireGuard support is not installed."));
      return;
    }
    g_object_set(setting, NM_SETTING_CONNECTION_ID, id.c_str(), NM_SETTING_CONNECTION_UUID, uuid,
                 NM_SETTING_CONNECTION_TYPE, NM_SETTING_WIREGUARD_SETTING_NAME,
                 NM_SETTING_CONNECTION_AUTOCONNECT, FALSE, nullptr);
    NMSettingWireGuard* wireguard = NM_SETTING_WIREGUARD(nm_setting_wireguard_new());
    g_object_set(wireguard, NM_SETTING_WIREGUARD_PRIVATE_KEY, file.wireguard.private_key.c_str(), nullptr);
    if (file.wireguard.listen_port > 0 && file.wireguard.listen_port <= 65535) {
      g_object_set(wireguard, NM_SETTING_WIREGUARD_LISTEN_PORT,
                   static_cast<guint>(file.wireguard.listen_port), nullptr);
    }
    NMSetting* ip4 = nm_setting_ip4_config_new();
    NMSetting* ip6 = nm_setting_ip6_config_new();
    bool have4 = false;
    bool have6 = false;
    g_object_set(ip4, NM_SETTING_IP_CONFIG_METHOD, NM_SETTING_IP4_CONFIG_METHOD_MANUAL, nullptr);
    g_object_set(ip6, NM_SETTING_IP_CONFIG_METHOD, NM_SETTING_IP6_CONFIG_METHOD_MANUAL, nullptr);
    for (const auto& address : file.wireguard.addresses) {
      const auto slash = address.find('/');
      const std::string host = slash == std::string::npos ? address : address.substr(0, slash);
      int prefix = ipv6_text(host) ? 128 : 32;
      if (slash != std::string::npos) {
        try {
          prefix = std::stoi(address.substr(slash + 1));
        } catch (const std::exception&) {
        }
      }
      GError* gerror = nullptr;
      NMIPAddress* row = nm_ip_address_new(ipv6_text(host) ? AF_INET6 : AF_INET, host.c_str(),
                                           static_cast<guint>(prefix), &gerror);
      if (row == nullptr) {
        if (gerror != nullptr) {
          g_error_free(gerror);
        }
        continue;
      }
      if (ipv6_text(host)) {
        nm_setting_ip_config_add_address(NM_SETTING_IP_CONFIG(ip6), row);
        have6 = true;
      } else {
        nm_setting_ip_config_add_address(NM_SETTING_IP_CONFIG(ip4), row);
        have4 = true;
      }
      nm_ip_address_unref(row);
    }
    for (const auto& dns : file.wireguard.dns) {
      if (ipv6_text(dns)) {
        nm_setting_ip_config_add_dns(NM_SETTING_IP_CONFIG(ip6), dns.c_str());
      } else {
        nm_setting_ip_config_add_dns(NM_SETTING_IP_CONFIG(ip4), dns.c_str());
      }
    }
    if (!have4) {
      g_object_set(ip4, NM_SETTING_IP_CONFIG_METHOD, NM_SETTING_IP4_CONFIG_METHOD_DISABLED, nullptr);
    }
    if (!have6) {
      g_object_set(ip6, NM_SETTING_IP_CONFIG_METHOD, NM_SETTING_IP6_CONFIG_METHOD_DISABLED, nullptr);
    }
    for (const auto& peer : file.wireguard.peers) {
      NMWireGuardPeer* row = nm_wireguard_peer_new();
      nm_wireguard_peer_set_public_key(row, peer.public_key.c_str(), TRUE);
      if (!peer.preshared_key.empty()) {
        nm_wireguard_peer_set_preshared_key(row, peer.preshared_key.c_str(), TRUE);
      }
      if (!peer.endpoint.empty()) {
        nm_wireguard_peer_set_endpoint(row, peer.endpoint.c_str(), TRUE);
      }
      for (const auto& allowed : peer.allowed_ips) {
        nm_wireguard_peer_append_allowed_ip(row, allowed.c_str(), TRUE);
      }
      if (peer.keepalive > 0 && peer.keepalive <= 65535) {
        nm_wireguard_peer_set_persistent_keepalive(row, static_cast<guint16>(peer.keepalive));
      }
      nm_setting_wireguard_append_peer(wireguard, row);
      nm_wireguard_peer_unref(row);
    }
    nm_connection_add_setting(connection, NM_SETTING(wireguard));
    nm_connection_add_setting(connection, ip4);
    nm_connection_add_setting(connection, ip6);
  }
  g_free(uuid);
  add_connection_async(client, connection, std::move(done));
  g_object_unref(connection);
  g_object_unref(client);
}

std::string NmClient::import_vpn(const VpnFile& file, const std::string& name) {
  return run_blocking([&](Done done) { import_vpn_async(file, name, std::move(done)); });
}


std::string NmClient::request_scan() {
  if (settings_sample()) {
    return {};
  }
  std::string error;
  NMClient* client = open_client(&error);
  if (client == nullptr) {
    return error;
  }
  GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
  bool any = false;
  const GPtrArray* devices = nm_client_get_devices(client);
  for (guint index = 0; bus != nullptr && devices != nullptr && index < devices->len; ++index) {
    auto* device = NM_DEVICE(g_ptr_array_index(devices, index));
    if (!NM_IS_DEVICE_WIFI(device)) {
      continue;
    }
    any = true;
    GError* gerror = nullptr;
    GVariant* reply = g_dbus_connection_call_sync(
        bus, "org.freedesktop.NetworkManager", nm_object_get_path(NM_OBJECT(device)),
        "org.freedesktop.NetworkManager.Device.Wireless", "RequestScan", g_variant_new("(a{sv})", nullptr),
        nullptr, G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, &gerror);
    if (reply != nullptr) {
      g_variant_unref(reply);
    } else {
      // NetworkManager refuses a scan while one is running; that is not a failure.
      const std::string text = take_error(gerror, "");
      if (text.find("scanning") == std::string::npos && text.find("not allowed") == std::string::npos &&
          text.find("ScanNotAllowed") == std::string::npos) {
        error = text.empty() ? "NetworkManager did not start a scan." : text;
      }
    }
  }
  if (bus != nullptr) {
    g_object_unref(bus);
  }
  g_object_unref(client);
  if (!any && error.empty()) {
    error = "There is no Wi-Fi adapter.";
  }
  return error;
}

void NmClient::activate_async(const std::string& uuid, const std::string& device_path,
                              const std::string& ap_path, Done done) {
  if (uuid.rfind("sample-", 0) == 0) {
    post_result(std::move(done), {});
    return;
  }
  std::string error;
  NMClient* client = open_client(&error);
  if (client == nullptr) {
    post_result(std::move(done), error_result(error));
    return;
  }
  NMRemoteConnection* remote = connection_by_uuid(client, uuid);
  if (remote == nullptr) {
    g_object_unref(client);
    post_result(std::move(done), error_result("That connection is no longer saved."));
    return;
  }
  NMDevice* device = device_by_path(client, device_path);
  if (device == nullptr && !device_path.empty()) {
    g_object_unref(client);
    post_result(std::move(done), error_result("That network adapter is gone."));
    return;
  }
  if (device == nullptr) {
    NMSettingConnection* setting = nm_connection_get_setting_connection(NM_CONNECTION(remote));
    const char* type = setting != nullptr ? nm_setting_connection_get_connection_type(setting) : nullptr;
    if (type != nullptr && std::strcmp(type, NM_SETTING_WIRELESS_SETTING_NAME) == 0) {
      device = first_device(client, NM_DEVICE_TYPE_WIFI);
    } else if (type != nullptr && std::strcmp(type, NM_SETTING_WIRED_SETTING_NAME) == 0) {
      device = first_device(client, NM_DEVICE_TYPE_ETHERNET);
    }
  }
  OpRef op = start_op(client, OpKind::Activate, "NetworkManager did not start that connection.", std::move(done));
  nm_client_activate_connection_async(client, NM_CONNECTION(remote), device,
                                      ap_path.empty() ? nullptr : ap_path.c_str(), op->cancel, op_reply,
                                      reply_box(op));
  g_object_unref(client);
}

std::string NmClient::activate(const std::string& uuid, const std::string& device_path,
                               const std::string& ap_path) {
  return run_blocking([&](Done done) { activate_async(uuid, device_path, ap_path, std::move(done)); });
}

void NmClient::disconnect_async(const std::string& uuid, Done done) {
  if (uuid.rfind("sample-", 0) == 0) {
    post_result(std::move(done), {});
    return;
  }
  std::string error;
  NMClient* client = open_client(&error);
  if (client == nullptr) {
    post_result(std::move(done), error_result(error));
    return;
  }
  const GPtrArray* actives = nm_client_get_active_connections(client);
  std::vector<NMActiveConnection*> matches;
  for (guint index = 0; actives != nullptr && index < actives->len; ++index) {
    auto* active = NM_ACTIVE_CONNECTION(g_ptr_array_index(actives, index));
    const char* own = nm_active_connection_get_uuid(active);
    if (own != nullptr && uuid == own) {
      matches.push_back(active);
    }
  }
  if (matches.empty()) {
    g_object_unref(client);
    post_result(std::move(done), {});
    return;
  }
  // Every instance goes down; done runs once, with the first problem.
  struct Join {
    std::size_t left = 0;
    NmResult first;
    bool have = false;
    Done done;
  };
  auto join = std::make_shared<Join>();
  join->left = matches.size();
  join->done = std::move(done);
  for (NMActiveConnection* active : matches) {
    OpRef op = start_op(client, OpKind::Deactivate, "NetworkManager did not disconnect.",
                        [join](const NmResult& result) {
                          if (!join->have && (!result.error.empty() || result.timed_out)) {
                            join->first = result;
                            join->have = true;
                          }
                          if (--join->left == 0 && join->done) {
                            Done finish = std::move(join->done);
                            finish(join->first);
                          }
                        });
    nm_client_deactivate_connection_async(client, active, op->cancel, op_reply, reply_box(op));
  }
  g_object_unref(client);
}

std::string NmClient::disconnect(const std::string& uuid) {
  return run_blocking([&](Done done) { disconnect_async(uuid, std::move(done)); });
}

void NmClient::add_async(const ConnectionDraft& draft, Done done, std::string* uuid) {
  std::string error;
  NMConnection* connection = build_connection(draft, &error);
  if (connection == nullptr) {
    post_result(std::move(done), error_result(error));
    return;
  }
  if (uuid != nullptr) {
    *uuid = nm_connection_get_uuid(connection);
  }
  if (settings_sample()) {
    g_object_unref(connection);
    post_result(std::move(done), {});
    return;
  }
  NMClient* client = open_client(&error);
  if (client == nullptr) {
    g_object_unref(connection);
    post_result(std::move(done), error_result(error));
    return;
  }
  add_connection_async(client, connection, std::move(done));
  g_object_unref(connection);
  g_object_unref(client);
}

std::string NmClient::add(const ConnectionDraft& draft, std::string* uuid) {
  return run_blocking([&](Done done) { add_async(draft, std::move(done), uuid); });
}

void NmClient::connect_wifi_async(const WifiNetwork& network, const ConnectionDraft& draft, Done done) {
  if (settings_sample()) {
    post_result(std::move(done), error_result(connection_draft_error(draft)));
    return;
  }
  if (draft.hidden || network.ap_path.empty()) {
    // Saved first, then brought up on the adapter.
    auto uuid = std::make_shared<std::string>();
    const std::string device_path = network.device_path;
    std::string* uuid_out = uuid.get();
    add_async(draft,
              [this, uuid, device_path, done = std::move(done)](const NmResult& result) mutable {
                if (!result.error.empty() || result.timed_out) {
                  done(result);
                  return;
                }
                activate_async(*uuid, device_path, {}, std::move(done));
              },
              uuid_out);
    return;
  }
  std::string error;
  NMConnection* connection = build_connection(draft, &error);
  if (connection == nullptr) {
    post_result(std::move(done), error_result(error));
    return;
  }
  NMClient* client = open_client(&error);
  if (client == nullptr) {
    g_object_unref(connection);
    post_result(std::move(done), error_result(error));
    return;
  }
  NMDevice* device = device_by_path(client, network.device_path);
  if (device == nullptr) {
    device = first_device(client, NM_DEVICE_TYPE_WIFI);
  }
  if (device == nullptr) {
    g_object_unref(connection);
    g_object_unref(client);
    post_result(std::move(done), error_result("There is no Wi-Fi adapter."));
    return;
  }
  OpRef op = start_op(client, OpKind::AddAndActivate, "NetworkManager did not join that network.", std::move(done));
  nm_client_add_and_activate_connection_async(client, connection, device, network.ap_path.c_str(), op->cancel,
                                              op_reply, reply_box(op));
  g_object_unref(connection);
  g_object_unref(client);
}

std::string NmClient::connect_wifi(const WifiNetwork& network, const ConnectionDraft& draft) {
  return run_blocking([&](Done done) { connect_wifi_async(network, draft, std::move(done)); });
}

bool NmClient::shared_is_ready() { return shared_ready() != nullptr; }

void NmClient::prepare_shared(std::function<void()> ready) {
  if (shared_ready() != nullptr) {
    if (ready) {
      ready();
    }
    return;
  }
  if (ready) {
    shared_waiters().push_back(std::move(ready));
  }
  if (g_shared_starting) {
    return;
  }
  g_shared_starting = true;
  nm_client_new_async(
      nullptr,
      [](GObject*, GAsyncResult* result, gpointer) {
        GError* error = nullptr;
        NMClient* client = nm_client_new_finish(result, &error);
        g_clear_error(&error);
        g_shared_starting = false;
        if (client != nullptr) {
          if (g_shared_client != nullptr) {
            g_object_unref(g_shared_client);
          }
          g_shared_client = client;
        }
        auto waiters = std::move(shared_waiters());
        shared_waiters().clear();
        for (auto& waiter : waiters) {
          waiter();
        }
      },
      nullptr);
}

void NmClient::set_reply_timeout_ms(int ms) { g_reply_timeout_ms = ms > 0 ? ms : 25000; }

}  // namespace lcos
