// SPDX-License-Identifier: GPL-3.0-or-later
// Terminal page: Lunduke Terminal's settings.ini model.

#include "logic/page_ids.hpp"
#include "logic/terminal_settings.hpp"
#include "logic/ui_copy.hpp"
#include "logic/window_fit.hpp"

#include <glib.h>
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <iostream>
#include <set>
#include <string>

namespace {

int failures = 0;

void check(bool condition, const char* what) {
  if (!condition) {
    std::cerr << "terminal: " << what << "\n";
    ++failures;
  }
}

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

std::string read_all(const std::string& path) {
  gchar* data = nullptr;
  gsize length = 0;
  if (!g_file_get_contents(path.c_str(), &data, &length, nullptr)) {
    return {};
  }
  std::string out(data, length);
  g_free(data);
  return out;
}

void test_looks() {
  const auto& looks = lcos::terminal_looks();
  check(looks.size() == 19, "19 built-in looks");
  std::set<std::string> ids;
  int monitors = 0;
  for (const auto& look : looks) {
    ids.insert(look.id);
    if (look.monitor) {
      ++monitors;
      check(look.bezel_option, "every monitor preset has a case");
    }
  }
  check(ids.size() == looks.size(), "look ids are unique");
  check(monitors == 5, "five monitor presets");
  check(std::string(looks[0].id) == "ibm-5151" && std::string(looks[4].id) == "apple-ii",
        "monitors come first, in the terminal's order");
  check(lcos::find_terminal_look("amber") != nullptr, "amber (the default) is a look");
  check(lcos::find_terminal_look("dec-vt220")->cols == 80 && lcos::find_terminal_look("dec-vt220")->rows == 24,
        "VT220 is 80 x 24");
  check(lcos::find_terminal_look("commodore-1702")->cols == 40, "Commodore 1702 is 40 columns");
  for (const char* flat : {"plain", "ibm-dos", "ibm-3278", "futuristic"}) {
    check(!lcos::find_terminal_look(flat)->bezel_option, "flat looks have no case option");
  }
  check(lcos::find_terminal_look("custom:Mine") == nullptr, "custom ids are not built-in");
  check(lcos::terminal_custom_id("Mine") == "custom:Mine", "custom id");
  check(lcos::terminal_custom_name("custom:Mine") == "Mine", "custom name back");
  check(lcos::terminal_custom_name("amber").empty(), "built-in id has no custom name");
  for (const auto& look : looks) {
    const std::string text = std::string(look.name) + look.detail + look.label;
    std::string lower = text;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
    check(!contains(lower, "excalibur"), "no codename in look names");
  }
}

void test_round_trip() {
  const std::string original =
      "# My terminal\n"
      "[terminal]\n"
      "# picked in 2026\n"
      "profile=ibm-5151\n"
      "font=IBM 3270\n"
      "font-px=18\n"
      "frame=false\n"
      "word-chars=-A-Za-z0-9_./\n"
      "future-key=kept\n"
      "\n"
      "[other]\n"
      "answer=42\n";
  lcos::TerminalSettings settings;
  std::string error;
  check(settings.load_data(original, &error), "load a settings.ini");
  check(settings.get_string("profile", "amber") == "ibm-5151", "read profile");
  check(settings.get_int("font-px", 0) == 18, "read font-px");
  check(!settings.get_bool("frame", true), "read frame=false");
  check(settings.get_bool("menubar", true), "missing menubar uses the default");
  settings.set_string("profile", "dec-vt220");
  settings.set_int("effects-intensity", 40);
  // Monitor default: the keys go away.
  settings.remove("font");
  settings.remove("font-px");
  settings.remove("frame");
  const std::string out = settings.to_data();
  check(contains(out, "# My terminal"), "file comment kept");
  check(contains(out, "# picked in 2026"), "key comment kept");
  check(contains(out, "profile=dec-vt220"), "profile written");
  check(contains(out, "effects-intensity=40"), "intensity written");
  check(!contains(out, "font="), "font removed");
  check(!contains(out, "font-px"), "font-px removed");
  check(!contains(out, "frame="), "frame removed");
  check(contains(out, "word-chars=-A-Za-z0-9_./"), "other terminal keys kept");
  check(contains(out, "future-key=kept"), "unknown keys kept");
  check(contains(out, "[other]") && contains(out, "answer=42"), "other groups kept");
  settings.remove("font");
  check(settings.to_data() == out, "removing a missing key changes nothing");

  lcos::TerminalSettings broken;
  check(!broken.load_data("[terminal]\nthis is not a key file line\n", &error), "invalid file refuses to load");
  check(!error.empty(), "invalid file gives a reason");
  lcos::TerminalSettings empty;
  check(empty.load_data("", &error) && empty.to_data().empty() == empty.to_data().empty(), "empty text loads");
  check(empty.get_string("profile", "amber") == "amber", "empty file falls back to amber");
  check(!empty.get_bool("cursor-blink", false), "blink defaults off");
  lcos::TerminalSettings bad_value;
  bad_value.load_data("[terminal]\nfont-px=big\ncursor-blink=maybe\n", &error);
  check(bad_value.get_int("font-px", -1) == -1, "bad number falls back");
  check(bad_value.get_bool("cursor-blink", true), "bad boolean falls back");
}

void test_files() {
  gchar* dir = g_dir_make_tmp("lcos-term-XXXXXX", nullptr);
  check(dir != nullptr, "temp folder");
  if (dir == nullptr) {
    return;
  }
  const std::string root = dir;
  const std::string path = root + "/lunduke-terminal/settings.ini";
  lcos::TerminalSettings settings;
  std::string error;
  check(settings.load_file(path, &error), "missing file loads as empty");
  settings.set_string("profile", "apple-ii");
  settings.set_bool("cursor-blink", true);
  check(settings.save_file(path, &error), "save creates the folder and file");
  struct stat info {};
  check(stat((root + "/lunduke-terminal").c_str(), &info) == 0 && (info.st_mode & 0777) == 0700,
        "folder is private (0700)");
  const std::string written = read_all(path);
  check(contains(written, "[terminal]") && contains(written, "profile=apple-ii") &&
            contains(written, "cursor-blink=true"),
        "saved text");
  lcos::TerminalSettings again;
  check(again.load_file(path, &error) && again.get_string("profile", "") == "apple-ii", "reload saved file");
  // No temporary files are left next to it.
  GDir* handle = g_dir_open((root + "/lunduke-terminal").c_str(), 0, nullptr);
  int entries = 0;
  while (handle != nullptr && g_dir_read_name(handle) != nullptr) {
    ++entries;
  }
  if (handle != nullptr) {
    g_dir_close(handle);
  }
  check(entries == 1, "atomic save leaves only settings.ini");

  // A symlinked settings.ini (dotfiles) is written through and stays a link.
  const std::string real = root + "/dotfiles-settings.ini";
  g_file_set_contents(real.c_str(), "[terminal]\nprofile=green\n", -1, nullptr);
  const std::string link_dir = root + "/linked";
  g_mkdir_with_parents(link_dir.c_str(), 0700);
  const std::string link = link_dir + "/settings.ini";
  check(symlink(real.c_str(), link.c_str()) == 0, "make symlink");
  lcos::TerminalSettings linked;
  check(linked.load_file(link, &error), "load through symlink");
  linked.set_string("profile", "modern");
  check(linked.save_file(link, &error), "save through symlink");
  struct stat link_info {};
  check(lstat(link.c_str(), &link_info) == 0 && S_ISLNK(link_info.st_mode), "symlink kept");
  check(contains(read_all(real), "profile=modern"), "target updated");

  // Custom profiles: profiles/*.ini, sorted, other files ignored.
  const std::string profiles = root + "/profiles";
  g_mkdir_with_parents(profiles.c_str(), 0700);
  g_file_set_contents((profiles + "/Zed.ini").c_str(), "[profile]\n", -1, nullptr);
  g_file_set_contents((profiles + "/Night Shift.ini").c_str(), "[profile]\n", -1, nullptr);
  g_file_set_contents((profiles + "/notes.txt").c_str(), "x", -1, nullptr);
  g_file_set_contents((profiles + "/.hidden.ini").c_str(), "x", -1, nullptr);
  const auto names = lcos::list_terminal_custom_profiles(profiles);
  check(names.size() == 2 && names[0] == "Night Shift" && names[1] == "Zed", "custom profile names");
  check(lcos::list_terminal_custom_profiles(root + "/missing").empty(), "missing profiles folder");

  for (const char* file : {"/profiles/Zed.ini", "/profiles/Night Shift.ini", "/profiles/notes.txt",
                           "/profiles/.hidden.ini", "/linked/settings.ini", "/dotfiles-settings.ini",
                           "/lunduke-terminal/settings.ini"}) {
    g_unlink((root + file).c_str());
  }
  for (const char* sub : {"/profiles", "/linked", "/lunduke-terminal", ""}) {
    g_rmdir((root + sub).c_str());
  }
  g_free(dir);
}

void test_values_and_copy() {
  const lcos::TerminalBell fallback = lcos::parse_terminal_bell("urgent");
  check(!fallback.visual && fallback.urgent && !fallback.audible, "urgent only");
  const lcos::TerminalBell defaults;
  check(defaults.urgent && !defaults.visual && !defaults.audible, "no bell key means urgent only");
  const lcos::TerminalBell both = lcos::parse_terminal_bell(" visual , audible");
  check(both.visual && !both.urgent && both.audible, "spaces in the bell list");
  const lcos::TerminalBell none = lcos::parse_terminal_bell("none");
  check(!none.visual && !none.urgent && !none.audible, "bell none");
  check(lcos::terminal_bell_text(none) == "none", "all off writes none");
  check(lcos::terminal_bell_text(both) == "visual,audible", "bell list order");
  check(lcos::terminal_bell_text(defaults) == "urgent", "bell default text");

  check(lcos::clamp_terminal_history(-5) == 0 && lcos::clamp_terminal_history(250000) == 100000,
        "history is 0 to 100000");
  check(lcos::terminal_group_digits(100000) == "100,000" && lcos::terminal_group_digits(5000) == "5,000" &&
            lcos::terminal_group_digits(999) == "999",
        "digit groups");
  check(lcos::terminal_history_note(5000) ==
            "5,000 lines uses up to 13 MB of memory per window when full (80 columns).",
        "5,000-line note matches the mockup");
  check(contains(lcos::terminal_history_note(1000), "2.5 MB"), "small amounts keep a decimal");
  check(contains(lcos::terminal_history_note(100000), "Every window keeps its own."), "big history warns");

  // Sidebar and footer.
  const auto& ids = lcos::page_ids();
  const auto panel = std::find(ids.begin(), ids.end(), "panel");
  check(panel != ids.end() && panel + 1 != ids.end() && *(panel + 1) == "terminal", "Terminal follows Panel");
  check(lcos::resolve_page_id("terminal") == "terminal", "--page=terminal");
  check(lcos::resolve_page_id("lunduke-terminal") == "terminal", "--page=lunduke-terminal");
  check(lcos::page_is_live("terminal"), "Terminal is a live page");
  check(lcos::footer_close_only(0, "terminal"), "Terminal shows Close");
  check(lcos::live_page_status("terminal") == "Saved as you go. New Terminal windows use these settings.",
        "Terminal footer sentence");
  check(lcos::live_page_status("sound").empty(), "other live pages keep the shared sentence");
}

}  // namespace

int run_terminal_logic_tests() {
  test_looks();
  test_round_trip();
  test_files();
  test_values_and_copy();
  return failures;
}
