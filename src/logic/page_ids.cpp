// SPDX-License-Identifier: GPL-3.0-or-later

#include "logic/page_ids.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

namespace lcos {
namespace {

std::string lower(std::string text) {
  for (char& character : text) {
    character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
  }
  return text;
}

// Aliases and XFCE program names. The right side is a canonical id, with an
// optional section (a tab title on that page).
const std::vector<std::pair<std::string, std::string>>& aliases() {
  static const std::vector<std::pair<std::string, std::string>> table = {
      {"", "overview"},
      {"home", "overview"},
      {"settings", "overview"},
      {"settings-manager", "overview"},
      {"xfce4-settings-manager", "overview"},
      {"xfce-settings-manager", "overview"},
      {"look", "appearance"},
      {"theme", "appearance"},
      {"xfce4-appearance-settings", "appearance"},
      {"xfce-ui-settings", "appearance"},
      {"backdrop", "desktop"},
      {"wallpaper", "desktop"},
      {"xfdesktop-settings", "desktop"},
      {"xfce-backdrop-settings", "desktop"},
      {"wm", "window-manager"},
      {"windows", "window-manager"},
      {"xfwm4-settings", "window-manager"},
      {"xfce-wm-settings", "window-manager"},
      {"tweaks", "window-tweaks"},
      {"wm-tweaks", "window-tweaks"},
      {"xfwm4-tweaks-settings", "window-tweaks"},
      {"xfce-wmtweaks-settings", "window-tweaks"},
      {"notify", "notifications"},
      {"xfce4-notifyd-config", "notifications"},
      {"xfce4-display-settings", "display"},
      {"xfce-display-settings", "display"},
      {"displays", "display"},
      {"monitor", "display"},
      {"screen", "display"},
      {"audio", "sound"},
      {"volume", "sound"},
      {"mixer", "sound"},
      {"pavucontrol", "sound"},
      {"printer", "printers"},
      {"printing", "printers"},
      {"cups", "printers"},
      {"system-config-printer", "printers"},
      {"battery", "power"},
      {"xfce4-power-manager-settings", "power"},
      {"screensaver", "power/system"},
      {"screen-saver", "power/system"},
      {"lock", "power/system"},
      {"xfce4-screensaver-preferences", "power/system"},
      {"keyboard-layout", "keyboard"},
      {"xfce4-keyboard-settings", "keyboard"},
      {"xfce-keyboard-settings", "keyboard"},
      {"touchpad", "mouse"},
      {"pointer", "mouse"},
      {"keyboard-mouse", "mouse"},
      {"xfce4-mouse-settings", "mouse"},
      {"xfce-mouse-settings", "mouse"},
      {"media", "removable-media"},
      {"removable", "removable-media"},
      {"thunar-volman-settings", "removable-media"},
      {"wifi", "network"},
      {"wi-fi", "network"},
      {"wireless", "network"},
      {"wired", "network"},
      {"ethernet", "network"},
      {"vpn", "network"},
      {"nm-connection-editor", "network"},
      {"bt", "bluetooth"},
      {"blueman", "bluetooth"},
      {"blueman-manager", "bluetooth"},
      {"blueman-adapters", "bluetooth"},
      {"datetime", "date-time"},
      {"date", "date-time"},
      {"time", "date-time"},
      {"clock", "date-time"},
      {"locale", "language"},
      {"region", "language"},
      {"user", "users"},
      {"accounts", "users"},
      {"session", "startup"},
      {"autostart", "startup"},
      {"xfce4-session-settings", "startup"},
      {"xfce-session-settings", "startup"},
      {"default-applications", "default-software"},
      {"mime", "default-software"},
      {"xfce4-mime-settings", "default-software"},
      {"a11y", "accessibility"},
      {"lunduke-terminal", "terminal"},
      {"org.lunduke.lunduketerminal", "terminal"},
      {"xfce4-accessibility-settings", "accessibility"},
  };
  return table;
}

bool takes_value(const std::string& option) {
  return option == "--socket-id" || option == "-s" || option == "--display" ||
         option == "--screen" || option == "--class" || option == "--name";
}

}  // namespace

const std::vector<std::string>& page_ids() {
  static const std::vector<std::string> ids = {
      "overview",      "appearance",      "desktop",   "window-manager", "window-tweaks",
      "notifications", "panel",           "terminal",  "display",   "sound",          "printers",
      "power",         "keyboard",        "mouse",     "removable-media", "network",
      "bluetooth",     "date-time",       "language",  "users",          "startup",
      "default-software", "accessibility",
  };
  return ids;
}

std::string resolve_page_id(const std::string& requested) {
  std::string page = lower(requested);
  std::string section;
  const auto slash = requested.find('/');
  if (slash != std::string::npos) {
    page = lower(requested.substr(0, slash));
    section = requested.substr(slash + 1);
  }
  if (page.size() > 8 && page.compare(page.size() - 8, 8, ".desktop") == 0) {
    page.resize(page.size() - 8);
  }
  const auto& ids = page_ids();
  if (std::find(ids.begin(), ids.end(), page) != ids.end()) {
    return section.empty() ? page : page + "/" + section;
  }
  for (const auto& alias : aliases()) {
    if (alias.first == page) {
      if (section.empty()) {
        return alias.second;
      }
      const auto own = alias.second.find('/');
      return (own == std::string::npos ? alias.second : alias.second.substr(0, own)) + "/" + section;
    }
  }
  return "overview";
}

CommandLine parse_command_line(const std::vector<std::string>& args) {
  CommandLine line;
  bool have_page = false;
  for (std::size_t i = 1; i < args.size(); ++i) {
    const std::string& arg = args[i];
    if (arg == "--display-minimal" || arg == "--minimal") {
      line.display_minimal = true;
    } else if (arg == "--page" || arg == "-p") {
      if (i + 1 < args.size()) {
        line.page = args[++i];
        have_page = true;
      }
    } else if (arg.compare(0, 7, "--page=") == 0) {
      line.page = arg.substr(7);
      have_page = true;
    } else if (arg == "--help" || arg == "-h") {
      line.help = true;
    } else if (arg == "--list-pages") {
      line.list_pages = true;
    } else if (arg == "--bt-agent") {
      line.bt_agent = true;
    } else if (arg == "--connection") {
      if (i + 1 < args.size()) {
        line.connection = args[++i];
      }
    } else if (arg.compare(0, 13, "--connection=") == 0) {
      line.connection = arg.substr(13);
    } else if (takes_value(arg)) {
      ++i;
    } else if (!arg.empty() && arg[0] == '-') {
      // -d, --dialog, --socket-id=N, --enable-debug and anything else XFCE
      // hands its own dialogs. They mean nothing here.
    } else if (!arg.empty() && !have_page) {
      line.page = arg;
      have_page = true;
    }
  }
  if (have_page) {
    line.page = resolve_page_id(line.page);
  }
  if (!line.connection.empty() && !have_page) {
    line.page = "network";
  }
  return line;
}

bool search_query_matches(const std::string& haystack, const std::string& query) {
  std::size_t start = 0;
  bool any = false;
  while (start <= query.size()) {
    std::size_t end = query.find(' ', start);
    if (end == std::string::npos) {
      end = query.size();
    }
    const std::string word = query.substr(start, end - start);
    if (!word.empty()) {
      any = true;
      if (haystack.find(word) == std::string::npos) {
        return false;
      }
    }
    start = end + 1;
  }
  (void)any;
  return true;
}

namespace {

struct SectionWords {
  const char* page;
  const char* section;
  const char* words;
};

// Tab names as the pages show them, with the words for what is on each
// tab. On a tie the first tab listed wins.
const SectionWords kSectionWords[] = {
    {"accessibility", "Assistive Technologies", "assistive technologies screen reader readers magnifier orca"},
    {"accessibility", "Keyboard", "sticky keys slow keys bounce keys keyboard"},
    {"accessibility", "Mouse", "mouse keys emulation pointer find the pointer location"},
    {"desktop", "Background", "wallpaper background picture image slideshow"},
    {"desktop", "Icons", "icons desktop icons label font"},
    {"desktop", "Menus", "menus menu right click middle click"},
    {"window-manager", "Focus", "focus model click to focus follows mouse new window raise"},
    {"window-manager", "Keyboard", "keyboard shortcuts shortcut keys"},
    {"window-manager", "Advanced", "advanced title bar buttons button layout snap snapping double click hide content"},
    {"window-tweaks", "Cycling", "cycling cycle alt+tab alt tab switching minimized"},
    {"window-tweaks", "Focus", "focus stealing raise raised"},
    {"window-tweaks", "Accessibility",
     "accessibility grab move moving tile tiling edge resistance roll rollup maximized frame title urgent urgency "
     "blink attention"},
    {"window-tweaks", "Placement", "placement place smart center"},
    {"window-tweaks", "Compositor",
     "compositor compositing effects shadows shadow previews opacity transparency zoom unredirect full-screen"},
    {"notifications", "General", "do not disturb quiet mute sounds percent"},
    {"notifications", "Appearance", "theme look position size timeout fade slide width text"},
    {"notifications", "Applications", "applications per-application app"},
    {"notifications", "Log", "log history"},
    {"power", "General", "general buttons power button sleep button hibernate button brightness keys step tray icon"},
    {"power", "System",
     "system sleep mode suspend hibernate lid laptop power profile critical screensaver screen saver lock locking "
     "logind"},
    {"power", "Display", "display power management dpms blank blanking brightness reduction"},
    {"power", "Devices", "devices battery batteries charge upower"},
    {"removable-media", "Storage", "storage usb mount automount drive blank cd dvd"},
    {"removable-media", "Multimedia", "multimedia audio cd video dvd blu-ray music player autorun"},
    {"removable-media", "Cameras", "cameras camera digital photos"},
    {"removable-media", "Printers", "printers printer"},
    {"removable-media", "Input Devices", "input devices keyboards mice mouse tablets tablet"},
    {"startup", "Autostart", "autostart applications startup"},
    {"startup", "Session", "session login logout suspend hibernate switch user saved chooser gnome kde"},
    {"default-software", "Utilities", "utilities browser mail terminal file manager"},
    {"default-software", "Others", "others mime file types"},
};

}  // namespace

std::string search_section(const std::string& page_id, const std::string& query) {
  std::vector<std::string> words;
  std::size_t start = 0;
  while (start <= query.size()) {
    std::size_t end = query.find(' ', start);
    if (end == std::string::npos) {
      end = query.size();
    }
    if (end > start) {
      words.push_back(query.substr(start, end - start));
    }
    start = end + 1;
  }
  if (words.empty()) {
    return {};
  }
  std::string best;
  int best_score = 0;
  for (const auto& entry : kSectionWords) {
    if (page_id != entry.page) {
      continue;
    }
    const std::string hay = std::string(" ") + entry.words + " ";
    int score = 0;
    for (const auto& word : words) {
      if (hay.find(" " + word + " ") != std::string::npos) {
        score += 2;  // a whole word
      } else if (hay.find(word) != std::string::npos) {
        score += 1;  // the start of one, as typed so far
      }
    }
    if (score > best_score) {
      best_score = score;
      best = entry.section;
    }
  }
  return best;
}

}  // namespace lcos
