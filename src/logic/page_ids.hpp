// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_LOGIC_PAGE_IDS_HPP
#define LCOS_LOGIC_PAGE_IDS_HPP

#include <string>
#include <vector>

namespace lcos {

// The sidebar ids `lcos-settings --page=ID` accepts, in sidebar order.
// Wrappers for the XFCE dialogs use these, so they are a public interface:
// keep old ids working when a page is renamed.
const std::vector<std::string>& page_ids();

// Canonical "page" or "page/section" for an id, an alias such as "wifi" or
// "screensaver", or an XFCE dialog name such as "xfce4-display-settings".
// Unknown text gives "overview".
std::string resolve_page_id(const std::string& requested);

// What the command line asked for. Arguments XFCE passes to its own dialogs
// (-d, --dialog, --socket-id N, -s N, --display D, --enable-debug) are skipped.
struct CommandLine {
  std::string page;
  bool display_minimal = false;
  bool help = false;
  bool list_pages = false;
  bool bt_agent = false;
  // --connection=UUID (or --connection UUID): a saved NetworkManager
  // connection to select. It implies --page=network when no page is given.
  std::string connection;
};

CommandLine parse_command_line(const std::vector<std::string>& args);

// Sidebar search: true when every space-separated word of `query` is in
// `haystack` (both already lowercase). An empty query matches.
bool search_query_matches(const std::string& haystack, const std::string& query);

// The tab of a page that best holds what the sidebar search asked for
// ("sticky" is on Accessibility's Keyboard tab), or "" when no tab stands
// out. query is lowercase. Search opens "page/tab" with it (TEST-PASS L2).
std::string search_section(const std::string& page_id, const std::string& query);

}  // namespace lcos

#endif
