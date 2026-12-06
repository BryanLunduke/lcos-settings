// SPDX-License-Identifier: GPL-3.0-or-later
// LCOS 1.1 polish pass: plain-English row text, status pills, the Close
// footer on live pages, and minutes written as words.

#include "logic/ui_copy.hpp"
#include "logic/window_fit.hpp"

#include <iostream>
#include <string>
#include <vector>

namespace {

int failures = 0;

void expect(bool condition, const char* file, int line, const char* text) {
  if (!condition) {
    std::cerr << file << ":" << line << "  " << text << "\n";
    ++failures;
  }
}

#define EXPECT(cond) expect((cond), __FILE__, __LINE__, #cond)

bool mentions(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

void test_wifi_copy() {
  lcos::WifiNetwork open;
  open.ssid = "Lunduke Journal Guest";
  open.frequency = 2437;
  open.strength = 64;
  open.security = lcos::WifiSecurity::Open;
  EXPECT(lcos::wifi_row_summary(open) == "Open network · 2.4 GHz");
  EXPECT(lcos::wifi_pills(open).empty());

  lcos::WifiNetwork campus = open;
  campus.frequency = 5180;
  campus.strength = 58;
  campus.security = lcos::WifiSecurity::Enterprise;
  EXPECT(lcos::wifi_row_summary(campus) == "Sign-in required · 5 GHz");
  // The suite name and the signal move to the tooltip.
  EXPECT(!mentions(lcos::wifi_row_summary(campus), "WPA"));
  EXPECT(!mentions(lcos::wifi_row_summary(campus), "%"));
  EXPECT(mentions(lcos::wifi_row_tooltip(campus), "Enterprise"));
  EXPECT(mentions(lcos::wifi_row_tooltip(campus), "58%"));

  lcos::WifiNetwork home = open;
  home.frequency = 5975;
  home.security = lcos::WifiSecurity::Wpa3Sae;
  EXPECT(lcos::wifi_row_summary(home) == "Password required · 6 GHz");
  home.saved_uuid = "uuid-home";
  EXPECT(lcos::wifi_row_summary(home) == "Saved · 6 GHz");

  lcos::WifiNetwork active = home;
  active.active = true;
  active.frequency = 5200;
  EXPECT(lcos::wifi_row_summary(active) == "Connected · 5 GHz");
  const auto pills = lcos::wifi_pills(active);
  EXPECT(pills.size() == 1 && pills[0].text == "Connected" && pills[0].tone == lcos::PillTone::On);

  lcos::WifiNetwork unknown;
  unknown.security = lcos::WifiSecurity::Owe;
  EXPECT(lcos::wifi_row_summary(unknown) == "Open network");
}

void test_link_copy() {
  lcos::NetLink wired;
  wired.kind = "ethernet";
  wired.iface = "enp0s3";
  wired.state = 100;
  wired.detail = "Office";
  EXPECT(lcos::link_title(wired) == "Office");
  EXPECT(lcos::link_kind_label(wired) == "Wired");
  EXPECT(lcos::link_pill(wired).text == "Connected");
  EXPECT(lcos::link_pill(wired).tone == lcos::PillTone::On);
  // No interface name or detail in the pill.
  EXPECT(!mentions(lcos::link_pill(wired).text, "enp0s3"));
  wired.state = 30;
  EXPECT(lcos::link_title(wired).empty());
  EXPECT(lcos::link_pill(wired).text == "Disconnected");
  EXPECT(lcos::link_pill(wired).tone == lcos::PillTone::Neutral);
  wired.state = 50;
  EXPECT(lcos::link_pill(wired).tone == lcos::PillTone::Busy);

  lcos::NetConnection saved;
  saved.name = "LCOS";
  saved.type = "802-11-wireless";
  saved.autoconnect = true;
  EXPECT(lcos::connection_row_summary(saved) == "Wi-Fi · Joins automatically");
  EXPECT(lcos::connection_pills(saved).empty());
  saved.autoconnect = false;
  saved.active = true;
  EXPECT(lcos::connection_row_summary(saved) == "Wi-Fi · Joins when you choose");
  EXPECT(lcos::connection_pills(saved).size() == 1);
}

void test_printer_copy() {
  lcos::PrinterRecord office;
  office.name = "Office";
  office.detail = "Ready";
  office.ipp_state = 3;
  office.is_default = true;
  auto pills = lcos::printer_pills(office);
  EXPECT(pills.size() == 2);
  EXPECT(pills.size() == 2 && pills[0].text == "Default" && pills[1].text == "Ready");
  // A description that only repeats a pill is not shown again.
  EXPECT(lcos::printer_row_detail(office).empty());
  office.detail = "Brother HL-L2350DW";
  EXPECT(lcos::printer_row_detail(office) == "Brother HL-L2350DW");
  EXPECT(mentions(lcos::printer_row_tooltip(office), "Queue Office"));

  lcos::PrinterRecord label;
  label.name = "Label";
  label.ipp_state = 5;
  label.paused = true;
  label.reasons = "paused";
  pills = lcos::printer_pills(label);
  EXPECT(pills.size() == 1 && pills[0].text == "Paused" && pills[0].tone == lcos::PillTone::Paused);

  lcos::PrinterRecord busy;
  busy.ipp_state = 4;
  pills = lcos::printer_pills(busy);
  EXPECT(pills.size() == 1 && pills[0].text == "Printing" && pills[0].tone == lcos::PillTone::Busy);
  busy.ipp_state = 5;
  EXPECT(lcos::printer_pills(busy)[0].text == "Stopped");

  lcos::PrintJob job;
  job.id = 12;
  job.printer = "Office";
  job.title = "Notes";
  job.user = "lcos";
  job.state = 5;
  EXPECT(lcos::job_pill(job).tone == lcos::PillTone::Busy);
  EXPECT(lcos::job_row_summary(job) == "On Office · lcos");
  EXPECT(lcos::job_can_cancel(job));
  job.state = 9;
  EXPECT(!lcos::job_can_cancel(job));
  job.state = 4;
  EXPECT(lcos::job_pill(job).tone == lcos::PillTone::Paused);
}

void test_bluetooth_copy() {
  lcos::BtDevice phone;
  phone.name = "Pocket Phone";
  phone.address = "AA:BB:CC:DD:EE:01";
  phone.paired = true;
  phone.connected = true;
  phone.trusted = true;
  auto pills = lcos::bluetooth_pills(phone);
  EXPECT(pills.size() == 2 && pills[0].text == "Connected" && pills[1].text == "Trusted");
  // The MAC is a tooltip, never the row text.
  EXPECT(!mentions(lcos::bluetooth_row_summary(phone), "AA:BB"));
  EXPECT(mentions(lcos::bluetooth_row_tooltip(phone), "AA:BB:CC:DD:EE:01"));
  phone.connected = false;
  phone.trusted = false;
  pills = lcos::bluetooth_pills(phone);
  EXPECT(pills.size() == 1 && pills[0].text == "Paired");
  phone.paired = false;
  EXPECT(lcos::bluetooth_pills(phone).empty());
  EXPECT(lcos::bluetooth_row_summary(phone) == "Not paired · Device");
  phone.icon = "phone";
  EXPECT(lcos::bluetooth_row_summary(phone) == "Not paired · Phone");
  phone.paired = true;
  EXPECT(lcos::bluetooth_row_summary(phone) == "Phone");
  phone.paired = false;
  EXPECT(lcos::bluetooth_code_display("004821") == "004 821");
  EXPECT(lcos::bluetooth_code_display("0000") == "0000");
  EXPECT(lcos::bluetooth_code_display("12a456") == "12a456");
}

void test_minutes_words() {
  EXPECT(lcos::minutes_text(0, "Never") == "Never");
  EXPECT(lcos::minutes_text(0, "At once") == "At once");
  EXPECT(lcos::minutes_text(1, "Never") == "1 minute");
  EXPECT(lcos::minutes_text(15, "Never") == "15 minutes");
  int value = -1;
  EXPECT(lcos::parse_minutes_text("Never", "Never", &value) && value == 0);
  EXPECT(lcos::parse_minutes_text(" never ", "Never", &value) && value == 0);
  EXPECT(lcos::parse_minutes_text("at once", "At once", &value) && value == 0);
  EXPECT(lcos::parse_minutes_text("15", "Never", &value) && value == 15);
  EXPECT(lcos::parse_minutes_text("15 minutes", "Never", &value) && value == 15);
  EXPECT(lcos::parse_minutes_text("1 minute", "Never", &value) && value == 1);
  EXPECT(lcos::parse_minutes_text("20 min", "Never", &value) && value == 20);
  EXPECT(!lcos::parse_minutes_text("soon", "Never", &value));
  EXPECT(!lcos::parse_minutes_text("", "Never", &value));
  EXPECT(!lcos::parse_minutes_text("5 hours", "Never", &value));
  // Round trip for every value the spin buttons allow.
  for (int minutes = 0; minutes <= 240; ++minutes) {
    int back = -1;
    EXPECT(lcos::parse_minutes_text(lcos::minutes_text(minutes, "Never"), "Never", &back) && back == minutes);
  }
}

void test_footer() {
  // Close only, with nothing pending, on Overview and the live pages.
  for (const char* page : {"network", "printers", "bluetooth", "sound"}) {
    EXPECT(lcos::footer_close_only(0, page));
    EXPECT(lcos::footer_close_only(1, page));  // M1: live pages keep Close
  }
  EXPECT(lcos::footer_close_only(0, "overview"));
  EXPECT(!lcos::footer_close_only(1, "overview"));
  EXPECT(lcos::footer_close_only(-1, "network"));
  // Pages whose edits wait for OK or Apply keep Cancel, Apply, and OK.
  for (const char* page : {"appearance", "display", "power", "keyboard", "users", ""}) {
    EXPECT(!lcos::footer_close_only(0, page));
  }
  EXPECT(lcos::page_is_live("sound"));
  EXPECT(!lcos::page_is_live("overview"));
  EXPECT(!lcos::page_is_live("power"));
  EXPECT(lcos::visit_status_text(0, false, true) == "Changes on this page take effect right away.");
  EXPECT(lcos::visit_status_text(0, true, false) == "Quick settings apply right away.");
  EXPECT(lcos::visit_status_text(0, false, false) == "No unsaved changes.");
  EXPECT(lcos::visit_status_text(1, false, true) == "●  1 unsaved change. Close asks whether to keep it.");
}

}  // namespace

int run_polish_logic_tests() {
  test_wifi_copy();
  test_link_copy();
  test_printer_copy();
  test_bluetooth_copy();
  test_minutes_words();
  test_footer();
  return failures;
}
