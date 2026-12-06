// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_LOGIC_PRINTERS_HPP
#define LCOS_LOGIC_PRINTERS_HPP

#include <string>
#include <vector>

namespace lcos {

struct PrinterRecord {
  std::string name;
  std::string detail;
  int ipp_state = 0;
  std::string reasons;
  bool is_default = false;
  bool paused = false;
};

struct PrintJob {
  int id = 0;
  std::string printer;
  std::string title;
  std::string user;
  int state = 0;
};

struct PrinterSnapshot {
  bool available = false;
  std::string error;
  std::vector<PrinterRecord> printers;
  std::vector<PrintJob> jobs;
};

// A device CUPS-Get-Devices found, or one typed in by hand.
struct PrinterDevice {
  std::string uri;
  std::string info;
  std::string make_model;
  std::string device_class;  // direct, network, serial, file
  std::string device_id;     // IEEE 1284 device id
  std::string location;
};

// One entry from CUPS-Get-PPDs.
struct PrinterDriver {
  std::string name;  // ppd-name, for CUPS-Add-Modify-Printer
  std::string make;
  std::string make_model;
};

constexpr const char* kDriverless = "everywhere";

struct NewPrinter {
  std::string name;
  std::string uri;
  std::string driver = kDriverless;  // "everywhere" or a ppd-name
  std::string info;
  std::string location;
  bool set_default = false;
  bool shared = false;  // printer-is-shared: off unless the user ticks it
};

// Defaults CUPS applies to new jobs on one queue.
struct PrinterOptions {
  std::string media;
  std::string sides;
  std::string color_mode;
  int quality = 0;  // IPP print-quality: 3 draft, 4 normal, 5 high, 0 unknown
  std::vector<std::string> media_supported;
  std::vector<std::string> sides_supported;
  std::vector<std::string> color_supported;
  std::vector<int> quality_supported;
  bool is_default = false;
};

// A CUPS queue name from free text: letters, digits, '-' and '_' kept,
// spaces and others become '_', at most 127 bytes. Never empty.
std::string printer_queue_name(const std::string& text);
// Empty when CUPS will accept the name.
std::string printer_queue_error(const std::string& name);
// "Office" -> "Office_2" when Office is taken.
std::string printer_unique_queue_name(const std::string& name, const std::vector<std::string>& taken);
// "1 printer found." / "3 printers found."
std::string printer_found_text(std::size_t count);
// "B%C3%BCro_Laser" -> "Büro_Laser" (job-printer-uri paths are encoded).
std::string printer_name_decode(const std::string& text);
// The row title: the description people typed, or the queue name.
std::string printer_display_name(const std::string& name, const std::string& info);
// Empty when the device URI looks usable (scheme://rest or scheme:/rest).
std::string printer_uri_error(const std::string& uri);
// IPP Everywhere needs an IPP connection: ipp, ipps, http, https, or a
// DNS-SD address that resolves to IPP.
bool printer_uri_driverless(const std::string& uri);
// Network devices first, then by name. Drops CUPS's bare scheme entries
// ("socket", "ipp") that only say a backend exists.
std::vector<PrinterDevice> sort_printer_devices(const std::vector<PrinterDevice>& devices);
std::string printer_device_label(const PrinterDevice& device);
// Drivers for one make, by model. An empty make returns all.
std::vector<PrinterDriver> drivers_for_make(const std::vector<PrinterDriver>& drivers, const std::string& make);
std::vector<std::string> driver_makes(const std::vector<PrinterDriver>& drivers);
// The make in an IEEE 1284 id (MFG: or MANUFACTURER:) or the first word of a model.
std::string printer_make_guess(const PrinterDevice& device);
std::string media_label(const std::string& pwg);
std::string sides_label(const std::string& sides);
std::string color_mode_label(const std::string& mode);
std::string quality_label(int quality);

// IPP printer-state-reasons contains "paused" when the queue is paused.
bool printer_reasons_paused(const std::string& reasons);
std::string printer_status_line(const PrinterRecord& printer);
std::string job_state_line(int ipp_job_state);

}  // namespace lcos

#endif
