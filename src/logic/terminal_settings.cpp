// SPDX-License-Identifier: GPL-3.0-or-later

#include "logic/terminal_settings.hpp"

#include "logic/atomic_file.hpp"

#include <glib.h>
#include <glib/gstdio.h>

#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

namespace lcos {
namespace {

const char* kGroup = "terminal";

}  // namespace

const std::vector<TerminalLook>& terminal_looks() {
  static const std::vector<TerminalLook> looks = {
      {"ibm-5151", "IBM 5151", "Green MDA", "IBM 5151 (green MDA)", 80, 25, "Px IBM MDA", 16, true, true},
      {"ibm-5153", "IBM 5153", "CGA color", "IBM 5153 (CGA color)", 80, 25, "Px IBM CGA-2y", 16, true, true},
      {"dec-vt220", "DEC VT220", "Amber", "DEC VT220 (amber)", 80, 24, "Terminus (TTF)", 16, true, true},
      {"commodore-1702", "Commodore 1702", "Color, 40 columns", "Commodore 1702 (color, 40-col)", 40, 25, "C-64",
       32, true, true},
      {"apple-ii", "Apple ][", "Green, 40 columns", "Apple ][ (green, 40-col)", 40, 24, "Px IBM CGA", 16, true,
       true},
      {"amber", "Amber", "The default look", "Amber", 80, 24, "Terminus (TTF)", 16, false, true},
      {"green", "Green", "Green phosphor", "Green", 80, 24, "Terminus (TTF)", 16, false, true},
      {"paper-white", "Paper white", "White phosphor", "Paper white", 80, 24, "Terminus (TTF)", 16, false, true},
      {"plain", "Plain", "No effects", "Plain (no effects)", 80, 24, "DejaVu Sans Mono", 16, false, false},
      {"modern", "Modern", "Mint", "Modern (mint)", 80, 24, "Hermit", 20, false, true},
      {"green-scanlines", "Green scanlines", "Green with scan lines", "Green scanlines", 80, 24, "Terminus (TTF)",
       16, false, true},
      {"ibm-dos", "IBM DOS", "Color", "IBM DOS (color)", 80, 25, "Px IBM VGA8", 16, false, false},
      {"ibm-3278", "IBM 3278", "Static", "IBM 3278 (static)", 80, 24, "IBM 3270", 16, false, false},
      {"vintage", "Vintage", "Worn tube", "Vintage", 80, 24, "Terminus (TTF)", 16, false, true},
      {"futuristic", "Futuristic", "Color", "Futuristic (color)", 80, 24, "Terminus (TTF)", 16, false, false},
      {"pixel-8bit", "Pixel 8-bit", "Blue", "Pixel 8-bit (blue)", 80, 24, "Atari800", 32, false, true},
      {"pixel-hires-mono", "Pixel hi-res mono", "Mono", "Pixel hi-res mono", 80, 24, "Atari", 32, false, true},
      {"pixel-16bit", "Pixel 16-bit", "Color", "Pixel 16-bit", 80, 24, "Amiga", 32, false, true},
      {"pixel-40col", "Pixel 40-column", "40 columns", "Pixel 40-column", 40, 25, "C-64", 32, false, true},
  };
  return looks;
}

const TerminalLook* find_terminal_look(const std::string& id) {
  for (const auto& look : terminal_looks()) {
    if (id == look.id) {
      return &look;
    }
  }
  return nullptr;
}

std::string terminal_custom_id(const std::string& name) { return std::string(kTerminalCustomPrefix) + name; }

std::string terminal_custom_name(const std::string& id) {
  const std::size_t prefix = std::strlen(kTerminalCustomPrefix);
  if (id.size() > prefix && id.compare(0, prefix, kTerminalCustomPrefix) == 0) {
    return id.substr(prefix);
  }
  return {};
}

std::string terminal_config_dir() {
  gchar* path = g_build_filename(g_get_user_config_dir(), "lunduke-terminal", nullptr);
  std::string out = path != nullptr ? path : "";
  g_free(path);
  return out;
}

std::string terminal_settings_path() {
  gchar* path = g_build_filename(terminal_config_dir().c_str(), "settings.ini", nullptr);
  std::string out = path != nullptr ? path : "";
  g_free(path);
  return out;
}

std::string terminal_profiles_dir() {
  gchar* path = g_build_filename(terminal_config_dir().c_str(), "profiles", nullptr);
  std::string out = path != nullptr ? path : "";
  g_free(path);
  return out;
}

std::vector<std::string> list_terminal_custom_profiles(const std::string& dir) {
  std::vector<std::string> names;
  GDir* handle = g_dir_open(dir.c_str(), 0, nullptr);
  if (handle == nullptr) {
    return names;
  }
  while (const gchar* entry = g_dir_read_name(handle)) {
    const std::string file = entry;
    if (file.size() <= 4 || file.compare(file.size() - 4, 4, ".ini") != 0 || file[0] == '.') {
      continue;
    }
    gchar* full = g_build_filename(dir.c_str(), entry, nullptr);
    const bool regular = g_file_test(full, G_FILE_TEST_IS_REGULAR);
    g_free(full);
    if (regular) {
      names.push_back(file.substr(0, file.size() - 4));
    }
  }
  g_dir_close(handle);
  std::sort(names.begin(), names.end());
  return names;
}

TerminalSettings::TerminalSettings() : kf_(g_key_file_new()) {}

TerminalSettings::~TerminalSettings() {
  if (kf_ != nullptr) {
    g_key_file_free(kf_);
  }
}

bool TerminalSettings::load_data(const std::string& text, std::string* error) {
  GKeyFile* fresh = g_key_file_new();
  GError* err = nullptr;
  if (!text.empty() &&
      !g_key_file_load_from_data(fresh, text.data(), text.size(),
                                 static_cast<GKeyFileFlags>(G_KEY_FILE_KEEP_COMMENTS | G_KEY_FILE_KEEP_TRANSLATIONS),
                                 &err)) {
    if (error != nullptr) {
      *error = err != nullptr && err->message != nullptr ? err->message : "not a settings file";
    }
    if (err != nullptr) {
      g_error_free(err);
    }
    g_key_file_free(fresh);
    return false;
  }
  g_key_file_free(kf_);
  kf_ = fresh;
  return true;
}

bool TerminalSettings::load_file(const std::string& path, std::string* error) {
  if (!g_file_test(path.c_str(), G_FILE_TEST_EXISTS)) {
    return load_data(std::string(), error);
  }
  gchar* contents = nullptr;
  gsize length = 0;
  GError* err = nullptr;
  if (!g_file_get_contents(path.c_str(), &contents, &length, &err)) {
    if (error != nullptr) {
      *error = err != nullptr && err->message != nullptr ? err->message : "cannot read " + path;
    }
    if (err != nullptr) {
      g_error_free(err);
    }
    return false;
  }
  const std::string text(contents != nullptr ? contents : "", length);
  g_free(contents);
  return load_data(text, error);
}

std::string TerminalSettings::to_data() const {
  gsize length = 0;
  gchar* data = g_key_file_to_data(kf_, &length, nullptr);
  std::string out(data != nullptr ? data : "", length);
  g_free(data);
  return out;
}

bool TerminalSettings::save_file(const std::string& path, std::string* error) const {
  gchar* dir = g_path_get_dirname(path.c_str());
  const int made = g_mkdir_with_parents(dir, 0700);
  g_free(dir);
  if (made != 0) {
    if (error != nullptr) {
      *error = "cannot create the folder for " + path;
    }
    return false;
  }
  ReplaceRequest request;
  request.mode_if_new = 0644;
  struct stat info {};
  if (lstat(path.c_str(), &info) == 0 && S_ISLNK(info.st_mode)) {
    char resolved[PATH_MAX];
    if (realpath(path.c_str(), resolved) != nullptr) {
      request.follow_symlink = true;
      request.symlink_targets.push_back(resolved);
    }
  }
  return replace_regular_file(path, to_data(), request, error);
}

bool TerminalSettings::has(const char* key) const { return g_key_file_has_key(kf_, kGroup, key, nullptr) != FALSE; }

std::string TerminalSettings::get_string(const char* key, const std::string& fallback) const {
  if (!has(key)) {
    return fallback;
  }
  gchar* value = g_key_file_get_string(kf_, kGroup, key, nullptr);
  if (value == nullptr) {
    return fallback;
  }
  std::string out = value;
  g_free(value);
  return out;
}

bool TerminalSettings::get_bool(const char* key, bool fallback) const {
  if (!has(key)) {
    return fallback;
  }
  GError* err = nullptr;
  const gboolean value = g_key_file_get_boolean(kf_, kGroup, key, &err);
  if (err != nullptr) {
    g_error_free(err);
    return fallback;
  }
  return value != FALSE;
}

long long TerminalSettings::get_int(const char* key, long long fallback) const {
  if (!has(key)) {
    return fallback;
  }
  GError* err = nullptr;
  const gint64 value = g_key_file_get_int64(kf_, kGroup, key, &err);
  if (err != nullptr) {
    g_error_free(err);
    return fallback;
  }
  return static_cast<long long>(value);
}

double TerminalSettings::get_double(const char* key, double fallback) const {
  if (!has(key)) {
    return fallback;
  }
  GError* err = nullptr;
  const gdouble value = g_key_file_get_double(kf_, kGroup, key, &err);
  if (err != nullptr) {
    g_error_free(err);
    return fallback;
  }
  return value;
}

void TerminalSettings::set_string(const char* key, const std::string& value) {
  g_key_file_set_string(kf_, kGroup, key, value.c_str());
}

void TerminalSettings::set_bool(const char* key, bool value) {
  g_key_file_set_boolean(kf_, kGroup, key, value ? TRUE : FALSE);
}

void TerminalSettings::set_int(const char* key, long long value) {
  g_key_file_set_int64(kf_, kGroup, key, static_cast<gint64>(value));
}

void TerminalSettings::remove(const char* key) {
  if (has(key)) {
    g_key_file_remove_key(kf_, kGroup, key, nullptr);
  }
}

TerminalBell parse_terminal_bell(const std::string& text) {
  TerminalBell bell;
  bell.urgent = false;
  std::size_t i = 0;
  while (i <= text.size()) {
    std::size_t j = text.find(',', i);
    if (j == std::string::npos) {
      j = text.size();
    }
    std::string token = text.substr(i, j - i);
    const std::size_t first = token.find_first_not_of(" \t");
    const std::size_t last = token.find_last_not_of(" \t");
    token = first == std::string::npos ? std::string() : token.substr(first, last - first + 1);
    if (token == "visual") {
      bell.visual = true;
    } else if (token == "urgent") {
      bell.urgent = true;
    } else if (token == "audible") {
      bell.audible = true;
    }
    i = j + 1;
  }
  return bell;
}

std::string terminal_bell_text(const TerminalBell& bell) {
  std::string out;
  auto add = [&](const char* word) {
    if (!out.empty()) {
      out += ",";
    }
    out += word;
  };
  if (bell.visual) {
    add("visual");
  }
  if (bell.urgent) {
    add("urgent");
  }
  if (bell.audible) {
    add("audible");
  }
  return out.empty() ? "none" : out;
}

long long clamp_terminal_history(long long lines) { return std::max(0LL, std::min(lines, 100000LL)); }

std::string terminal_group_digits(long long value) {
  const bool negative = value < 0;
  std::string digits = std::to_string(negative ? -value : value);
  std::string out;
  int count = 0;
  for (auto it = digits.rbegin(); it != digits.rend(); ++it) {
    if (count > 0 && count % 3 == 0) {
      out.insert(out.begin(), ',');
    }
    out.insert(out.begin(), *it);
    ++count;
  }
  return negative ? "-" + out : out;
}

std::string terminal_history_note(long long lines, int cols) {
  lines = clamp_terminal_history(lines);
  cols = std::max(cols, 1);
  if (lines == 0) {
    return "No history: lines that scroll off the top are gone.";
  }
  const double bytes = static_cast<double>(lines) * cols * 32.0 + static_cast<double>(lines) * 64.0;
  const double mb = bytes / (1024.0 * 1024.0);
  char amount[64];
  std::snprintf(amount, sizeof amount, "%.*f", mb < 10 ? 1 : 0, mb);
  std::string out = terminal_group_digits(lines) + (lines == 1 ? " line uses" : " lines uses") + " up to " +
                    amount + " MB of memory per window when full (" + std::to_string(cols) + " columns).";
  if (mb >= 100) {
    out += " Every window keeps its own.";
  }
  return out;
}

}  // namespace lcos
