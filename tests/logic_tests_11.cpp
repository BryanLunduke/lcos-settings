// SPDX-License-Identifier: GPL-3.0-or-later
// LCOS 1.1 checks for the pages that replace the XFCE Settings menu:
// page ids for the XFCE wrappers, screen saver, sound balance, Wi-Fi,
// printers, and Bluetooth.

#include "backends/nm_build.hpp"
#include "logic/bluetooth_model.hpp"
#include "logic/network_model.hpp"
#include "logic/page_ids.hpp"
#include "logic/power.hpp"
#include "logic/printers.hpp"
#include "logic/rollback_journal.hpp"
#include "logic/volume.hpp"

#include <glib.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int failures = 0;

void expect(bool condition, const char* file, int line, const char* text) {
  if (!condition) {
    std::cerr << file << ":" << line << "  " << text << "\n";
    ++failures;
  }
}

#define EXPECT(cond) expect((cond), __FILE__, __LINE__, #cond)

std::string page_of(std::vector<std::string> args) {
  args.insert(args.begin(), "lcos-settings");
  return lcos::parse_command_line(args).page;
}

void test_page_ids() {
  const auto& ids = lcos::page_ids();
  for (const char* id : {"overview", "display", "sound", "network", "bluetooth", "power",
                         "notifications", "desktop", "printers", "keyboard", "mouse",
                         "appearance"}) {
    EXPECT(std::find(ids.begin(), ids.end(), id) != ids.end());
    EXPECT(lcos::resolve_page_id(id) == id);
  }
  EXPECT(lcos::resolve_page_id("") == "overview");
  EXPECT(lcos::resolve_page_id("no-such-page") == "overview");
  EXPECT(lcos::resolve_page_id("Sound") == "sound");
  EXPECT(lcos::resolve_page_id("wifi") == "network");
  EXPECT(lcos::resolve_page_id("printer") == "printers");
  EXPECT(lcos::resolve_page_id("screensaver") == "power/system");
  EXPECT(lcos::resolve_page_id("power/display") == "power/display");
  EXPECT(lcos::resolve_page_id("xfce4-notifyd-config") == "notifications");
  EXPECT(lcos::resolve_page_id("xfdesktop-settings") == "desktop");
  EXPECT(lcos::resolve_page_id("xfce4-power-manager-settings") == "power");
  EXPECT(lcos::resolve_page_id("xfce4-settings-manager") == "overview");
  EXPECT(lcos::resolve_page_id("pavucontrol") == "sound");
  EXPECT(lcos::resolve_page_id("blueman-manager") == "bluetooth");
  EXPECT(lcos::resolve_page_id("nm-connection-editor") == "network");
  EXPECT(lcos::resolve_page_id("system-config-printer.desktop") == "printers");
  EXPECT(lcos::resolve_page_id("bt/Devices") == "bluetooth/Devices");

  EXPECT(page_of({"--page=network"}) == "network");
  EXPECT(page_of({"--page", "sound"}) == "sound");
  EXPECT(page_of({"power"}) == "power");
  EXPECT(page_of({}).empty());
  // The XFCE dialogs' own arguments must not become a page id.
  EXPECT(page_of({"--socket-id", "12345"}).empty());
  EXPECT(page_of({"-s", "12345", "--page=mouse"}) == "mouse");
  EXPECT(page_of({"--socket-id=99", "-d", "--dialog", "--page=keyboard"}) == "keyboard");
  EXPECT(page_of({"--page=bogus"}) == "overview");
  {
    const auto line = lcos::parse_command_line({"lcos-settings", "--minimal"});
    EXPECT(line.display_minimal);
  }
  {
    const auto line = lcos::parse_command_line({"lcos-settings", "--bt-agent"});
    EXPECT(line.bt_agent);
    EXPECT(line.page.empty());
  }
  EXPECT(lcos::parse_command_line({"lcos-settings", "--list-pages"}).list_pages);
}

std::string read_file(const fs::path& path) {
  std::ifstream in(path);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// Command Center must not open the programs LCOS 1.1 drops or hides.
void test_no_external_settings_programs() {
  const char* root = g_getenv("LCOS_SOURCE_ROOT");
  if (root == nullptr) {
    return;
  }
  // The packaging diverts most of these to wrappers that open Command
  // Center, so running one from here would loop back into this program.
  const char* banned[] = {"\"pavucontrol",
                          "\"nm-connection-editor",
                          "\"system-config-printer",
                          "\"blueman-",
                          "\"xfce4-panel --preferences",
                          "\"xfce4-panel -p",
                          "\"xfce4-settings-manager",
                          "\"xfce4-screensaver-preferences",
                          "\"xfce4-notifyd-config",
                          "\"xfdesktop-settings",
                          "\"xfce4-power-manager-settings",
                          "\"xfce4-display-settings",
                          "\"xfce4-keyboard-settings",
                          "\"xfce4-mouse-settings",
                          "\"xfce4-appearance-settings",
                          "\"xfwm4-settings",
                          "\"xfwm4-tweaks-settings",
                          "\"xfce4-accessibility-settings",
                          "\"xfce4-mime-settings",
                          "\"xfce4-session-settings",
                          "\"xfce4-color-settings",
                          "\"thunar-volman-settings",
                          "\"xfce4-clipman-settings"};
  // The Advanced buttons on Network and Printers start the real tools by
  // full path. Those four paths may appear in one file only,
  // src/logic/advanced_tools.cpp, which refuses cc-redirect wrappers and is
  // covered by its own tests. Bare names stay banned everywhere above.
  const char* real_paths[] = {"\"/usr/bin/nm-connection-editor", "\"/usr/bin/system-config-printer"};
  int scanned = 0;
  for (const auto& entry : fs::recursive_directory_iterator(fs::path(root) / "src")) {
    if (!entry.is_regular_file()) {
      continue;
    }
    const auto ext = entry.path().extension();
    // Only .cpp: headers may name these programs in comments. Aliases live
    // in page_ids.cpp so wrappers can land on a page.
    if (ext != ".cpp" || entry.path().filename() == "page_ids.cpp") {
      continue;
    }
    ++scanned;
    const std::string text = read_file(entry.path());
    if (entry.path().filename() != "advanced_tools.cpp") {
      for (const char* name : real_paths) {
        if (text.find(name) != std::string::npos) {
          std::cerr << entry.path() << " names " << name << " outside advanced_tools.cpp\n";
          ++failures;
        }
      }
    }
    for (const char* name : banned) {
      if (text.find(name) != std::string::npos) {
        std::cerr << entry.path() << " still names " << name << "\n";
        ++failures;
      }
    }
  }
  EXPECT(scanned > 20);
}


void write_text(const fs::path& path, const std::string& text) {
  fs::create_directories(path.parent_path());
  std::ofstream out(path);
  out << text;
}

void test_screen_saver() {
  const fs::path root = fs::temp_directory_path() / ("lcos-saver-" + std::to_string(::getpid()));
  const fs::path user = root / "user" / "applications";
  const fs::path system = root / "system" / "applications";
  write_text(system / "screensavers" / "xfce-popsquares.desktop",
             "[Desktop Entry]\nName=Pop art squares\nExec=/usr/libexec/xfce4-screensaver/popsquares\nHidden=true\n");
  write_text(system / "screensavers" / "xfce-floaters.desktop",
             "[Desktop Entry]\nName=Floating Xfce\nExec=/usr/libexec/xfce4-screensaver/floaters\nHidden=true\n");
  write_text(system / "screensavers" / "broken.desktop", "[Desktop Entry]\nName=No exec\n");
  write_text(system / "screensavers" / "notes.txt", "not a theme");
  write_text(user / "screensavers" / "xfce-floaters.desktop",
             "[Desktop Entry]\nName=My floaters\nExec=floaters\n");
  const auto themes = lcos::scan_saver_themes({user.string(), system.string(), (root / "missing").string()});
  EXPECT(themes.size() == 2);
  if (themes.size() == 2) {
    EXPECT(themes[0].name == "My floaters");
    EXPECT(themes[0].id == "screensavers-xfce-floaters");
    EXPECT(themes[1].id == "screensavers-xfce-popsquares");
  }
  EXPECT(lcos::saver_mode_from_stored(0) == lcos::kSaverModeBlank);
  EXPECT(lcos::saver_mode_from_stored(1) == lcos::kSaverModeRandom);
  EXPECT(lcos::saver_mode_from_stored(2) == lcos::kSaverModeSingle);
  EXPECT(lcos::saver_mode_from_stored(7) == lcos::kSaverModeBlank);
  const std::vector<std::string> current = {"screensavers-old"};
  EXPECT(lcos::saver_theme_list_for(lcos::kSaverModeBlank, "", themes, current) == current);
  const auto random = lcos::saver_theme_list_for(lcos::kSaverModeRandom, "", themes, current);
  EXPECT(random.size() == 2);
  EXPECT(lcos::saver_theme_list_for(lcos::kSaverModeSingle, "screensavers-xfce-popsquares", themes, current) ==
         std::vector<std::string>{"screensavers-xfce-popsquares"});
  EXPECT(lcos::saver_theme_list_for(lcos::kSaverModeSingle, "", themes, current) ==
         std::vector<std::string>{"screensavers-xfce-floaters"});
  std::error_code ignored;
  fs::remove_all(root, ignored);
}


void test_sound_balance_and_capture_move() {
  const std::vector<int> stereo = {1, 2};
  const std::vector<int> mono = {0};
  const std::vector<int> surround = {1, 2, 3, 7, 5, 6};  // FL FR FC LFE RL RR
  const std::uint32_t full = lcos::kPaVolumeNorm;
  EXPECT(lcos::can_balance(stereo));
  EXPECT(!lcos::can_balance(mono));
  EXPECT(lcos::can_balance(surround));
  EXPECT(lcos::channel_balance({full, full}, stereo) == 0.0);
  EXPECT(std::abs(lcos::channel_balance({full, full / 2}, stereo) + 0.5) < 1e-6);
  EXPECT(std::abs(lcos::channel_balance({full / 4, full}, stereo) - 0.75) < 1e-6);
  EXPECT(lcos::channel_balance({full}, mono) == 0.0);
  const auto left = lcos::set_channel_balance({full, full}, stereo, -0.5);
  EXPECT(left.size() == 2 && left[0] == full && left[1] == full / 2);
  const auto right = lcos::set_channel_balance({full, full}, stereo, 1.0);
  EXPECT(right.size() == 2 && right[0] == 0 && right[1] == full);
  const auto back = lcos::set_channel_balance(right, stereo, 0.0);
  EXPECT(back.size() == 2 && back[0] == full && back[1] == full);
  EXPECT(lcos::set_channel_balance({full}, mono, 1.0) == std::vector<std::uint32_t>{full});
  const auto five = lcos::set_channel_balance({full, full, full, full, full, full}, surround, 0.5);
  EXPECT(five.size() == 6 && five[0] == full / 2 && five[1] == full && five[2] == full && five[3] == full &&
         five[4] == full / 2 && five[5] == full);
  EXPECT(std::abs(lcos::channel_balance(five, surround) - 0.5) < 1e-6);
  // Keeps the loudest level when the volume was already uneven.
  const auto uneven = lcos::set_channel_balance({full / 2, full / 4}, stereo, 0.0);
  EXPECT(uneven.size() == 2 && uneven[0] == full / 2 && uneven[1] == full / 2);

  lcos::SoundRollback rollback;
  lcos::SoundRollbackStream capture;
  capture.application = "Recorder";
  capture.media = "Voice";
  capture.volumes = {1000, 2000};
  capture.sink = "alsa_input.usb-mic";
  rollback.captures.push_back(capture);
  const std::string text = lcos::format_sound_rollback(rollback);
  lcos::SoundRollback parsed;
  std::string error;
  EXPECT(lcos::parse_sound_rollback(text, parsed, &error));
  EXPECT(parsed.captures.size() == 1 && parsed.captures[0].sink == "alsa_input.usb-mic");
  // A 1.1.0-3 journal (no source column) still loads.
  const std::string old_text = "captures\t1\ncapture\tRecorder\tVoice\t0\t1000,2000\n";
  lcos::SoundRollback older;
  const bool old_ok = lcos::parse_sound_rollback(text.substr(0, text.find("captures\t")) + old_text, older, &error);
  EXPECT(old_ok);
  EXPECT(older.captures.size() == 1 && older.captures[0].sink.empty());
}

using namespace lcos;

void test_network_helpers() {
  EXPECT(wifi_security_from_flags(0, 0, 0) == WifiSecurity::Open);
  EXPECT(wifi_security_from_flags(0x1, 0, 0) == WifiSecurity::Wep);  // privacy, no WPA
  EXPECT(wifi_security_from_flags(0, 0x108, 0x108) == WifiSecurity::WpaPsk);
  EXPECT(wifi_security_from_flags(0, 0, 0x400) == WifiSecurity::Wpa3Sae);
  EXPECT(wifi_security_from_flags(0, 0x208, 0x208) == WifiSecurity::Enterprise);
  EXPECT(wifi_security_from_flags(0, 0, 0x800) == WifiSecurity::Owe);
  EXPECT(wifi_security_label(WifiSecurity::WpaPsk).find("WPA") != std::string::npos);
  EXPECT(wifi_key_mgmt(WifiSecurity::Wpa3Sae) == "sae");
  EXPECT(wifi_needs_secret(WifiSecurity::WpaPsk));
  EXPECT(!wifi_needs_secret(WifiSecurity::Open));
  EXPECT(wifi_signal_icon(90) == "network-wireless-signal-excellent");
  EXPECT(wifi_signal_icon(10) == "network-wireless-signal-weak");

  std::vector<WifiNetwork> raw = {
      {"Home", "/ap/1", "/dev/1", "wlan0", 40, 2412, WifiSecurity::WpaPsk, false, {}},
      {"Home", "/ap/2", "/dev/1", "wlan0", 80, 5180, WifiSecurity::WpaPsk, true, "uuid-home"},
      {"Cafe", "/ap/3", "/dev/1", "wlan0", 50, 2437, WifiSecurity::Open, false, {}},
      {"", "/ap/4", "/dev/1", "wlan0", 99, 5180, WifiSecurity::Open, false, {}},
  };
  const auto merged = merge_wifi_networks(raw);
  EXPECT(merged.size() == 2);
  EXPECT(merged.size() == 2 && merged[0].ssid == "Home" && merged[0].active && merged[0].strength == 80);
  EXPECT(merged.size() == 2 && merged[0].saved_uuid == "uuid-home");
  EXPECT(merged.size() == 2 && merged[1].ssid == "Cafe");

  Ipv6Edit six;
  six.method = "manual";
  six.address = "2001:db8::1/64";
  EXPECT(ipv6_edit_error(six).empty());
  six.address = "not-an-ip";
  EXPECT(!ipv6_edit_error(six).empty());
  EXPECT(ipv6_host_ok("::1"));
  EXPECT(!ipv6_host_ok("192.168.1.1"));

  ConnectionDraft draft;
  draft.ssid = "Home";
  draft.security = WifiSecurity::WpaPsk;
  draft.secret = "short";
  EXPECT(!connection_draft_error(draft).empty());
  draft.secret = "long enough";
  EXPECT(connection_draft_error(draft).empty());
  draft.security = WifiSecurity::Enterprise;
  draft.eap.method = "peap";
  draft.eap.identity = "user";
  draft.eap.password = "pass";
  draft.eap.no_ca = true;
  EXPECT(connection_draft_error(draft).empty());
  draft.eap.no_ca = false;
  EXPECT(!connection_draft_error(draft).empty());

  draft = ConnectionDraft();
  draft.ssid = "Home";
  draft.security = WifiSecurity::WpaPsk;
  draft.secret = "long enough";
  std::string error;
  NMConnection* connection = build_connection(draft, &error);
  EXPECT(connection != nullptr);
  EXPECT(error.empty());
  if (connection != nullptr) {
    NetConnection info;
    read_connection_details(connection, info);
    EXPECT(info.ssid == "Home");
    EXPECT(info.key_mgmt == "wpa-psk");
    EXPECT(info.ipv4_method == "auto");
    EXPECT(info.ipv6_method == "auto");
    g_object_unref(connection);
  }

  draft = ConnectionDraft();
  draft.kind = "ethernet";
  draft.name = "Desk";
  draft.ipv4.method = "manual";
  draft.ipv4.address = "10.0.0.5/24";
  draft.ipv4.gateway = "10.0.0.1";
  draft.ipv6.method = "disabled";
  connection = build_connection(draft, &error);
  EXPECT(connection != nullptr);
  if (connection != nullptr) {
    NetConnection info;
    read_connection_details(connection, info);
    EXPECT(info.ipv4_method == "manual");
    EXPECT(info.addresses.size() == 1 && info.addresses[0].address == "10.0.0.5");
    EXPECT(info.ipv6_method == "disabled");
    g_object_unref(connection);
  }
}

// TLS and PEAP-with-CA need real certificate files; libnm parses them.
void test_enterprise_builder() {
  const fs::path dir = fs::temp_directory_path() / ("lcos-eap-" + std::to_string(getpid()));
  fs::create_directories(dir);
  const std::string ca = (dir / "ca.pem").string();
  const std::string key = (dir / "client.key").string();
  const std::string cert = (dir / "client.pem").string();
  const std::string command = "openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=lcos-test-ca -keyout '" +
                              (dir / "ca.key").string() + "' -out '" + ca +
                              "' >/dev/null 2>&1 && openssl req -x509 -newkey rsa:2048 -nodes -days 2 "
                              "-subj /CN=lcos-test-user -keyout '" +
                              key + "' -out '" + cert + "' >/dev/null 2>&1";
  if (std::system(command.c_str()) != 0) {
    std::cout << "SKIP: openssl not available for the 802.1X certificate checks\n";
    fs::remove_all(dir);
    return;
  }
  ConnectionDraft draft;
  draft.ssid = "Campus";
  draft.security = WifiSecurity::Enterprise;
  draft.eap.method = "peap";
  draft.eap.phase2 = "mschapv2";
  draft.eap.identity = "user";
  draft.eap.password = "pass";
  draft.eap.anonymous_identity = "anon@example.org";
  draft.eap.ca_cert = ca;
  draft.eap.domain = "example.org";
  std::string error;
  NMConnection* connection = build_connection(draft, &error);
  EXPECT(connection != nullptr);
  if (connection != nullptr) {
    NMSetting8021x* x = nm_connection_get_setting_802_1x(connection);
    EXPECT(x != nullptr);
    if (x != nullptr) {
      EXPECT(nm_setting_802_1x_get_num_eap_methods(x) == 1);
      EXPECT(std::string(nm_setting_802_1x_get_eap_method(x, 0)) == "peap");
      EXPECT(std::string(nm_setting_802_1x_get_phase2_auth(x)) == "mschapv2");
      EXPECT(std::string(nm_setting_802_1x_get_anonymous_identity(x)) == "anon@example.org");
      EXPECT(std::string(nm_setting_802_1x_get_ca_cert_path(x)) == ca);
      EXPECT(std::string(nm_setting_802_1x_get_domain_suffix_match(x)) == "example.org");
    }
    g_object_unref(connection);
  }
  draft.eap = EapSettings();
  draft.eap.method = "tls";
  draft.eap.identity = "user";
  draft.eap.ca_cert = ca;
  draft.eap.client_cert = cert;
  draft.eap.private_key = key;
  connection = build_connection(draft, &error);
  EXPECT(connection != nullptr);
  if (connection == nullptr) {
    std::cerr << "tls build: " << error << "\n";
  } else {
    NMSetting8021x* x = nm_connection_get_setting_802_1x(connection);
    EXPECT(x != nullptr && std::string(nm_setting_802_1x_get_eap_method(x, 0)) == "tls");
    EXPECT(x != nullptr && std::string(nm_setting_802_1x_get_client_cert_path(x)) == cert);
    g_object_unref(connection);
  }
  draft.eap.ca_cert = (dir / "missing.pem").string();
  connection = build_connection(draft, &error);
  EXPECT(connection == nullptr);
  EXPECT(error.find("CA certificate") != std::string::npos);
  fs::remove_all(dir);
}

void test_bluetooth_helpers() {
  EXPECT(discoverable_timeout_label(180) == "3 minutes");
  EXPECT(discoverable_timeout_label(0) == "Until turned off");
  EXPECT(discoverable_timeout_label(120) == "2 minutes");
  EXPECT(discoverable_timeout_label(45) == "45 seconds");
  EXPECT(discoverable_timeout_choices().size() == 6);
  EXPECT(bluetooth_alias_error("Kitchen Speaker").empty());
  EXPECT(!bluetooth_alias_error("").empty());
  EXPECT(!bluetooth_alias_error("  ").empty());
  EXPECT(!bluetooth_alias_error("bad\nname").empty());
  EXPECT(!bluetooth_alias_error(std::string(249, 'x')).empty());
  EXPECT(bluetooth_passkey_text(7) == "000007");
  EXPECT(bluetooth_passkey_text(123456) == "123456");
  unsigned passkey = 0;
  EXPECT(bluetooth_passkey_parse("012345", passkey) && passkey == 12345);
  EXPECT(!bluetooth_passkey_parse("12a456", passkey));
  EXPECT(!bluetooth_passkey_parse("1234567", passkey));
  EXPECT(!bluetooth_passkey_parse("", passkey));
  EXPECT(bluetooth_pin_ok("0000"));
  EXPECT(!bluetooth_pin_ok(""));
  EXPECT(!bluetooth_pin_ok(std::string(17, '1')));
  BtDevice speaker;
  speaker.uuids = {"0000110b-0000-1000-8000-00805f9b34fb"};
  EXPECT(!bluetooth_can_receive_files(speaker));
  speaker.uuids.push_back("00001105-0000-1000-8000-00805F9B34FB");
  EXPECT(bluetooth_can_receive_files(speaker));
  EXPECT(bluetooth_service_name("0000110B-0000-1000-8000-00805f9b34fb") == "audio playback (A2DP)");
  EXPECT(bluetooth_service_name("1234") == "1234");

  // Incoming files never leave the folder and never overwrite.
  char dir_template[] = "/tmp/lcos-bt-recv-XXXXXX";
  const std::string dir = mkdtemp(dir_template);
  EXPECT(bluetooth_receive_path(dir + "/", "photo.jpg") == dir + "/photo.jpg");
  std::ofstream(dir + "/photo.jpg") << "x";
  std::ofstream(dir + "/photo (1).jpg") << "x";
  EXPECT(bluetooth_receive_path(dir, "photo.jpg") == dir + "/photo (2).jpg");
  EXPECT(bluetooth_receive_path(dir, "../../etc/passwd") == dir + "/passwd");
  EXPECT(bluetooth_receive_path(dir, "") == dir + "/Bluetooth file");
  EXPECT(bluetooth_receive_path(dir, ".hidden") == dir + "/hidden");
  std::filesystem::remove_all(dir);
}

void test_printer_helpers() {
  EXPECT(printer_queue_name("Office Laser!") == "Office_Laser");
  EXPECT(printer_queue_name("") == "Printer");
  EXPECT(printer_queue_error("Office").empty());
  EXPECT(!printer_queue_error("Bad Name").empty());
  EXPECT(printer_uri_error("ipp://host/ipp/print").empty());
  EXPECT(!printer_uri_error("not-a-uri").empty());
  EXPECT(printer_uri_driverless("ipp://host/ipp/print"));
  EXPECT(printer_uri_driverless("ipps://host/ipp/print"));
  EXPECT(printer_uri_driverless("dnssd://Name._ipp._tcp.local/"));
  EXPECT(!printer_uri_driverless("socket://192.168.1.50"));
  EXPECT(media_label("na_letter_8.5x11in") == "US Letter");
  EXPECT(sides_label("two-sided-long-edge").find("Long") != std::string::npos);
  EXPECT(color_mode_label("monochrome") == "Black and white");
  EXPECT(quality_label(5) == "High");

  std::vector<PrinterDevice> devices = {
      {"socket", "Socket", "Unknown", "network", "", ""},
      {"ipp://a/ipp/print", "Alpha", "Brother HL", "network", "MFG:Brother;MDL:HL;", ""},
      {"usb://Lunduke/Label", "Label", "Lunduke Label", "direct", "MFG:Lunduke;", ""},
      {"ipp://a/ipp/print", "Alpha again", "Brother HL", "network", "MFG:Brother;", ""},
  };
  const auto sorted = sort_printer_devices(devices);
  EXPECT(sorted.size() == 2);
  EXPECT(sorted.size() == 2 && sorted[0].uri == "ipp://a/ipp/print");
  EXPECT(sorted.size() == 2 && sorted[1].uri.rfind("usb://", 0) == 0);
  EXPECT(!sorted.empty() && printer_make_guess(sorted[0]) == "Brother");

  std::vector<PrinterDriver> drivers = {
      {"drv://a", "HP", "HP DeskJet"},
      {"drv://b", "Brother", "Brother HL-L2350DW"},
      {"drv://c", "HP", "HP LaserJet"},
  };
  EXPECT(driver_makes(drivers).size() == 2);
  EXPECT(drivers_for_make(drivers, "HP").size() == 2);
  EXPECT(drivers_for_make(drivers, "Brother").size() == 1);
}

}  // namespace

int run_settings_11_logic_tests() {
  failures = 0;
  test_page_ids();
  test_screen_saver();
  test_sound_balance_and_capture_move();
  test_network_helpers();
  test_enterprise_builder();
  test_printer_helpers();
  test_bluetooth_helpers();
  test_no_external_settings_programs();
  return failures;
}
