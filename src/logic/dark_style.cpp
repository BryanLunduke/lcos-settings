// SPDX-License-Identifier: GPL-3.0-or-later
#include "logic/dark_style.hpp"

#include "logic/atomic_file.hpp"

#include <glib.h>

#include <cctype>
#include <string>

namespace lcos {
namespace {

bool is_dark_name(const std::string& text) {
  std::string lower = text;
  for (char& c : lower) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return lower.find("dark") != std::string::npos;
}

std::string read_key(GKeyFile* keys, const char* key) {
  gchar* value = g_key_file_get_string(keys, "light-themes", key, nullptr);
  if (value == nullptr) {
    return {};
  }
  std::string out = value;
  g_free(value);
  return out;
}

}  // namespace

std::string dark_style_memory_path() {
  return std::string(g_get_user_config_dir()) + "/lcos-settings/dark-style.ini";
}

LightThemes load_light_themes(const std::string& path) {
  LightThemes out;
  GKeyFile* keys = g_key_file_new();
  if (g_key_file_load_from_file(keys, path.c_str(), G_KEY_FILE_NONE, nullptr)) {
    out.gtk = read_key(keys, "gtk");
    out.xfwm = read_key(keys, "xfwm4");
  }
  g_key_file_free(keys);
  return out;
}

bool save_light_themes(const std::string& path, const LightThemes& themes) {
  GKeyFile* keys = g_key_file_new();
  g_key_file_load_from_file(keys, path.c_str(), G_KEY_FILE_KEEP_COMMENTS, nullptr);
  g_key_file_set_string(keys, "light-themes", "gtk", themes.gtk.c_str());
  g_key_file_set_string(keys, "light-themes", "xfwm4", themes.xfwm.c_str());
  gsize length = 0;
  gchar* data = g_key_file_to_data(keys, &length, nullptr);
  bool ok = false;
  if (data != nullptr) {
    gchar* dir = g_path_get_dirname(path.c_str());
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    ReplaceRequest request;
    std::string error;
    ok = replace_regular_file(path, std::string(data, length), request, &error);
    g_free(data);
  }
  g_key_file_free(keys);
  return ok;
}

std::string restore_light_gtk_theme(const std::string& remembered) {
  if (remembered.empty() || remembered == "Clearlooks" || is_dark_name(remembered)) {
    return kLcosDefaultGtkTheme;
  }
  return remembered;
}

std::string restore_light_xfwm_theme(const std::string& remembered) {
  if (remembered.empty() || remembered == kLcosDarkGtkTheme || is_dark_name(remembered)) {
    return kLcosDefaultXfwmTheme;
  }
  return remembered;
}

}  // namespace lcos
