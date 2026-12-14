// SPDX-License-Identifier: GPL-3.0-or-later
// Plain-English row text, status pills, and footer choices for the 1.1
// polish pass. Technical detail (security suites, MAC addresses, IPP and
// daemon names) goes to tooltips, never the first line.
#ifndef LCOS_LOGIC_UI_COPY_HPP
#define LCOS_LOGIC_UI_COPY_HPP

#include "logic/bluetooth_model.hpp"
#include "logic/network_model.hpp"
#include "logic/printers.hpp"

#include <string>
#include <vector>

namespace lcos {

// Pills use the theme: Neutral is grey, On the selected blue, Busy blue text,
// Paused the existing amber. No other colours.
enum class PillTone { Neutral, On, Busy, Paused };

struct Pill {
  std::string text;
  PillTone tone = PillTone::Neutral;
};

bool operator==(const Pill& a, const Pill& b);

// Wi-Fi: "Connected · 5 GHz", "Open network · 2.4 GHz",
// "Sign-in required · 5 GHz", "Password required · 6 GHz", "Saved · 5 GHz".
std::string wifi_row_summary(const WifiNetwork& network);
// "WPA3 Personal · signal 31% · 6 GHz": the detail the first line drops.
std::string wifi_row_tooltip(const WifiNetwork& network);
std::vector<Pill> wifi_pills(const WifiNetwork& network);

// Wired and Wi-Fi status rows: a name and one pill.
std::string link_kind_label(const NetLink& link);
std::string link_title(const NetLink& link);
Pill link_pill(const NetLink& link);

// Saved connections: "Wi-Fi · Joins automatically".
std::string connection_row_summary(const NetConnection& connection);
std::vector<Pill> connection_pills(const NetConnection& connection);

// Printers: Default first, then Ready, Printing, Paused, or Stopped.
std::vector<Pill> printer_pills(const PrinterRecord& printer);
std::string printer_row_tooltip(const PrinterRecord& printer);
// The printer's own description, unless it only repeats a pill.
std::string printer_row_detail(const PrinterRecord& printer);
Pill job_pill(const PrintJob& job);
// "Printing on Office · lcos".
std::string job_row_summary(const PrintJob& job);
bool job_can_cancel(const PrintJob& job);

// Bluetooth: Connected or Paired, then Trusted. No MAC on the row.
std::vector<Pill> bluetooth_pills(const BtDevice& device);
std::string bluetooth_row_summary(const BtDevice& device);
std::string bluetooth_row_tooltip(const BtDevice& device);
// "004821" becomes "004 821" for the pairing-code dialog.
std::string bluetooth_code_display(const std::string& code);

// Power: minutes as words. 0 is the zero_word ("Never", "At once").
std::string minutes_text(int minutes, const char* zero_word);
// Reads "Never", "15", "15 min", "15 minutes", "1 minute". False if not.
bool parse_minutes_text(const std::string& text, const char* zero_word, int* minutes);

// Footer. Pages whose controls take effect at once show Close (as Overview
// does) whenever nothing on any page is pending.
bool page_is_live(const std::string& page_id);
bool footer_close_only(int pending_changes, const std::string& page_id);
// A live page's own footer sentence while nothing is pending, in place of
// "Changes on this page take effect right away." Empty for the shared one.
std::string live_page_status(const std::string& page_id);

// --page=PAGE/SECTION: a card title matches when its letters and digits
// start with the section's, ignoring case ("wifi" opens "Wi-Fi").
bool section_title_matches(const std::string& title, const std::string& section);

}  // namespace lcos

#endif
