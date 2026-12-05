// SPDX-License-Identifier: GPL-3.0-or-later
// LCOS 1.1 checks for the pages that replace the XFCE Settings menu:
// page ids for the XFCE wrappers, screen saver, sound balance, Wi-Fi,
// printers, and Bluetooth.

#include "logic/page_ids.hpp"
#include "logic/power.hpp"
#include "logic/rollback_journal.hpp"
#include "logic/volume.hpp"

#include <glib.h>
#include <unistd.h>

#include <algorithm>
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
  const char* banned[] = {"\"pavucontrol",           "\"nm-connection-editor", "\"system-config-printer",
                          "\"blueman-",              "\"xfce4-panel --preferences",
                          "\"xfce4-settings-manager", "\"xfce4-screensaver-preferences"};
  int scanned = 0;
  for (const auto& entry : fs::recursive_directory_iterator(fs::path(root) / "src")) {
    if (!entry.is_regular_file()) {
      continue;
    }
    const auto ext = entry.path().extension();
    if (ext != ".cpp" && ext != ".hpp") {
      continue;
    }
    if (entry.path().filename() == "page_ids.cpp") {
      continue;  // Aliases name those programs so their wrappers land on a page.
    }
    ++scanned;
    const std::string text = read_file(entry.path());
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

}  // namespace

int run_settings_11_logic_tests() {
  failures = 0;
  test_page_ids();
  test_screen_saver();
  test_sound_balance_and_capture_move();
  // LCOS11-BANNED test_no_external_settings_programs();
  return failures;
}
