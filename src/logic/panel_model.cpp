// SPDX-License-Identifier: GPL-3.0-or-later

#include "logic/panel_model.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace lcos {
namespace {

int position_code(const std::string& position) {
  const auto mark = position.find("p=");
  if (mark == std::string::npos) {
    return -1;
  }
  const char* text = position.c_str() + mark + 2;
  if (*text == '\0' || (*text != '-' && (*text < '0' || *text > '9'))) {
    return -1;
  }
  return std::atoi(text);
}

}  // namespace

PanelEdge edge_from_position(const std::string& position, int mode) {
  const bool vertical = mode == 1 || mode == 2;
  switch (position_code(position)) {
    case 1:  // E
    case 3:  // EC
      return PanelEdge::Right;
    case 5:  // W
    case 7:  // WC
      return PanelEdge::Left;
    case 9:   // NC
    case 11:  // N
      return PanelEdge::Top;
    case 10:  // SC
    case 12:  // S
      return PanelEdge::Bottom;
    case 2:  // NE
      return vertical ? PanelEdge::Right : PanelEdge::Top;
    case 4:  // SE
      return vertical ? PanelEdge::Right : PanelEdge::Bottom;
    case 6:  // NW
      return vertical ? PanelEdge::Left : PanelEdge::Top;
    case 8:  // SW
      return vertical ? PanelEdge::Left : PanelEdge::Bottom;
    default:
      return PanelEdge::Unknown;
  }
}

int mode_for_edge(PanelEdge edge, int current_mode) {
  if (edge == PanelEdge::Left || edge == PanelEdge::Right) {
    return current_mode == 1 || current_mode == 2 ? current_mode : 1;
  }
  return 0;
}

std::string position_for_edge(PanelEdge edge) {
  // Top and bottom start at the left, like XFCE's own default panel
  // (p=6); left and right start at the top.
  int code = 8;
  switch (edge) {
    case PanelEdge::Top:
      code = 6;  // NW
      break;
    case PanelEdge::Bottom:
      code = 8;  // SW
      break;
    case PanelEdge::Left:
      code = 6;  // NW, with a vertical mode
      break;
    case PanelEdge::Right:
      code = 2;  // NE, with a vertical mode
      break;
    case PanelEdge::Unknown:
      code = 8;
      break;
  }
  return "p=" + std::to_string(code) + ";x=0;y=0";
}

const char* edge_label(PanelEdge edge) {
  switch (edge) {
    case PanelEdge::Top:
      return "Top";
    case PanelEdge::Bottom:
      return "Bottom";
    case PanelEdge::Left:
      return "Left";
    case PanelEdge::Right:
      return "Right";
    case PanelEdge::Unknown:
      return "Other";
  }
  return "Other";
}

int clamp_panel_size(int size) { return std::max(16, std::min(128, size)); }

int clamp_panel_length(int length) { return std::max(1, std::min(100, length)); }

int clamp_panel_opacity(int opacity) { return std::max(0, std::min(100, opacity)); }

int clamp_panel_autohide(int behavior) { return std::max(0, std::min(2, behavior)); }

PluginEdit shift_plugin(const std::vector<int>& ids, int index, int delta) {
  PluginEdit edit;
  edit.ids = ids;
  const int target = index + delta;
  if (delta == 0 || index < 0 || target < 0 || index >= static_cast<int>(ids.size()) ||
      target >= static_cast<int>(ids.size())) {
    return edit;
  }
  std::swap(edit.ids[static_cast<std::size_t>(index)], edit.ids[static_cast<std::size_t>(target)]);
  edit.ok = true;
  return edit;
}

PluginEdit drop_plugin(const std::vector<int>& ids, int index) {
  PluginEdit edit;
  edit.ids = ids;
  if (index < 0 || index >= static_cast<int>(ids.size())) {
    return edit;
  }
  edit.ids.erase(edit.ids.begin() + index);
  edit.ok = true;
  return edit;
}

int allocate_plugin_id(const std::vector<int>& used) {
  int next = 1;
  for (int id : used) {
    next = std::max(next, id + 1);
  }
  return next;
}

const std::vector<std::pair<std::string, std::string>>& panel_plugin_choices() {
  static const std::vector<std::pair<std::string, std::string>> choices = {
      {"separator", "Separator"},
      {"launcher", "Launcher"},
      {"applicationsmenu", "Applications Menu"},
      {"tasklist", "Window Buttons"},
      {"systray", "Status Tray"},
      {"clock", "Clock"},
      {"showdesktop", "Show Desktop"},
      {"actions", "Action Buttons"},
      {"directorymenu", "Directory Menu"},
      {"windowmenu", "Window Menu"},
      {"pulseaudio", "PulseAudio"},
      {"notification-plugin", "Notifications"},
      {"power-manager-plugin", "Power Manager"},
      {"whiskermenu", "Whisker Menu"},
  };
  return choices;
}

std::string panel_plugin_title(const std::string& name) {
  std::string folded = name;
  for (char& c : folded) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  for (const auto& choice : panel_plugin_choices()) {
    if (choice.first == folded || choice.first == name) {
      return choice.second;
    }
  }
  if (folded == "pager") {
    return "Pager";
  }
  if (name.empty()) {
    return "Item";
  }
  return name;
}

std::string desktop_entry_name(const std::string& desktop_text) {
  bool in_entry = false;
  std::size_t start = 0;
  while (start <= desktop_text.size()) {
    std::size_t end = desktop_text.find('\n', start);
    if (end == std::string::npos) {
      end = desktop_text.size();
    }
    std::string line = desktop_text.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (!line.empty() && line[0] == '[') {
      in_entry = line == "[Desktop Entry]";
    } else if (in_entry && line.compare(0, 5, "Name=") == 0) {
      return line.substr(5);
    }
    start = end + 1;
  }
  return "";
}

std::string launcher_title(const std::vector<std::string>& entry_names) {
  for (const auto& name : entry_names) {
    if (!name.empty()) {
      return entry_names.size() > 1 ? "Launcher: " + name + " and more" : "Launcher: " + name;
    }
  }
  return "Launcher";
}

}  // namespace lcos
