// SPDX-License-Identifier: GPL-3.0-or-later
// Service tests. tests/run-services.sh starts python-dbusmock's NetworkManager
// and BlueZ templates on a private bus and a private cupsd with a mock IPP
// Everywhere printer, then runs this. Nothing here talks to real services.

#include "backends/cups_client.hpp"

#include <cups/cups.h>
#include <cups/ppd.h>
#include <unistd.h>
#include "backends/nm_client.hpp"
#include "logic/network_model.hpp"
#include "logic/printers.hpp"

#include <gio/gio.h>

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string>

int run_bluetooth_service_tests();

namespace {

int failures = 0;

void expect(bool condition, const char* file, int line, const char* text) {
  if (!condition) {
    std::cerr << file << ":" << line << "  " << text << "\n";
    ++failures;
  }
}

#define EXPECT(cond) expect((cond), __FILE__, __LINE__, #cond)

GVariant* mock_call(GBusType bus_type, const char* name, const char* path, const char* iface,
                    const char* method, GVariant* args) {
  GError* error = nullptr;
  GDBusConnection* bus = g_bus_get_sync(bus_type, nullptr, &error);
  if (bus == nullptr) {
    std::cerr << "bus: " << (error != nullptr ? error->message : "?") << "\n";
    g_clear_error(&error);
    return nullptr;
  }
  GVariant* reply = g_dbus_connection_call_sync(bus, name, path, iface, method, args, nullptr,
                                                G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, &error);
  if (reply == nullptr) {
    std::cerr << method << ": " << (error != nullptr ? error->message : "?") << "\n";
    g_clear_error(&error);
  }
  g_object_unref(bus);
  return reply;
}

std::string nm_mock(const char* method, GVariant* args) {
  GVariant* reply = mock_call(G_BUS_TYPE_SYSTEM, "org.freedesktop.NetworkManager", "/org/freedesktop",
                              "org.freedesktop.DBus.Mock", method, args);
  std::string out;
  if (reply != nullptr) {
    if (g_variant_n_children(reply) > 0) {
      GVariant* child = g_variant_get_child_value(reply, 0);
      if (g_variant_is_of_type(child, G_VARIANT_TYPE_STRING)) {
        out = g_variant_get_string(child, nullptr);
      }
      g_variant_unref(child);
    } else {
      out = "ok";
    }
    g_variant_unref(reply);
  }
  return out;
}

const lcos::WifiNetwork* find_wifi(const lcos::NetSnapshot& snapshot, const std::string& ssid) {
  for (const auto& network : snapshot.wifi) {
    if (network.ssid == ssid) {
      return &network;
    }
  }
  return nullptr;
}

const lcos::NetConnection* find_connection(const lcos::NetSnapshot& snapshot, const std::string& name) {
  for (const auto& connection : snapshot.connections) {
    if (connection.name == name) {
      return &connection;
    }
  }
  return nullptr;
}

void test_network_manager() {
  lcos::NmClient client;
  const std::string wifi = nm_mock("AddWiFiDevice", g_variant_new("(ssi)", "mock_wlan0", "wlan0", 30));
  EXPECT(!wifi.empty());
  nm_mock("AddEthernetDevice", g_variant_new("(ssi)", "mock_eth0", "eth0", 30));
  // NM80211ApSecurityFlags: pair CCMP 0x8, group CCMP 0x80, PSK 0x100, 802.1X 0x200.
  nm_mock("AddAccessPoint", g_variant_new("(ssssuuuyu)", wifi.c_str(), "ap_home", "LCOS-Home",
                                          "00:11:22:33:44:01", 2u, 5180u, 54000u, static_cast<guchar>(82),
                                          0x188u));
  nm_mock("AddAccessPoint", g_variant_new("(ssssuuuyu)", wifi.c_str(), "ap_cafe", "Cafe Open",
                                          "00:11:22:33:44:02", 2u, 2437u, 54000u, static_cast<guchar>(64), 0u));
  nm_mock("AddAccessPoint", g_variant_new("(ssssuuuyu)", wifi.c_str(), "ap_campus", "Campus-Secure",
                                          "00:11:22:33:44:03", 2u, 5745u, 54000u, static_cast<guchar>(40),
                                          0x288u));
  nm_mock("AddAccessPoint", g_variant_new("(ssssuuuyu)", wifi.c_str(), "ap_home2", "LCOS-Home",
                                          "00:11:22:33:44:04", 2u, 2412u, 54000u, static_cast<guchar>(30),
                                          0x188u));

  lcos::NetSnapshot snapshot = client.snapshot(false);
  EXPECT(snapshot.available);
  EXPECT(snapshot.wifi_device);
  EXPECT(snapshot.wifi.size() == 3);  // two LCOS-Home access points merge into one row
  if (snapshot.wifi.size() == 3) {
    EXPECT(snapshot.wifi[0].ssid == "LCOS-Home");
    EXPECT(snapshot.wifi[0].strength == 82);
    EXPECT(snapshot.wifi[1].ssid == "Cafe Open");
    EXPECT(snapshot.wifi[2].ssid == "Campus-Secure");
  }
  const lcos::WifiNetwork* home = find_wifi(snapshot, "LCOS-Home");
  const lcos::WifiNetwork* cafe = find_wifi(snapshot, "Cafe Open");
  const lcos::WifiNetwork* campus = find_wifi(snapshot, "Campus-Secure");
  EXPECT(home != nullptr && home->security == lcos::WifiSecurity::WpaPsk);
  EXPECT(cafe != nullptr && cafe->security == lcos::WifiSecurity::Open);
  EXPECT(campus != nullptr && campus->security == lcos::WifiSecurity::Enterprise);
  EXPECT(home != nullptr && home->saved_uuid.empty() && !home->active);
  EXPECT(client.request_scan().empty());

  // Join a WPA2 network from the list: add-and-activate on its access point.
  if (home != nullptr) {
    lcos::ConnectionDraft draft;
    draft.ssid = home->ssid;
    draft.security = home->security;
    draft.secret = "correct horse battery";
    const lcos::WifiNetwork copy = *home;
    const std::string joined = client.connect_wifi(copy, draft);
    if (!joined.empty()) {
      std::cerr << "connect_wifi: " << joined << "\n";
    }
    EXPECT(joined.empty());
    snapshot = client.snapshot(false);
    home = find_wifi(snapshot, "LCOS-Home");
    EXPECT(home != nullptr && home->active);
    EXPECT(home != nullptr && !home->saved_uuid.empty());
    if (home != nullptr && !home->saved_uuid.empty()) {
      const std::string uuid = home->saved_uuid;
      EXPECT(client.disconnect(uuid).empty());
      snapshot = client.snapshot(false);
      home = find_wifi(snapshot, "LCOS-Home");
      EXPECT(home != nullptr && !home->active);
      EXPECT(client.activate(uuid, copy.device_path, copy.ap_path).empty());
      snapshot = client.snapshot(false);
      home = find_wifi(snapshot, "LCOS-Home");
      EXPECT(home != nullptr && home->active);
    }
  }

  // A wired profile with manual IPv4 and IPv6.
  lcos::ConnectionDraft wired;
  wired.kind = "ethernet";
  wired.name = "Bench wired";
  wired.iface = "eth0";
  wired.ipv4.method = "manual";
  wired.ipv4.address = "192.168.50.20/24";
  wired.ipv4.gateway = "192.168.50.1";
  wired.ipv4.dns = "192.168.50.1, 9.9.9.9";
  wired.ipv6.method = "manual";
  wired.ipv6.address = "2001:db8:50::20/64";
  wired.ipv6.gateway = "2001:db8:50::1";
  wired.ipv6.dns = "2001:db8:50::53";
  std::string wired_uuid;
  EXPECT(client.add(wired, &wired_uuid).empty());
  EXPECT(!wired_uuid.empty());
  snapshot = client.snapshot(false);
  const lcos::NetConnection* bench = find_connection(snapshot, "Bench wired");
  EXPECT(bench != nullptr);
  if (bench != nullptr) {
    EXPECT(bench->ipv4_method == "manual");
    EXPECT(bench->addresses.size() == 1 && bench->addresses[0].address == "192.168.50.20" &&
           bench->addresses[0].prefix == 24);
    EXPECT(bench->dns.size() == 2);
    EXPECT(bench->ipv6_method == "manual");
    EXPECT(bench->addresses6.size() == 1 && bench->addresses6[0].address == "2001:db8:50::20" &&
           bench->addresses6[0].prefix == 64);
    EXPECT(bench->gateway6 == "2001:db8:50::1");
    EXPECT(bench->dns6.size() == 1 && bench->dns6[0] == "2001:db8:50::53");
    // Edit IPv6 back to automatic and IPv4 to disabled through save().
    lcos::NetConnection edited = *bench;
    edited.ipv6_method = "auto";
    edited.addresses6.clear();
    edited.gateway6.clear();
    edited.dns6.clear();
    edited.ipv4_method = "disabled";
    const std::string saved = client.save(edited, {}, false);
    if (!saved.empty()) {
      std::cerr << "save: " << saved << "\n";
    }
    EXPECT(saved.empty());
    snapshot = client.snapshot(false);
    bench = find_connection(snapshot, "Bench wired");
    EXPECT(bench != nullptr && bench->ipv6_method == "auto" && bench->addresses6.empty());
    EXPECT(bench != nullptr && bench->ipv4_method == "disabled");
  }

  // A hidden WPA3 network: saved with hidden=true, then activated.
  lcos::ConnectionDraft hidden;
  hidden.ssid = "Back Office";
  hidden.hidden = true;
  hidden.security = lcos::WifiSecurity::Wpa3Sae;
  hidden.secret = "back-office-key";
  lcos::WifiNetwork none;
  none.ssid = hidden.ssid;
  EXPECT(client.connect_wifi(none, hidden).empty());
  snapshot = client.snapshot(false);
  const lcos::NetConnection* back = find_connection(snapshot, "Back Office");
  EXPECT(back != nullptr && back->wifi && back->ssid == "Back Office" && back->key_mgmt == "sae");
  EXPECT(back != nullptr && back->active);

  // WPA2-Enterprise PEAP with MSCHAPv2 and no CA.
  lcos::ConnectionDraft eap;
  eap.ssid = "Campus-Secure";
  eap.security = lcos::WifiSecurity::Enterprise;
  eap.eap.method = "peap";
  eap.eap.phase2 = "mschapv2";
  eap.eap.identity = "bryan";
  eap.eap.anonymous_identity = "anonymous@example.org";
  eap.eap.password = "enterprise-secret";
  eap.eap.no_ca = true;
  EXPECT(client.add(eap).empty());
  snapshot = client.snapshot(false);
  const lcos::NetConnection* campus_saved = find_connection(snapshot, "Campus-Secure");
  EXPECT(campus_saved != nullptr && campus_saved->key_mgmt == "wpa-eap");
  campus = find_wifi(snapshot, "Campus-Secure");
  EXPECT(campus != nullptr && !campus->saved_uuid.empty());

  // A draft that fails validation never reaches NetworkManager.
  lcos::ConnectionDraft bad;
  bad.ssid = "Short";
  bad.security = lcos::WifiSecurity::WpaPsk;
  bad.secret = "short";
  EXPECT(!client.add(bad).empty());
  EXPECT(client.forget(wired_uuid).empty());
  snapshot = client.snapshot(false);
  EXPECT(find_connection(snapshot, "Bench wired") == nullptr);
}

// CODE-REVIEW #1/#34: a reply that arrives after we stopped waiting must not
// touch freed state. NetworkManager answers AddAndActivate after 3 s; we wait
// 1 s. done must run exactly once (timed out), the late reply must be
// dropped, and no GLib critical may be logged.
void test_network_manager_late_reply() {
  lcos::NmClient client;
  lcos::NetSnapshot snapshot = client.snapshot(false);
  const lcos::WifiNetwork* cafe = find_wifi(snapshot, "Cafe Open");
  EXPECT(cafe != nullptr);
  if (cafe == nullptr) {
    return;
  }
  GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
  GVariant* set = g_dbus_connection_call_sync(bus, "org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager",
                                              "org.freedesktop.DBus.Mock", "SetAddAndActivateDelay",
                                              g_variant_new("(d)", 3.0), nullptr, G_DBUS_CALL_FLAGS_NONE, 5000,
                                              nullptr, nullptr);
  EXPECT(set != nullptr);
  if (set != nullptr) {
    g_variant_unref(set);
  }
  static int criticals = 0;
  const GLogLevelFlags levels = static_cast<GLogLevelFlags>(G_LOG_LEVEL_CRITICAL | G_LOG_LEVEL_WARNING);
  const guint handler = g_log_set_handler(
      "GLib", levels, [](const gchar*, GLogLevelFlags, const gchar* message, gpointer) {
        std::cerr << "GLib: " << message << "\n";
        ++criticals;
      },
      nullptr);
  lcos::NmClient::set_reply_timeout_ms(1000);
  lcos::ConnectionDraft draft;
  draft.ssid = cafe->ssid;
  draft.security = cafe->security;
  int calls = 0;
  bool timed_out = false;
  {
    // The async form, with the caller's state gone before the reply lands.
    auto* scratch = new lcos::WifiNetwork(*cafe);
    client.connect_wifi_async(*scratch, draft, [&calls, &timed_out](const lcos::NmResult& result) {
      ++calls;
      timed_out = result.timed_out;
    });
    delete scratch;
  }
  // The blocking form: returns after the timeout with a plain sentence.
  const std::string blocking = client.connect_wifi(*cafe, draft);
  EXPECT(blocking.find("still working") != std::string::npos);
  GMainLoop* loop = g_main_loop_new(nullptr, FALSE);
  g_timeout_add_seconds(6, [](gpointer user) -> gboolean {
    g_main_loop_quit(static_cast<GMainLoop*>(user));
    return G_SOURCE_REMOVE;
  }, loop);
  g_main_loop_run(loop);
  g_main_loop_unref(loop);
  EXPECT(calls == 1);
  EXPECT(timed_out);
  EXPECT(criticals == 0);
  g_log_remove_handler("GLib", handler);
  lcos::NmClient::set_reply_timeout_ms(0);
  set = g_dbus_connection_call_sync(bus, "org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager",
                                    "org.freedesktop.DBus.Mock", "SetAddAndActivateDelay", g_variant_new("(d)", 0.0),
                                    nullptr, G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, nullptr);
  if (set != nullptr) {
    g_variant_unref(set);
  }
  g_object_unref(bus);
  // NetworkManager still finished the join after we stopped waiting.
  snapshot = client.snapshot(false);
  EXPECT(find_connection(snapshot, "Cafe Open") != nullptr);
}

// CODE-REVIEW #5: one shared NMClient, made without blocking.
void test_network_manager_shared() {
  lcos::NmClient client;
  const lcos::NetSnapshot before = client.snapshot(false);
  bool ready = false;
  lcos::NmClient::prepare_shared([&ready] { ready = true; });
  GMainLoop* loop = g_main_loop_new(nullptr, FALSE);
  for (int i = 0; i < 50 && !ready; ++i) {
    g_timeout_add(100, [](gpointer user) -> gboolean {
      g_main_loop_quit(static_cast<GMainLoop*>(user));
      return G_SOURCE_REMOVE;
    }, loop);
    g_main_loop_run(loop);
  }
  EXPECT(ready);
  EXPECT(lcos::NmClient::shared_is_ready());
  const lcos::NetSnapshot after = client.snapshot(false);
  EXPECT(after.available);
  EXPECT(after.connections.size() == before.connections.size());
  EXPECT(after.wifi.size() == before.wifi.size());
  EXPECT(find_connection(after, "Cafe Open") != nullptr);
  // A request on the shared client still answers exactly once.
  int calls = 0;
  std::string error = "unset";
  const lcos::NetConnection* cafe = find_connection(after, "Cafe Open");
  if (cafe != nullptr) {
    client.disconnect_async(cafe->uuid, [&calls, &error](const lcos::NmResult& result) {
      ++calls;
      error = result.error;
    });
    for (int i = 0; i < 50 && calls == 0; ++i) {
      g_timeout_add(100, [](gpointer user) -> gboolean {
        g_main_loop_quit(static_cast<GMainLoop*>(user));
        return G_SOURCE_REMOVE;
      }, loop);
      g_main_loop_run(loop);
    }
    EXPECT(calls == 1);
  }
  g_main_loop_unref(loop);
}

// How many values CUPS reports for one printer attribute, and the first.
int ipp_value_count(const std::string& queue, const char* name, std::string* first, bool* boolean = nullptr) {
  http_t* http = httpConnect2(cupsServer(), ippPort(), nullptr, AF_UNSPEC, HTTP_ENCRYPTION_IF_REQUESTED, 1, 2000,
                              nullptr);
  if (http == nullptr) {
    return -1;
  }
  char uri[HTTP_MAX_URI];
  httpAssembleURIf(HTTP_URI_CODING_ALL, uri, sizeof(uri), "ipp", nullptr, cupsServer(), ippPort(), "/printers/%s",
                   queue.c_str());
  ipp_t* request = ippNewRequest(IPP_OP_GET_PRINTER_ATTRIBUTES);
  ippAddString(request, IPP_TAG_OPERATION, IPP_TAG_URI, "printer-uri", nullptr, uri);
  ippAddString(request, IPP_TAG_OPERATION, IPP_TAG_KEYWORD, "requested-attributes", nullptr, name);
  ipp_t* response = cupsDoRequest(http, request, "/");
  int count = 0;
  if (response != nullptr) {
    for (ipp_attribute_t* attr = ippFirstAttribute(response); attr != nullptr; attr = ippNextAttribute(response)) {
      if (ippGetName(attr) != nullptr && std::string(ippGetName(attr)) == name) {
        count += ippGetCount(attr);
        if (first != nullptr && first->empty() && ippGetString(attr, 0, nullptr) != nullptr) {
          *first = ippGetString(attr, 0, nullptr);
        }
        if (boolean != nullptr && ippGetValueTag(attr) == IPP_TAG_BOOLEAN) {
          *boolean = ippGetBoolean(attr, 0) != 0;
        }
      }
    }
    ippDelete(response);
  }
  httpClose(http);
  return count;
}

// The queue's PPD default for one keyword ("" when there is no PPD).
std::string ppd_default(const std::string& queue, const char* keyword) {
  const char* path = cupsGetPPD(queue.c_str());
  if (path == nullptr) {
    return {};
  }
  std::string value;
  if (ppd_file_t* ppd = ppdOpenFile(path)) {
    if (ppd_option_t* option = ppdFindOption(ppd, keyword)) {
      value = option->defchoice;
    }
    ppdClose(ppd);
  }
  unlink(path);
  return value;
}

const lcos::PrinterRecord* find_printer(const lcos::PrinterSnapshot& snapshot, const std::string& name) {
  for (const auto& printer : snapshot.printers) {
    if (printer.name == name) {
      return &printer;
    }
  }
  return nullptr;
}

void test_cups() {
  lcos::CupsClient cups;
  const char* printer_uri = std::getenv("LCOS_TEST_IPP_PRINTER");
  EXPECT(printer_uri != nullptr);
  if (printer_uri == nullptr) {
    return;
  }
  std::string error;
  const auto devices = cups.devices(5, &error);
  EXPECT(error.empty());
  // The private cupsd has the ipp, socket, and lpd backends. They report
  // their schemes, which sort_printer_devices drops, so the list is the
  // network printers they found (none on the test host) and no bare schemes.
  for (const auto& device : devices) {
    EXPECT(device.uri.find(':') != std::string::npos);
  }
  const auto drivers = cups.drivers(&error);
  EXPECT(error.empty());
  std::cout << "cups: " << devices.size() << " devices, " << drivers.size() << " drivers\n";

  lcos::NewPrinter add;
  add.name = lcos::printer_queue_name("Mock Laser Writer");
  add.uri = printer_uri;
  add.driver = lcos::kDriverless;
  add.info = "Mock Laser Writer";
  add.location = "Test bench";
  add.set_default = true;
  EXPECT(add.name == "Mock_Laser_Writer");
  error = cups.add_printer(add);
  EXPECT(error.empty());
  if (!error.empty()) {
    std::cerr << "add_printer: " << error << "\n";
  }
  lcos::PrinterSnapshot snapshot = cups.snapshot({}, false);
  const lcos::PrinterRecord* mock = find_printer(snapshot, add.name);
  EXPECT(mock != nullptr);
  EXPECT(mock != nullptr && mock->is_default);
  EXPECT(mock != nullptr && mock->detail == "Mock Laser Writer");

  lcos::PrinterOptions options;
  error = cups.options(add.name, options);
  EXPECT(error.empty());
  EXPECT(options.is_default);
  EXPECT(options.media == "na_letter_8.5x11in");
  EXPECT(std::find(options.media_supported.begin(), options.media_supported.end(), "iso_a4_210x297mm") !=
         options.media_supported.end());
  EXPECT(std::find(options.sides_supported.begin(), options.sides_supported.end(), "two-sided-long-edge") !=
         options.sides_supported.end());
  EXPECT(!options.color_supported.empty());
  std::cout << "cups options before: media=" << options.media << " sides=" << options.sides
            << " color=" << options.color_mode << " quality=" << options.quality << "\n";

  options.media = "iso_a4_210x297mm";
  options.sides = "two-sided-long-edge";
  options.color_mode = "monochrome";
  options.quality = 5;
  EXPECT(cups.set_options(add.name, options).empty());
  lcos::PrinterOptions after;
  EXPECT(cups.options(add.name, after).empty());
  std::cout << "cups options after: media=" << after.media << " sides=" << after.sides
            << " color=" << after.color_mode << " quality=" << after.quality << "\n";
  EXPECT(after.media == "iso_a4_210x297mm");
  EXPECT(after.sides == "two-sided-long-edge");
  // TEST-PASS H1: one default per option, and the PPD (what the GTK print
  // dialog and LibreOffice read) carries it.
  std::string media_default;
  std::string sides_default;
  EXPECT(ipp_value_count(add.name, "media-default", &media_default) == 1);
  EXPECT(media_default == "iso_a4_210x297mm");
  EXPECT(ipp_value_count(add.name, "sides-default", &sides_default) == 1);
  std::string quality_default;
  EXPECT(ipp_value_count(add.name, "print-quality-default", &quality_default) == 1);
  EXPECT(sides_default == "two-sided-long-edge");
  const std::string ppd_size = ppd_default(add.name, "PageSize");
  const std::string ppd_duplex = ppd_default(add.name, "Duplex");
  std::cout << "cups ppd defaults: PageSize=" << ppd_size << " Duplex=" << ppd_duplex << "\n";
  EXPECT(ppd_size == "A4");
  EXPECT(ppd_duplex == "DuplexNoTumble");
  // TEST-PASS M7: a printer added without ticking Share is not shared.
  bool shared = true;
  EXPECT(ipp_value_count(add.name, "printer-is-shared", nullptr, &shared) == 1);
  EXPECT(!shared);
  EXPECT(after.color_mode == "monochrome");
  EXPECT(after.quality == 5);

  // Driverless needs an IPP address; a socket printer must pick a driver.
  lcos::NewPrinter raw;
  raw.name = "Socket_Printer";
  raw.uri = "socket://127.0.0.1:9";
  raw.driver = lcos::kDriverless;
  EXPECT(!cups.add_printer(raw).empty());
  if (!drivers.empty()) {
    raw.driver = drivers.front().name;
    error = cups.add_printer(raw);
    EXPECT(error.empty());
    if (!error.empty()) {
      std::cerr << "add socket printer: " << error << "\n";
    }
    snapshot = cups.snapshot({}, false);
    EXPECT(find_printer(snapshot, "Socket_Printer") != nullptr);
    EXPECT(cups.remove_printer("Socket_Printer").empty());
  }
  EXPECT(cups.set_default(add.name).empty());
  EXPECT(cups.remove_printer(add.name).empty());
  snapshot = cups.snapshot({}, false);
  EXPECT(find_printer(snapshot, add.name) == nullptr);
}

}  // namespace

int main() {
  int ran = 0;
  if (std::getenv("LCOS_TEST_NM_MOCK") != nullptr) {
    test_network_manager();
    test_network_manager_late_reply();
    test_network_manager_shared();
    std::cout << "networkmanager (dbusmock): " << (failures == 0 ? "ok" : "FAILED") << "\n";
    ++ran;
  }
  if (std::getenv("LCOS_TEST_CUPS") != nullptr) {
    const int before = failures;
    test_cups();
    std::cout << "cups (private cupsd + mock IPP printer): " << (failures == before ? "ok" : "FAILED") << "\n";
    ++ran;
  }
  if (std::getenv("LCOS_TEST_BLUEZ_MOCK") != nullptr) {
    const int before = failures;
    failures += run_bluetooth_service_tests();
    std::cout << "bluez (dbusmock): " << (failures == before ? "ok" : "FAILED") << "\n";
    ++ran;
  }
  if (ran == 0) {
    return 77;
  }
  if (failures != 0) {
    std::cerr << failures << " failure(s)\n";
    return 1;
  }
  return 0;
}
