// SPDX-License-Identifier: GPL-3.0-or-later

#include "logic/dark_style.hpp"

#include <glib.h>

#include <iostream>
#include <string>

int run_dark_style_logic_tests() {
  using namespace lcos;
  int failures = 0;
  auto check = [&](bool ok, const std::string& what) {
    if (!ok) {
      ++failures;
      std::cerr << "dark style check failed: " << what << '\n';
    }
  };

  // Nothing remembered: the LCOS defaults come back, not xfwm4 "Default".
  check(restore_light_xfwm_theme("") == "Clearlooks", "no remembered borders -> Clearlooks");
  check(restore_light_gtk_theme("") == "Clearlooks-Phenix",
        "no remembered GTK theme -> Clearlooks-Phenix");
  // The remembered theme is itself the dark theme.
  check(restore_light_xfwm_theme("LCOS Clearlooks Dark") == "Clearlooks",
        "dark borders remembered -> Clearlooks");
  check(restore_light_gtk_theme("LCOS Clearlooks Dark") == "Clearlooks-Phenix",
        "dark GTK theme remembered -> Clearlooks-Phenix");
  // A remembered light theme is kept.
  check(restore_light_xfwm_theme("Kokodi") == "Kokodi", "remembered borders kept");
  check(restore_light_gtk_theme("Adwaita") == "Adwaita", "remembered GTK theme kept");
  check(restore_light_gtk_theme("Clearlooks") == "Clearlooks-Phenix",
        "Clearlooks GTK theme -> Clearlooks-Phenix, as before");

  // The saved file survives a reload, which is what a restart does.
  gchar* dir = g_dir_make_tmp("lcos-dark-style-XXXXXX", nullptr);
  check(dir != nullptr, "temporary directory");
  if (dir != nullptr) {
    const std::string path = std::string(dir) + "/lcos-settings/dark-style.ini";
    const LightThemes none = load_light_themes(path);
    check(none.gtk.empty() && none.xfwm.empty(), "missing file reads as nothing remembered");
    check(save_light_themes(path, LightThemes{"Clearlooks-Phenix", "Clearlooks"}), "save");
    const LightThemes back = load_light_themes(path);
    check(back.gtk == "Clearlooks-Phenix" && back.xfwm == "Clearlooks", "reload saved themes");
    check(save_light_themes(path, LightThemes{"Adwaita", "Kokodi"}), "save again");
    const LightThemes again = load_light_themes(path);
    check(again.gtk == "Adwaita" && again.xfwm == "Kokodi", "reload replaced themes");
    unlink(path.c_str());
    rmdir((std::string(dir) + "/lcos-settings").c_str());
    rmdir(dir);
    g_free(dir);
  }
  return failures;
}
