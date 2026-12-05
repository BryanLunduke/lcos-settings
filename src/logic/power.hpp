// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_LOGIC_POWER_HPP
#define LCOS_LOGIC_POWER_HPP

#include <cstdint>
#include <string>
#include <vector>

namespace lcos {

// /sys/class/power_supply/*/type, including a trailing newline.
bool power_supply_type_is_battery(const std::string& type_file);

// xfce4-power-manager stores the dim timeout as MAX(9, 10 * slider).
// Slider 0 is "Never" and is stored as the minimum, 9 seconds.
unsigned brightness_delay_from_slider(int slider);
int brightness_slider_from_delay(unsigned stored);

// True when the directory contains at least one backlight device name.
bool backlight_directory_has_device(const std::string& sys_class_backlight);

std::string upower_kind_name(unsigned kind);
std::string upower_state_name(unsigned state);
std::string upower_technology_name(unsigned technology);
// UPower times are seconds. Zero and negative mean unknown.
std::string format_upower_duration(std::int64_t seconds);
std::string format_upower_measure(double value, const char* unit);

// One row in an xfce4-power-manager combo. id is the uint xfpm stores, or the
// DPMS sleep-mode string.
struct PowerChoice {
  std::string id;
  std::string label;
};

enum class PowerChoiceKind { Inactivity, Button, Lid, Dpms };

// Inactivity offers only Suspend, Hibernate, and Hybrid, and only when the
// matching elogind capability is known to work. DPMS offers Standby and
// Suspend. "Off" is not listed: xfpm treats it as Suspend.
// When capabilities_known is false, inactivity still omits Do nothing, Ask,
// and Shutdown, which xfpm ignores on that key.
std::vector<PowerChoice> power_choices(PowerChoiceKind kind, bool can_suspend, bool can_hibernate,
                                       bool can_hybrid, bool capabilities_known);

// xfce4-screensaver /saver/mode. Single uses the first id in /saver/themes/list.
inline constexpr int kSaverModeBlank = 0;
inline constexpr int kSaverModeRandom = 1;
inline constexpr int kSaverModeSingle = 2;

struct SaverTheme {
  std::string id;    // "screensavers-" + desktop file stem, as xfce4-screensaver names it
  std::string name;  // Name= from the desktop file
};

// Reads <root>/screensavers/*.desktop for each applications root. The first
// root with an id wins. Sorted by name. Hidden=true is ignored on purpose:
// the stock theme files set it to stay out of the menu, not to be disabled.
std::vector<SaverTheme> scan_saver_themes(const std::vector<std::string>& application_roots);
// Unknown stored values are blank, which is what xfce4-screensaver does.
int saver_mode_from_stored(int stored);
// The /saver/themes/list to store for a mode. Random keeps every theme,
// single keeps the chosen one, blank keeps the list as it was.
std::vector<std::string> saver_theme_list_for(int mode, const std::string& single,
                                              const std::vector<SaverTheme>& themes,
                                              const std::vector<std::string>& current);

}  // namespace lcos

#endif
