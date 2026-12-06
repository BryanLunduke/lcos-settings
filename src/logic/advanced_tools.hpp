// SPDX-License-Identifier: GPL-3.0-or-later
// Which program the "Advanced" buttons on Network and Printers may start.
//
// On LCOS the stock tools are dpkg-diverted: /usr/bin/<tool> is a wrapper
// (cc-redirect) that opens Command Center, and the real program is
// /usr/bin/<tool>.lcos. Starting a wrapper from here would open Command
// Center again, so only a real program is ever returned.
#ifndef LCOS_LOGIC_ADVANCED_TOOLS_HPP
#define LCOS_LOGIC_ADVANCED_TOOLS_HPP

#include <string>

namespace lcos {

enum class AdvancedTool { Network, Printers };

struct AdvancedLaunch {
  // Absolute path of the program to start; empty when none is usable.
  std::string path;
  bool available() const { return !path.empty(); }
};

// Looks for the real program under `root` (empty for the real system; a test
// directory otherwise). The .lcos binary is preferred when it is an
// executable regular file. Otherwise the undiverted program is used, but only
// when it does not resolve to cc-redirect and is not a wrapper script or
// binary that names cc-redirect or lcos-settings. A wrapper alone, or nothing,
// gives an empty path.
AdvancedLaunch resolve_advanced_tool(AdvancedTool tool, const std::string& root = std::string());

// True when `path` is a cc-redirect wrapper (symlink target, or a file whose
// first 64 KiB names cc-redirect or lcos-settings).
bool is_redirect_wrapper(const std::string& path);

// resolve_advanced_tool() with the root from advanced_tools_root().
AdvancedLaunch advanced_launch_for(AdvancedTool tool);

// Root for advanced_launch_for(). Tests call set_advanced_tools_root();
// otherwise the root is empty, except that sample mode (screenshots) honours
// LCOS_SETTINGS_TOOLS_ROOT.
void set_advanced_tools_root(const std::string& root);
std::string advanced_tools_root();

// Plain-English tooltip for each state of the button.
std::string advanced_tool_tooltip(AdvancedTool tool, bool available);

}  // namespace lcos

#endif
