// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_LOGIC_DARK_STYLE_HPP
#define LCOS_LOGIC_DARK_STYLE_HPP

#include <string>

namespace lcos {

// The themes LCOS ships as its defaults (xsettings.xml ThemeName and
// xfwm4.xml theme).
inline constexpr const char* kLcosDefaultGtkTheme = "Clearlooks-Phenix";
inline constexpr const char* kLcosDefaultXfwmTheme = "Clearlooks";
inline constexpr const char* kLcosDarkGtkTheme = "LCOS Clearlooks Dark";

// The light themes that were in use before Dark style was turned on, kept in
// ~/.config/lcos-settings/dark-style.ini so they survive a restart of
// Command Center (for example after logging in again with Dark style on).
struct LightThemes {
  std::string gtk;
  std::string xfwm;
};

std::string dark_style_memory_path();
LightThemes load_light_themes(const std::string& path);
bool save_light_themes(const std::string& path, const LightThemes& themes);

// Which theme to go back to when Dark style is turned off. A remembered
// theme is used unless it is empty or is itself a dark theme; otherwise the
// LCOS default is used. For the GTK theme a remembered "Clearlooks" is also
// replaced by Clearlooks-Phenix, as before.
std::string restore_light_gtk_theme(const std::string& remembered);
std::string restore_light_xfwm_theme(const std::string& remembered);

}  // namespace lcos

#endif
