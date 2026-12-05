// SPDX-License-Identifier: GPL-3.0-or-later

#include "logic/power.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include <glib.h>

namespace lcos {

bool power_supply_type_is_battery(const std::string& type_file) {
  std::string text = type_file;
  while (!text.empty() &&
         std::isspace(static_cast<unsigned char>(text.back())) != 0) {
    text.pop_back();
  }
  std::size_t start = 0;
  while (start < text.size() &&
         std::isspace(static_cast<unsigned char>(text[start])) != 0) {
    ++start;
  }
  return text.substr(start) == "Battery";
}

unsigned brightness_delay_from_slider(int slider) {
  if (slider < 1) {
    return 9;
  }
  return std::max(9u, static_cast<unsigned>(slider) * 10u);
}

int brightness_slider_from_delay(unsigned stored) {
  if (stored <= 9) {
    return 0;
  }
  return static_cast<int>(stored / 10u);
}

bool backlight_directory_has_device(const std::string& sys_class_backlight) {
  GDir* dir = g_dir_open(sys_class_backlight.c_str(), 0, nullptr);
  if (dir == nullptr) {
    return false;
  }
  const bool any = g_dir_read_name(dir) != nullptr;
  g_dir_close(dir);
  return any;
}

std::string upower_kind_name(unsigned kind) {
  switch (kind) {
    case 1:
      return "Line power";
    case 2:
      return "Battery";
    case 3:
      return "UPS";
    case 4:
      return "Monitor";
    case 5:
      return "Mouse";
    case 6:
      return "Keyboard";
    case 7:
      return "PDA";
    case 8:
      return "Phone";
    case 9:
      return "Media player";
    case 10:
      return "Tablet";
    case 11:
      return "Computer";
    case 12:
      return "Gaming input";
    case 13:
      return "Pen";
    default:
      return "Unknown";
  }
}

std::string upower_state_name(unsigned state) {
  switch (state) {
    case 1:
      return "Charging";
    case 2:
      return "Discharging";
    case 3:
      return "Empty";
    case 4:
      return "Fully charged";
    case 5:
      return "Pending charge";
    case 6:
      return "Pending discharge";
    default:
      return "Unknown";
  }
}

std::string upower_technology_name(unsigned technology) {
  switch (technology) {
    case 1:
      return "Lithium ion";
    case 2:
      return "Lithium polymer";
    case 3:
      return "Lithium iron phosphate";
    case 4:
      return "Lead acid";
    case 5:
      return "Nickel cadmium";
    case 6:
      return "Nickel metal hydride";
    default:
      return "Unknown";
  }
}

std::string format_upower_duration(std::int64_t seconds) {
  if (seconds <= 0) {
    return {};
  }
  const auto hours = seconds / 3600;
  const auto minutes = (seconds % 3600) / 60;
  if (hours > 0) {
    return std::to_string(hours) + " h " + std::to_string(minutes) + " min";
  }
  if (minutes > 0) {
    return std::to_string(minutes) + " min";
  }
  return std::to_string(seconds) + " s";
}

std::vector<PowerChoice> power_choices(PowerChoiceKind kind, bool can_suspend, bool can_hibernate,
                                       bool can_hybrid, bool capabilities_known) {
  std::vector<PowerChoice> rows;
  auto add = [&](const char* id, const char* label) { rows.push_back({id, label}); };
  if (kind == PowerChoiceKind::Dpms) {
    add("Standby", "Standby");
    add("Suspend", "Suspend");
    return rows;
  }
  const bool suspend = !capabilities_known || can_suspend;
  const bool hibernate = !capabilities_known || can_hibernate;
  const bool hybrid = capabilities_known ? can_hybrid : kind != PowerChoiceKind::Inactivity;
  if (kind == PowerChoiceKind::Inactivity) {
    if (suspend) {
      add("1", "Suspend");
    }
    if (hibernate) {
      add("2", "Hibernate");
    }
    if (hybrid) {
      add("5", "Hybrid sleep");
    }
    return rows;
  }
  if (kind == PowerChoiceKind::Button) {
    add("0", "Do nothing");
    if (suspend) {
      add("1", "Suspend");
    }
    if (hibernate) {
      add("2", "Hibernate");
    }
    if (hybrid) {
      add("5", "Hybrid sleep");
    }
    add("4", "Shut down");
    add("3", "Ask");
    return rows;
  }
  add("0", "Switch off display");
  if (suspend) {
    add("1", "Suspend");
  }
  if (hibernate) {
    add("2", "Hibernate");
  }
  add("3", "Lock screen");
  add("4", "Do nothing");
  if (hybrid) {
    add("5", "Hybrid sleep");
  }
  add("6", "Shut down");
  return rows;
}

std::string format_upower_measure(double value, const char* unit) {
  if (!(value > 0.0) || unit == nullptr) {
    return {};
  }
  char buffer[64];
  std::snprintf(buffer, sizeof buffer, "%.2f %s", value, unit);
  return buffer;
}

std::vector<SaverTheme> scan_saver_themes(const std::vector<std::string>& application_roots) {
  std::vector<SaverTheme> themes;
  for (const auto& root : application_roots) {
    const std::string directory = root + "/screensavers";
    GDir* dir = g_dir_open(directory.c_str(), 0, nullptr);
    if (dir == nullptr) {
      continue;
    }
    std::vector<std::string> names;
    while (const char* name = g_dir_read_name(dir)) {
      names.emplace_back(name);
    }
    g_dir_close(dir);
    std::sort(names.begin(), names.end());
    for (const auto& file : names) {
      if (file.size() <= 8 || file.compare(file.size() - 8, 8, ".desktop") != 0) {
        continue;
      }
      SaverTheme theme;
      theme.id = "screensavers-" + file.substr(0, file.size() - 8);
      bool seen = false;
      for (const auto& have : themes) {
        seen = seen || have.id == theme.id;
      }
      if (seen) {
        continue;
      }
      GKeyFile* key_file = g_key_file_new();
      const std::string path = directory + "/" + file;
      if (!g_key_file_load_from_file(key_file, path.c_str(), G_KEY_FILE_NONE, nullptr)) {
        g_key_file_free(key_file);
        continue;
      }
      gchar* exec = g_key_file_get_string(key_file, "Desktop Entry", "Exec", nullptr);
      gchar* label = g_key_file_get_locale_string(key_file, "Desktop Entry", "Name", nullptr, nullptr);
      if (exec != nullptr && exec[0] != '\0') {
        theme.name = label != nullptr && label[0] != '\0' ? label : theme.id;
        themes.push_back(theme);
      }
      g_free(exec);
      g_free(label);
      g_key_file_free(key_file);
    }
  }
  std::stable_sort(themes.begin(), themes.end(),
                   [](const SaverTheme& a, const SaverTheme& b) { return a.name < b.name; });
  return themes;
}

int saver_mode_from_stored(int stored) {
  if (stored == kSaverModeRandom || stored == kSaverModeSingle) {
    return stored;
  }
  return kSaverModeBlank;
}

std::vector<std::string> saver_theme_list_for(int mode, const std::string& single,
                                              const std::vector<SaverTheme>& themes,
                                              const std::vector<std::string>& current) {
  if (mode == kSaverModeRandom) {
    std::vector<std::string> ids;
    for (const auto& theme : themes) {
      ids.push_back(theme.id);
    }
    return ids;
  }
  if (mode == kSaverModeSingle) {
    if (!single.empty()) {
      return {single};
    }
    if (!themes.empty()) {
      return {themes.front().id};
    }
  }
  return current;
}

}  // namespace lcos
