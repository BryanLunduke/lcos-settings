// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_LOGIC_PANEL_MODEL_HPP
#define LCOS_LOGIC_PANEL_MODEL_HPP

#include <string>
#include <utility>
#include <vector>

namespace lcos {

// Screen-edge codes stored in xfce4-panel's position string (p=N;x=;y=).
enum class PanelEdge { Top, Bottom, Left, Right, Unknown };

// xfce4-panel's "p=N" is its SnapPosition: 1 E, 2 NE, 3 EC, 4 SE, 5 W,
// 6 NW, 7 WC, 8 SW, 9 NC, 10 SC, 11 N, 12 S. A corner is on the top or
// bottom edge for a horizontal panel and on the left or right edge for a
// vertical one, so the panel's mode (0 horizontal, 1 vertical, 2 deskbar)
// decides (TEST-PASS M8).
PanelEdge edge_from_position(const std::string& position, int mode = 0);
std::string position_for_edge(PanelEdge edge);
// The mode to write with an edge: horizontal for top and bottom; a
// vertical or deskbar mode is kept for left and right.
int mode_for_edge(PanelEdge edge, int current_mode);
const char* edge_label(PanelEdge edge);

int clamp_panel_size(int size);
int clamp_panel_length(int length);
int clamp_panel_opacity(int opacity);
int clamp_panel_autohide(int behavior);

struct PluginEdit {
  bool ok = false;
  std::vector<int> ids;
};

PluginEdit shift_plugin(const std::vector<int>& ids, int index, int delta);
PluginEdit drop_plugin(const std::vector<int>& ids, int index);
int allocate_plugin_id(const std::vector<int>& used);

// Plugins offered by Add. The pager is omitted; workspaces stay hidden.
const std::vector<std::pair<std::string, std::string>>& panel_plugin_choices();
std::string panel_plugin_title(const std::string& name);
// TEST-PASS L41: "Launcher: Firefox" from the launcher's first .desktop
// entry (its Name= in [Desktop Entry]); plain "Launcher" when unknown.
std::string desktop_entry_name(const std::string& desktop_text);
std::string launcher_title(const std::vector<std::string>& entry_names);

}  // namespace lcos

#endif
