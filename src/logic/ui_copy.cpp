// SPDX-License-Identifier: GPL-3.0-or-later

#include "logic/ui_copy.hpp"

#include <algorithm>
#include <cctype>

namespace lcos {
namespace {

std::string band(int frequency) {
  if (frequency >= 5925) {
    return "6 GHz";
  }
  if (frequency >= 4900) {
    return "5 GHz";
  }
  if (frequency > 0) {
    return "2.4 GHz";
  }
  return {};
}

std::string join_dot(const std::string& a, const std::string& b) {
  if (a.empty()) {
    return b;
  }
  if (b.empty()) {
    return a;
  }
  return a + " · " + b;
}

bool printer_paused(const PrinterRecord& printer) {
  return printer.paused || printer_status_line(printer).rfind("Paused", 0) == 0;
}

}  // namespace

bool operator==(const Pill& a, const Pill& b) { return a.text == b.text && a.tone == b.tone; }

std::string wifi_row_summary(const WifiNetwork& network) {
  std::string first;
  if (network.active) {
    first = "Connected";
  } else if (!network.saved_uuid.empty()) {
    first = "Saved";
  } else if (network.security == WifiSecurity::Open || network.security == WifiSecurity::Owe) {
    first = "Open network";
  } else if (network.security == WifiSecurity::Enterprise) {
    first = "Sign-in required";
  } else {
    first = "Password required";
  }
  return join_dot(first, band(network.frequency));
}

std::string wifi_row_tooltip(const WifiNetwork& network) {
  std::string text = wifi_security_label(network.security);
  text += " · signal " + std::to_string(std::clamp(network.strength, 0, 100)) + "%";
  return join_dot(text, band(network.frequency));
}

std::vector<Pill> wifi_pills(const WifiNetwork& network) {
  if (network.active) {
    return {{"Connected", PillTone::On}};
  }
  return {};
}

std::string link_kind_label(const NetLink& link) { return link.kind == "wifi" ? "Wi-Fi" : "Wired"; }

std::string link_title(const NetLink& link) {
  if (link.state == 100 && !link.detail.empty()) {
    return link.detail;
  }
  // The row already says "Wired" or "Wi-Fi"; the pill says the rest
  // (TEST-PASS L16).
  return {};
}

Pill link_pill(const NetLink& link) {
  const std::string line = link_status_text(link);
  const auto colon = line.find(": ");
  std::string state = colon == std::string::npos ? line : line.substr(colon + 2);
  const auto dash = state.find(" — ");
  if (dash != std::string::npos) {
    state = state.substr(0, dash);
  }
  if (link.state == 100) {
    return {state, PillTone::On};
  }
  if (link.state >= 40 && link.state < 100) {
    return {state, PillTone::Busy};
  }
  return {state, PillTone::Neutral};
}

std::string connection_row_summary(const NetConnection& connection) {
  return join_dot(connection_type_label(connection.type),
                  connection.autoconnect ? "Joins automatically" : "Joins when you choose");
}

std::vector<Pill> connection_pills(const NetConnection& connection) {
  if (connection.active) {
    return {{"Connected", PillTone::On}};
  }
  return {};
}

std::vector<Pill> printer_pills(const PrinterRecord& printer) {
  std::vector<Pill> pills;
  if (printer.is_default) {
    pills.push_back({"Default", PillTone::Neutral});
  }
  if (printer_paused(printer)) {
    pills.push_back({"Paused", PillTone::Paused});
  } else if (printer.ipp_state == 4) {
    pills.push_back({"Printing", PillTone::Busy});
  } else if (printer.ipp_state == 5) {
    pills.push_back({"Stopped", PillTone::Paused});
  } else if (printer.ipp_state == 3) {
    pills.push_back({"Ready", PillTone::Neutral});
  } else {
    pills.push_back({"Unknown", PillTone::Neutral});
  }
  return pills;
}

std::string printer_row_tooltip(const PrinterRecord& printer) {
  std::string text = "Queue " + printer.name;
  if (!printer.detail.empty()) {
    text += " · " + printer.detail;
  }
  if (!printer.reasons.empty() && printer.reasons != "none") {
    text += " · " + printer.reasons;
  }
  return text;
}

std::string printer_row_detail(const PrinterRecord& printer) {
  static const char* const kRepeats[] = {"Ready", "Idle", "Paused", "Printing", "Stopped", "Unknown"};
  for (const char* word : kRepeats) {
    if (printer.detail == word) {
      return {};
    }
  }
  return printer.detail;
}

Pill job_pill(const PrintJob& job) {
  const std::string state = job_state_line(job.state);
  if (job.state == 5) {
    return {state, PillTone::Busy};
  }
  if (job.state == 4 || job.state == 6) {
    return {state, PillTone::Paused};
  }
  return {state, PillTone::Neutral};
}

std::string job_row_summary(const PrintJob& job) {
  std::string text = job.printer.empty() ? std::string() : "On " + job.printer;
  return join_dot(text, job.user);
}

bool job_can_cancel(const PrintJob& job) { return job.state >= 3 && job.state <= 6; }

std::vector<Pill> bluetooth_pills(const BtDevice& device) {
  std::vector<Pill> pills;
  if (device.connected) {
    pills.push_back({"Connected", PillTone::On});
  } else if (device.paired) {
    pills.push_back({"Paired", PillTone::Neutral});
  }
  if (device.trusted) {
    pills.push_back({"Trusted", PillTone::Neutral});
  }
  return pills;
}

// Every row has a second line, so paired and unpaired rows are the same
// height: the kind of device, after "Not paired" when it is not.
std::string bluetooth_row_summary(const BtDevice& device) {
  const std::string kind = bluetooth_device_kind(device.icon);
  if (!device.paired && !device.connected) {
    return "Not paired · " + kind;
  }
  return kind;
}

std::string bluetooth_row_tooltip(const BtDevice& device) {
  std::string text = bluetooth_device_status(device);
  return text;
}

std::string bluetooth_code_display(const std::string& code) {
  if (code.size() == 6 && std::all_of(code.begin(), code.end(), [](char c) { return c >= '0' && c <= '9'; })) {
    return code.substr(0, 3) + " " + code.substr(3);
  }
  return code;
}

std::string minutes_text(int minutes, const char* zero_word) {
  if (minutes <= 0) {
    return zero_word;
  }
  if (minutes == 1) {
    return "1 minute";
  }
  return std::to_string(minutes) + " minutes";
}

bool parse_minutes_text(const std::string& text, const char* zero_word, int* minutes) {
  std::string lower;
  for (char c : text) {
    lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  }
  const auto first = lower.find_first_not_of(' ');
  const auto last = lower.find_last_not_of(' ');
  if (first == std::string::npos) {
    return false;
  }
  lower = lower.substr(first, last - first + 1);
  std::string zero;
  for (const char* p = zero_word; *p != '\0'; ++p) {
    zero.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
  }
  if (lower == zero) {
    *minutes = 0;
    return true;
  }
  std::size_t digits = 0;
  while (digits < lower.size() && std::isdigit(static_cast<unsigned char>(lower[digits]))) {
    ++digits;
  }
  if (digits == 0 || digits > 4) {
    return false;
  }
  std::string rest = lower.substr(digits);
  const auto start = rest.find_first_not_of(' ');
  rest = start == std::string::npos ? std::string() : rest.substr(start);
  if (!rest.empty() && rest != "min" && rest != "mins" && rest != "minute" && rest != "minutes") {
    return false;
  }
  *minutes = std::stoi(lower.substr(0, digits));
  return true;
}

bool page_is_live(const std::string& page_id) {
  // Date and Time and Language apply through their own Set buttons at
  // once, so they are live pages too (TEST-PASS L44).
  // Terminal writes Lunduke Terminal's settings.ini as each control changes.
  return page_id == "network" || page_id == "printers" || page_id == "bluetooth" || page_id == "sound" ||
         page_id == "date-time" || page_id == "language" || page_id == "terminal";
}

std::string live_page_status(const std::string& page_id) {
  if (page_id == "terminal") {
    return "Saved as you go. New Terminal windows use these settings.";
  }
  return {};
}

// Live pages always show Close (TEST-PASS M1): their own pending edits use
// the bar's Revert and Apply, and Close asks about anything still unsaved.
// Overview shows Close until something is pending elsewhere.
bool footer_close_only(int pending_changes, const std::string& page_id) {
  if (page_is_live(page_id)) {
    return true;
  }
  return pending_changes <= 0 && page_id == "overview";
}

namespace {
std::string fold_section(const std::string& text) {
  std::string out;
  for (unsigned char c : text) {
    if (std::isalnum(c) != 0) {
      out.push_back(static_cast<char>(std::tolower(c)));
    }
  }
  return out;
}
}  // namespace

bool section_title_matches(const std::string& title, const std::string& section) {
  const std::string want = fold_section(section);
  const std::string have = fold_section(title);
  return !want.empty() && have.compare(0, want.size(), want) == 0;
}

}  // namespace lcos
