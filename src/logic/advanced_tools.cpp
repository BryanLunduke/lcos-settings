// SPDX-License-Identifier: GPL-3.0-or-later
#include "logic/advanced_tools.hpp"

#include "i18n.hpp"
#include "logic/sample.hpp"

#include <glib.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <fstream>
#include <iterator>
#include <optional>

namespace lcos {
namespace {

std::optional<std::string>& root_override() {
  static std::optional<std::string> value;
  return value;
}

// The only places a real program may be: full paths, so that the scan which
// keeps bare program names out of the source (test_no_external_settings_programs)
// stays strict. This file is the one place allowed to hold them.
const char* const kNetworkReal = "/usr/bin/nm-connection-editor.lcos";
const char* const kNetworkPlain = "/usr/bin/nm-connection-editor";
const char* const kPrintersReal = "/usr/bin/system-config-printer.lcos";
const char* const kPrintersPlain = "/usr/bin/system-config-printer";

bool executable_file(const std::string& path) {
  struct stat info;
  if (::stat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) {
    return false;
  }
  return ::access(path.c_str(), X_OK) == 0;
}

std::string base_name(const std::string& path) {
  const auto slash = path.rfind('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

}  // namespace

bool is_redirect_wrapper(const std::string& path) {
  char resolved[PATH_MAX];
  if (::realpath(path.c_str(), resolved) != nullptr) {
    const std::string name = base_name(resolved);
    if (name == "cc-redirect" || name == "lcos-settings") {
      return true;
    }
  }
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return true;  // cannot inspect it, so do not run it
  }
  std::string head(65536, '\0');
  in.read(&head[0], static_cast<std::streamsize>(head.size()));
  head.resize(static_cast<size_t>(in.gcount()));
  return head.find("cc-redirect") != std::string::npos ||
         head.find("lcos-settings") != std::string::npos;
}

AdvancedLaunch resolve_advanced_tool(AdvancedTool tool, const std::string& root) {
  const std::string real = root + (tool == AdvancedTool::Network ? kNetworkReal : kPrintersReal);
  const std::string plain = root + (tool == AdvancedTool::Network ? kNetworkPlain : kPrintersPlain);
  AdvancedLaunch launch;
  if (executable_file(real)) {
    if (!is_redirect_wrapper(real)) {
      launch.path = real;
    }
    return launch;  // a diverted tool: never fall back past a bad .lcos
  }
  if (executable_file(plain) && !is_redirect_wrapper(plain)) {
    launch.path = plain;
  }
  return launch;
}

void set_advanced_tools_root(const std::string& root) { root_override() = root; }

std::string advanced_tools_root() {
  if (root_override().has_value()) {
    return *root_override();
  }
  if (settings_sample()) {
    const char* value = g_getenv("LCOS_SETTINGS_TOOLS_ROOT");
    if (value != nullptr) {
      return value;
    }
  }
  return std::string();
}

AdvancedLaunch advanced_launch_for(AdvancedTool tool) {
  return resolve_advanced_tool(tool, advanced_tools_root());
}

std::string advanced_tool_tooltip(AdvancedTool tool, bool available) {
  if (tool == AdvancedTool::Network) {
    return available ? _("Open the full network connection editor")
                     : _("Advanced network tools aren't installed");
  }
  return available ? _("Open the full printer settings program")
                   : _("Advanced printer tools aren't installed");
}

}  // namespace lcos
