// SPDX-License-Identifier: GPL-3.0-or-later
// Fixes from the 2026-12-06 review of Command Center 1.1.0-5.

#include "logic/advanced_tools.hpp"
#include "logic/bluetooth_model.hpp"
#include "logic/backdrop.hpp"
#include "logic/host_info.hpp"
#include "logic/panel_model.hpp"
#include "logic/system_model.hpp"
#include "logic/xkb_rules.hpp"
#include "logic/ui_copy.hpp"
#include "logic/network_model.hpp"
#include "logic/page_ids.hpp"
#include "logic/printers.hpp"

#include <glib.h>
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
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

// CODE-REVIEW #27 (lcos-settings part): nm-connection-editor --edit=UUID
// is redirected to --page=network --connection=UUID.
void test_connection_argument() {
  auto line = lcos::parse_command_line({"lcos-settings", "--page=network", "--connection=abc-123"});
  EXPECT(line.page == "network");
  EXPECT(line.connection == "abc-123");
  line = lcos::parse_command_line({"lcos-settings", "--connection", "def-456", "--page", "network"});
  EXPECT(line.page == "network");
  EXPECT(line.connection == "def-456");
  line = lcos::parse_command_line({"lcos-settings", "--connection=ghi"});
  EXPECT(line.page == "network");
  EXPECT(line.connection == "ghi");
  line = lcos::parse_command_line({"lcos-settings", "--connection"});
  EXPECT(line.connection.empty());
  line = lcos::parse_command_line({"lcos-settings", "--page=sound"});
  EXPECT(line.connection.empty());
  EXPECT(line.page == "sound");
}

// CODE-REVIEW #8 / TEST-PASS M-receive: a received file never follows a
// symlink out of the receive folder, and names are cleaned and capped.
void test_receive_confinement() {
  char tmpl[] = "/tmp/lcos-recv-XXXXXX";
  const char* base = g_mkdtemp(tmpl);
  EXPECT(base != nullptr);
  if (base == nullptr) {
    return;
  }
  const std::string dir = std::string(base) + "/Bluetooth";
  const std::string outside = std::string(base) + "/outside.txt";
  g_mkdir_with_parents(dir.c_str(), 0700);
  // A dangling symlink named like the offered file.
  EXPECT(symlink(outside.c_str(), (dir + "/notes.txt").c_str()) == 0);
  EXPECT(lcos::bluetooth_receive_path(dir, "notes.txt") == dir + "/notes (1).txt");
  std::string path;
  std::string error;
  EXPECT(lcos::bluetooth_reserve_receive_path(dir, "notes.txt", &path, &error));
  EXPECT(path == dir + "/notes (1).txt");
  struct stat info {};
  EXPECT(lstat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode));
  EXPECT(access(outside.c_str(), F_OK) != 0);
  // Paths and parent references are stripped to one leaf.
  EXPECT(lcos::bluetooth_receive_name("../../.bashrc") == "bashrc");
  EXPECT(lcos::bluetooth_receive_name("a/b\\c.txt").find('/') == std::string::npos);
  // Bidi overrides and zero-width characters are removed.
  EXPECT(lcos::bluetooth_receive_name("photo\xE2\x80\xAEgpj.exe") == "photogpj.exe");
  EXPECT(lcos::bluetooth_receive_name("a\xE2\x80\x8B" "b.txt") == "ab.txt");
  // A 300-byte name fits the 255-byte file-name limit with its extension.
  const std::string long_name = std::string(300, 'x') + ".jpg";
  std::string capped;
  EXPECT(lcos::bluetooth_reserve_receive_path(dir, long_name, &capped, &error));
  const std::string leaf = capped.substr(capped.rfind('/') + 1);
  EXPECT(leaf.size() <= 255);
  EXPECT(leaf.size() > 4 && leaf.compare(leaf.size() - 4, 4, ".jpg") == 0);
  // The receive folder itself being a symlink to elsewhere is resolved,
  // and the file is created inside the real folder.
  const std::string real = std::string(base) + "/real";
  g_mkdir_with_parents(real.c_str(), 0700);
  const std::string link = std::string(base) + "/link";
  EXPECT(symlink(real.c_str(), link.c_str()) == 0);
  std::string through;
  EXPECT(lcos::bluetooth_reserve_receive_path(link, "a.txt", &through, &error));
  EXPECT(through == real + "/a.txt");
  // Clean up.
  for (const std::string& f : {path, capped, dir + "/notes.txt", through, link}) {
    g_unlink(f.c_str());
  }
  g_rmdir(dir.c_str());
  g_rmdir(real.c_str());
  g_rmdir(base);
}

// TEST-PASS H5: bluetoothd being down reads in plain English.
void test_bluetooth_plain_errors() {
  const std::string down = lcos::bluetooth_plain_error(
      "GDBus.Error:org.freedesktop.DBus.Error.ServiceUnknown: The name org.bluez was not provided by any .service files");
  EXPECT(down.find("GDBus") == std::string::npos);
  EXPECT(down.find("Bluetooth is off or not available") != std::string::npos);
  const std::string spawn = lcos::bluetooth_plain_error(
      "GDBus.Error:org.freedesktop.DBus.Error.Spawn.ChildExited: Process org.bluez exited with status 1");
  EXPECT(spawn == down);
  EXPECT(lcos::bluetooth_plain_error("GDBus.Error:org.bluez.Error.InProgress: Operation already in progress")
             .find("GDBus") == std::string::npos);
}

// TEST-PASS M5 M6 L29, CODE-REVIEW #20 #24.
void test_printer_names() {
  EXPECT(lcos::printer_name_decode("B%C3%BCro_Laser") == "B\xC3\xBCro_Laser");
  EXPECT(lcos::printer_name_decode("Office") == "Office");
  EXPECT(lcos::printer_name_decode("bad%FF") == "bad%FF");
  EXPECT(lcos::printer_found_text(1) == "1 printer found.");
  EXPECT(lcos::printer_found_text(3) == "3 printers found.");
  EXPECT(lcos::printer_unique_queue_name("Office", {"Lab"}) == "Office");
  EXPECT(lcos::printer_unique_queue_name("Office", {"office", "Office_2"}) == "Office_3");
  EXPECT(lcos::printer_display_name("Buro_Laser", "B\xC3\xBCro Laser") == "B\xC3\xBCro Laser");
  EXPECT(lcos::printer_display_name("Office", "Ready") == "Office");
  EXPECT(lcos::printer_display_name("Office", "") == "Office");
  std::vector<lcos::PrinterDevice> found;
  found.push_back({"cups-brf:/", "CUPS-BRF", "Braille", "file", "", ""});
  found.push_back({"serial:/dev/ttyS0?baud=115200", "Serial Port #1", "Unknown", "serial", "", ""});
  found.push_back({"ipp://a.local/ipp/print", "A", "A", "network", "", ""});
  found.push_back({"ipp://a.local/ipp/print", "A", "A", "network", "", ""});
  found.push_back({"usb://B/1", "B", "B", "direct", "", ""});
  const auto kept = lcos::sort_printer_devices(found);
  EXPECT(kept.size() == 2);
  EXPECT(!kept.empty() && kept.front().uri == "ipp://a.local/ipp/print");
}

// CODE-REVIEW #13: an open look-alike never takes over a secured row.
void test_wifi_twins() {
  using lcos::WifiNetwork;
  using lcos::WifiSecurity;
  std::vector<WifiNetwork> raw = {
      {"Corp", "/ap/1", "/dev/1", "wlan0", 40, 2412, WifiSecurity::WpaPsk, false, "uuid-corp"},
      {"Corp", "/ap/2", "/dev/1", "wlan0", 95, 2412, WifiSecurity::Open, false, {}},
      {"Corp", "/ap/3", "/dev/1", "wlan0", 60, 5180, WifiSecurity::Wpa3Sae, false, {}},
  };
  const auto merged = lcos::merge_wifi_networks(raw);
  EXPECT(merged.size() == 2);
  bool secured = false;
  bool open = false;
  for (const auto& row : merged) {
    EXPECT(row.twin);
    EXPECT(lcos::wifi_row_detail(row).find("Another network uses this name") != std::string::npos);
    if (row.security == WifiSecurity::Open) {
      open = true;
      EXPECT(row.saved_uuid.empty());
    } else {
      secured = true;
      EXPECT(row.saved_uuid == "uuid-corp");
      EXPECT(row.strength == 60);
    }
  }
  EXPECT(secured && open);
  lcos::NetConnection saved;
  saved.uuid = "uuid-corp";
  saved.wifi = true;
  saved.ssid = "Corp";
  saved.key_mgmt = "wpa-psk";
  EXPECT(lcos::saved_wifi_uuid({saved}, "Corp", WifiSecurity::WpaPsk) == "uuid-corp");
  EXPECT(lcos::saved_wifi_uuid({saved}, "Corp", WifiSecurity::Wpa3Sae) == "uuid-corp");
  EXPECT(lcos::saved_wifi_uuid({saved}, "Corp", WifiSecurity::Open).empty());
}

// TEST-PASS M9: multi-word queries.
void test_search_words() {
  const std::string appearance = "appearance style theme icons font size text dark light";
  EXPECT(lcos::search_query_matches(appearance, "font size"));
  EXPECT(lcos::search_query_matches(appearance, "size  font"));
  EXPECT(lcos::search_query_matches(appearance, "dark"));
  EXPECT(lcos::search_query_matches(appearance, ""));
  EXPECT(!lcos::search_query_matches(appearance, "font vpn"));
  EXPECT(lcos::search_query_matches("network wifi hidden network ssid", "hidden network"));
}

// CODE-REVIEW #25 / TEST-PASS L26: SSIDs are bytes.
void test_ssid_display() {
  EXPECT(lcos::ssid_display("Home") == "Home");
  EXPECT(lcos::ssid_display("Caf\xC3\xA9 \xE5\x92\x96") == "Caf\xC3\xA9 \xE5\x92\x96");
  const std::string latin1("Caf\xE9", 4);
  EXPECT(lcos::ssid_display(latin1) == "Caf\\xE9");
  const std::string with_nul("\xFF\xFE" "Bad\0X", 7);
  EXPECT(lcos::ssid_display(with_nul) == "\\xFF\\xFE" "Bad\\x00X");
  EXPECT(lcos::ssid_display("\xE2\x80\xAE" "gpj") == "\\xE2\\x80\\xAE" "gpj");
  lcos::ConnectionDraft draft;
  draft.kind = "wifi";
  draft.security = lcos::WifiSecurity::Open;
  draft.ssid = lcos::ssid_display(latin1);
  draft.ssid_bytes = latin1;
  EXPECT(lcos::connection_draft_error(draft).empty());
  draft.ssid_bytes.clear();
  draft.ssid = std::string(11, 'a');
  for (int i = 0; i < 11; ++i) {
    draft.ssid += "\xC3\xA9";  // 22 letters, 33 bytes
  }
  EXPECT(lcos::connection_draft_error(draft).find("too long") != std::string::npos);
}

// TEST-PASS L18: rows keep their places while the pointer is over the list.
void test_wifi_keep_order() {
  std::vector<lcos::WifiNetwork> rows(3);
  rows[0].ssid = "A";
  rows[0].strength = 40;
  rows[1].ssid = "B";
  rows[1].strength = 90;
  rows[2].ssid = "C";
  rows[2].strength = 70;
  const std::vector<std::string> before = {lcos::wifi_order_key(rows[0]), lcos::wifi_order_key(rows[1])};
  auto kept = rows;
  lcos::keep_wifi_order(kept, before);
  EXPECT(kept[0].ssid == "A" && kept[1].ssid == "B" && kept[2].ssid == "C");
  const auto usual = lcos::sorted_wifi(rows);
  EXPECT(usual[0].ssid == "B" && usual[1].ssid == "C" && usual[2].ssid == "A");
}

// Pass 2: card titles for --page sections, and tidier processor names.
void test_pass2_shell_logic() {
  EXPECT(lcos::section_title_matches("Wi-Fi networks", "wifi"));
  EXPECT(lcos::section_title_matches("Saved connections", "Saved"));
  EXPECT(!lcos::section_title_matches("Status", "wifi"));
  EXPECT(!lcos::section_title_matches("Wi-Fi networks", ""));
  const auto cpu = lcos::parse_cpuinfo("processor\t: 0\nmodel name\t: Intel(R) Xeon(R) Processor\nprocessor\t: 1\n");
  EXPECT(cpu.label == "Intel Xeon Processor × 2");
}

// Pass 2: page copy and models (L41, L44, L45, L47, M16, #12).
void test_pass2_pages_logic() {
  EXPECT(lcos::timezone_listed("Europe/Berlin"));
  EXPECT(lcos::timezone_listed("America/Argentina/Cordoba"));
  EXPECT(lcos::timezone_listed("UTC"));
  EXPECT(!lcos::timezone_listed("Etc/UTC"));
  EXPECT(!lcos::timezone_listed("Etc/GMT-9"));
  EXPECT(!lcos::timezone_listed("Zulu"));
  EXPECT(!lcos::timezone_listed("US/Eastern"));
  EXPECT(lcos::page_is_live("date-time"));
  EXPECT(lcos::page_is_live("language"));
  EXPECT(lcos::footer_close_only(3, "date-time"));

  EXPECT(lcos::autostart_detail("Show notifications", "xfce4-notifyd") == "Show notifications");
  EXPECT(lcos::autostart_detail("", "/usr/bin/nm-applet --indicator") == "Runs nm-applet");
  EXPECT(lcos::autostart_detail("", "sh -c \"systemctl --user start xfce4-notifyd.service\"") ==
         "Runs systemctl");
  EXPECT(lcos::autostart_detail("", "env GDK_BACKEND=x11 /usr/bin/blueman-applet") == "Runs blueman-applet");
  EXPECT(lcos::autostart_detail("", "sh -c \"\"") == "Runs a shell command");
  EXPECT(lcos::autostart_detail("", "").empty());

  EXPECT(lcos::desktop_entry_name("[Desktop Entry]\nType=Application\nName=Firefox\nExec=firefox\n") == "Firefox");
  EXPECT(lcos::desktop_entry_name("[Desktop Action new]\nName=New\n[Desktop Entry]\nName=Mail\n") == "Mail");
  EXPECT(lcos::desktop_entry_name("no entry").empty());
  EXPECT(lcos::launcher_title({"Firefox"}) == "Launcher: Firefox");
  EXPECT(lcos::launcher_title({"Firefox", "Mail"}) == "Launcher: Firefox and more");
  EXPECT(lcos::launcher_title({}) == "Launcher");

  const auto kb = lcos::system_keyboard_layouts(
      "# KEYBOARD CONFIGURATION FILE\nXKBMODEL=\"pc105\"\nXKBLAYOUT=\"de,us\"\nXKBVARIANT=\"nodeadkeys,\"\n");
  EXPECT(kb.first == "de,us");
  EXPECT(kb.second == "nodeadkeys,");
  EXPECT(lcos::system_keyboard_layouts("").first.empty());

  EXPECT(lcos::wallpaper_folder_label("/usr/share/backgrounds", "/home/a") == "System wallpapers");
  EXPECT(lcos::wallpaper_folder_label("/usr/share/xfce4/backdrops", "/home/a") == "Xfce wallpapers");
  EXPECT(lcos::wallpaper_folder_label("/usr/share/backgrounds/lcos", "/home/a") == "LCOS wallpapers");
  EXPECT(lcos::wallpaper_folder_label("/home/a/Pictures", "/home/a") == "Pictures");
  EXPECT(lcos::wallpaper_folder_label("/home/a/Pictures/Walls", "/home/a") == "Pictures/Walls");
  EXPECT(lcos::wallpaper_folder_label("/srv/art", "/home/a") == "art");
  EXPECT(lcos::wallpaper_display_name("/usr/share/backgrounds/lcos-desktop-4.png") == "lcos-desktop-4");
  EXPECT(lcos::wallpaper_display_name("/x/.hidden") == ".hidden");

  const auto standard = lcos::new_account_groups("standard");
  const auto admin = lcos::new_account_groups("administrator");
  EXPECT(std::find(standard.begin(), standard.end(), "sudo") == standard.end());
  EXPECT(std::find(standard.begin(), standard.end(), "lpadmin") == standard.end());
  EXPECT(std::find(standard.begin(), standard.end(), "audio") != standard.end());
  EXPECT(std::find(admin.begin(), admin.end(), "sudo") != admin.end());
  EXPECT(std::find(admin.begin(), admin.end(), "lpadmin") != admin.end());
}

// ---- Advanced buttons: launcher resolution, and no codename (L3) ----------

void write_tool(const fs::path& path, const std::string& text, bool executable) {
  fs::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary);
  out << text;
  out.close();
  fs::permissions(path, executable ? fs::perms::owner_all : (fs::perms::owner_read | fs::perms::owner_write));
}

void test_advanced_tools_resolution() {
  using lcos::AdvancedTool;
  const fs::path base = fs::temp_directory_path() / ("lcos-adv-" + std::to_string(::getpid()));
  fs::remove_all(base);
  int n = 0;
  auto fresh = [&] {
    fs::path root = base / std::to_string(++n);
    fs::create_directories(root / "usr/bin");
    return root;
  };
  const std::string real_program = "\x7f" "ELF real program bytes";
  const std::string wrapper_script =
      "#!/bin/sh\nexec /usr/libexec/lcos/cc-redirect nm-connection-editor \"$@\"\n";

  // Nothing installed.
  {
    const fs::path root = fresh();
    EXPECT(!lcos::resolve_advanced_tool(AdvancedTool::Network, root.string()).available());
    EXPECT(!lcos::resolve_advanced_tool(AdvancedTool::Printers, root.string()).available());
  }
  // .lcos present: it is used, with or without a wrapper beside it.
  {
    const fs::path root = fresh();
    write_tool(root / "usr/bin/nm-connection-editor.lcos", real_program, true);
    write_tool(root / "usr/bin/nm-connection-editor", wrapper_script, true);
    write_tool(root / "usr/bin/system-config-printer.lcos", "#!/usr/bin/python3\nprint(1)\n", true);
    const auto net = lcos::resolve_advanced_tool(AdvancedTool::Network, root.string());
    EXPECT(net.path == (root / "usr/bin/nm-connection-editor.lcos").string());
    const auto prn = lcos::resolve_advanced_tool(AdvancedTool::Printers, root.string());
    EXPECT(prn.path == (root / "usr/bin/system-config-printer.lcos").string());
  }
  // Only a wrapper (script, or symlink to cc-redirect): refused.
  {
    const fs::path root = fresh();
    write_tool(root / "usr/bin/nm-connection-editor", wrapper_script, true);
    write_tool(root / "usr/libexec/lcos/cc-redirect", real_program, true);
    fs::create_symlink(root / "usr/libexec/lcos/cc-redirect", root / "usr/bin/system-config-printer");
    EXPECT(!lcos::resolve_advanced_tool(AdvancedTool::Network, root.string()).available());
    EXPECT(!lcos::resolve_advanced_tool(AdvancedTool::Printers, root.string()).available());
    EXPECT(lcos::is_redirect_wrapper((root / "usr/bin/nm-connection-editor").string()));
    EXPECT(lcos::is_redirect_wrapper((root / "usr/bin/system-config-printer").string()));
  }
  // A wrapper that opens Command Center itself is refused too.
  {
    const fs::path root = fresh();
    write_tool(root / "usr/bin/system-config-printer", "#!/bin/sh\nexec lcos-settings --page=printers\n", true);
    EXPECT(!lcos::resolve_advanced_tool(AdvancedTool::Printers, root.string()).available());
  }
  // Undiverted real programs (no .lcos, not a wrapper): used.
  {
    const fs::path root = fresh();
    write_tool(root / "usr/bin/nm-connection-editor", real_program, true);
    write_tool(root / "usr/bin/system-config-printer", "#!/usr/bin/python3\nprint(1)\n", true);
    EXPECT(lcos::resolve_advanced_tool(AdvancedTool::Network, root.string()).path ==
           (root / "usr/bin/nm-connection-editor").string());
    EXPECT(lcos::resolve_advanced_tool(AdvancedTool::Printers, root.string()).path ==
           (root / "usr/bin/system-config-printer").string());
  }
  // A .lcos that is not executable is not used; a .lcos that is itself a
  // wrapper blocks the fallback.
  {
    const fs::path root = fresh();
    write_tool(root / "usr/bin/nm-connection-editor.lcos", real_program, false);
    EXPECT(!lcos::resolve_advanced_tool(AdvancedTool::Network, root.string()).available());
    write_tool(root / "usr/bin/system-config-printer.lcos", wrapper_script, true);
    write_tool(root / "usr/bin/system-config-printer", "#!/usr/bin/python3\nprint(1)\n", true);
    EXPECT(!lcos::resolve_advanced_tool(AdvancedTool::Printers, root.string()).available());
  }
  // A directory or a broken symlink is not a program.
  {
    const fs::path root = fresh();
    fs::create_directories(root / "usr/bin/nm-connection-editor.lcos");
    fs::create_symlink(root / "nowhere", root / "usr/bin/system-config-printer");
    EXPECT(!lcos::resolve_advanced_tool(AdvancedTool::Network, root.string()).available());
    EXPECT(!lcos::resolve_advanced_tool(AdvancedTool::Printers, root.string()).available());
  }
  // The root override feeds advanced_launch_for(); tooltips are plain.
  {
    const fs::path root = fresh();
    write_tool(root / "usr/bin/nm-connection-editor.lcos", real_program, true);
    lcos::set_advanced_tools_root(root.string());
    EXPECT(lcos::advanced_launch_for(AdvancedTool::Network).available());
    EXPECT(!lcos::advanced_launch_for(AdvancedTool::Printers).available());
    lcos::set_advanced_tools_root((root / "empty").string());
    EXPECT(!lcos::advanced_launch_for(AdvancedTool::Network).available());
    lcos::set_advanced_tools_root(std::string());
  }
  EXPECT(lcos::advanced_tool_tooltip(AdvancedTool::Network, false) ==
         "Advanced network tools aren't installed");
  EXPECT(lcos::advanced_tool_tooltip(AdvancedTool::Printers, false) ==
         "Advanced printer tools aren't installed");
  fs::remove_all(base);
}

void test_codename_not_shown() {
  const auto beta = lcos::parse_os_release(
      "NAME=\"LCOS\"\nVERSION=\"1.1 Beta 1 (excalibur)\"\nVERSION_CODENAME=excalibur\nID=lcos\n");
  EXPECT(beta.version_line == "LCOS 1.1 Beta 1");
  EXPECT(beta.version_detail == "LCOS 1.1 Beta 1");
  const auto pretty = lcos::parse_os_release(
      "PRETTY_NAME=\"LCOS 1.1 Beta 1\"\nNAME=\"LCOS\"\nVERSION=\"1.1 Beta 1 (excalibur)\"\n"
      "VERSION_CODENAME=excalibur\nID=lcos\n");
  EXPECT(pretty.version_detail == "LCOS 1.1 Beta 1");
  const auto pretty_paren = lcos::parse_os_release(
      "PRETTY_NAME=\"LCOS 1.1 Beta 1 (excalibur)\"\nNAME=\"LCOS\"\nVERSION_CODENAME=Excalibur\n");
  EXPECT(pretty_paren.version_line == "LCOS 1.1 Beta 1");
  const auto no_key = lcos::parse_os_release("NAME=\"LCOS\"\nVERSION=\"1.1 Beta 1 (excalibur)\"\n");
  EXPECT(no_key.version_line == "LCOS 1.1 Beta 1");
  const auto debian = lcos::parse_os_release(
      "PRETTY_NAME=\"Debian GNU/Linux 13 (trixie)\"\nNAME=\"Debian GNU/Linux\"\nVERSION_CODENAME=trixie\n");
  EXPECT(debian.version_detail == "Debian GNU/Linux 13");
  const auto bare = lcos::parse_os_release("PRETTY_NAME=\"LCOS 1.1 excalibur\"\nVERSION_CODENAME=excalibur\n");
  EXPECT(bare.version_detail == "LCOS 1.1");
  // Words that are not a codename stay.
  const auto grouped = lcos::parse_os_release("PRETTY_NAME=\"LCOS 1.1 (Beta 1)\"\nVERSION_CODENAME=excalibur\n");
  EXPECT(grouped.version_detail == "LCOS 1.1 (Beta 1)");
  const auto ubuntu = lcos::parse_os_release("PRETTY_NAME=\"Ubuntu 24.04.5 LTS\"\nVERSION_CODENAME=noble\n");
  EXPECT(ubuntu.version_detail == "Ubuntu 24.04.5 LTS");

  // No source, UI string, desktop file or catalogue names the codename.
  const char* root = g_getenv("LCOS_SOURCE_ROOT");
  if (root != nullptr) {
    int scanned = 0;
    for (const char* dir : {"src", "data", "po", "debian"}) {
      const fs::path at = fs::path(root) / dir;
      if (!fs::exists(at)) {
        continue;
      }
      for (const auto& entry : fs::recursive_directory_iterator(at)) {
        if (!entry.is_regular_file()) {
          continue;
        }
        std::ifstream in(entry.path(), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        ++scanned;
        std::string lower = text;
        for (char& c : lower) {
          c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (lower.find("excalibur") != std::string::npos) {
          std::cerr << entry.path() << " names the codename\n";
          ++failures;
        }
      }
    }
    EXPECT(scanned > 50);
  }
}

}  // namespace

int run_review_logic_tests() {
  failures = 0;
  test_pass2_shell_logic();
  test_pass2_pages_logic();
  test_advanced_tools_resolution();
  test_codename_not_shown();
  test_connection_argument();
  test_receive_confinement();
  test_bluetooth_plain_errors();
  test_printer_names();
  test_wifi_twins();
  test_search_words();
  test_ssid_display();
  test_wifi_keep_order();
  return failures;
}
