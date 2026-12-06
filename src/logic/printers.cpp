// SPDX-License-Identifier: GPL-3.0-or-later

#include "logic/printers.hpp"

#include <glib.h>
#include <glib/gi18n.h>

#include <algorithm>
#include <cctype>
#include <set>

namespace lcos {
namespace {

std::string lower_copy(const std::string& text) {
  std::string out = text;
  for (char& character : out) {
    character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
  }
  return out;
}

}  // namespace

bool printer_reasons_paused(const std::string& reasons) {
  return lower_copy(reasons).find("paused") != std::string::npos;
}

std::string printer_status_line(const PrinterRecord& printer) {
  std::string text;
  if (printer.paused || printer_reasons_paused(printer.reasons)) {
    text = "Paused";
  } else if (printer.ipp_state == 4) {
    text = "Printing";
  } else if (printer.ipp_state == 5) {
    text = "Stopped";
  } else if (printer.ipp_state == 3) {
    text = "Idle";
  } else {
    text = "Unknown";
  }
  if (printer.is_default) {
    text += " · Default";
  }
  return text;
}

std::string job_state_line(int ipp_job_state) {
  switch (ipp_job_state) {
    case 3:
      return "Pending";
    case 4:
      return "Held";
    case 5:
      return "Printing";
    case 6:
      return "Stopped";
    case 7:
      return "Canceled";
    case 8:
      return "Aborted";
    case 9:
      return "Completed";
    default:
      return "Unknown";
  }
}


std::string printer_queue_name(const std::string& text) {
  std::string name;
  bool last_underscore = false;
  for (char character : text) {
    const unsigned char value = static_cast<unsigned char>(character);
    if (std::isalnum(value) || character == '-' || character == '_') {
      name.push_back(character);
      last_underscore = character == '_';
    } else if (!last_underscore && !name.empty()) {
      name.push_back('_');
      last_underscore = true;
    }
    if (name.size() >= 127) {
      break;
    }
  }
  while (!name.empty() && name.back() == '_') {
    name.pop_back();
  }
  return name.empty() ? "Printer" : name;
}

std::string printer_queue_error(const std::string& name) {
  if (name.empty()) {
    return "Enter a name for the printer.";
  }
  if (name.size() > 127) {
    return "A printer name can be at most 127 characters.";
  }
  for (char character : name) {
    const unsigned char value = static_cast<unsigned char>(character);
    if (value <= ' ' || value == 127 || character == '/' || character == '#' || character == '\\' ||
        character == '?' || character == '\'' || character == '"' || character == '@') {
      return "A printer name cannot contain spaces, slashes, quotes, #, ?, or @.";
    }
  }
  return {};
}

std::string printer_unique_queue_name(const std::string& name, const std::vector<std::string>& taken) {
  const auto used = [&](const std::string& candidate) {
    for (const auto& item : taken) {
      if (g_ascii_strcasecmp(item.c_str(), candidate.c_str()) == 0) {
        return true;
      }
    }
    return false;
  };
  if (!used(name)) {
    return name;
  }
  for (int index = 2; index < 1000; ++index) {
    const std::string candidate = name + "_" + std::to_string(index);
    if (!used(candidate)) {
      return candidate;
    }
  }
  return name;
}

std::string printer_found_text(std::size_t count) {
  gchar* text = g_strdup_printf(ngettext("%lu printer found.", "%lu printers found.", static_cast<unsigned long>(count)),
                                static_cast<unsigned long>(count));
  std::string out = text;
  g_free(text);
  return out;
}

std::string printer_name_decode(const std::string& text) {
  std::string out;
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size() && g_ascii_isxdigit(text[i + 1]) && g_ascii_isxdigit(text[i + 2])) {
      out.push_back(static_cast<char>(g_ascii_xdigit_value(text[i + 1]) * 16 + g_ascii_xdigit_value(text[i + 2])));
      i += 2;
    } else {
      out.push_back(text[i]);
    }
  }
  return g_utf8_validate(out.c_str(), static_cast<gssize>(out.size()), nullptr) ? out : text;
}

std::string printer_display_name(const std::string& name, const std::string& info) {
  static const char* const kStates[] = {"Ready", "Idle", "Paused", "Printing", "Stopped", "Unknown"};
  for (const char* word : kStates) {
    if (info == word) {
      return name;
    }
  }
  return info.empty() ? name : info;
}

std::string printer_uri_error(const std::string& uri) {
  if (uri.empty()) {
    return "Choose a printer, or enter its address.";
  }
  const auto colon = uri.find(':');
  if (colon == std::string::npos || colon == 0 || colon + 1 >= uri.size()) {
    return "Enter an address such as ipp://printer.local/ipp/print or socket://192.168.1.50.";
  }
  for (std::size_t index = 0; index < colon; ++index) {
    const unsigned char value = static_cast<unsigned char>(uri[index]);
    if (!std::isalnum(value) && uri[index] != '+' && uri[index] != '-' && uri[index] != '.') {
      return "The address must start with a scheme such as ipp:// or socket://.";
    }
  }
  if (uri[colon + 1] != '/') {
    return "Enter an address such as ipp://printer.local/ipp/print or socket://192.168.1.50.";
  }
  for (char character : uri) {
    if (static_cast<unsigned char>(character) <= ' ') {
      return "A printer address cannot contain spaces.";
    }
  }
  return {};
}

bool printer_uri_driverless(const std::string& uri) {
  const std::string text = lower_copy(uri);
  const char* schemes[] = {"ipp://", "ipps://", "http://", "https://"};
  for (const char* scheme : schemes) {
    if (text.rfind(scheme, 0) == 0) {
      return true;
    }
  }
  return text.rfind("dnssd://", 0) == 0 && (text.find("._ipp.") != std::string::npos ||
                                           text.find("._ipps.") != std::string::npos ||
                                           text.find("%2c_ipp") != std::string::npos);
}

std::vector<PrinterDevice> sort_printer_devices(const std::vector<PrinterDevice>& devices) {
  std::vector<PrinterDevice> kept;
  std::set<std::string> seen;
  for (const auto& device : devices) {
    if (device.uri.find(':') == std::string::npos) {
      continue;
    }
    // The Braille embosser driver and bare serial ports are not printers
    // someone is looking for (TEST-PASS L29).
    if (device.uri.rfind("cups-brf:", 0) == 0 || device.uri.rfind("serial:", 0) == 0) {
      continue;
    }
    if (!seen.insert(device.uri).second) {
      continue;
    }
    kept.push_back(device);
  }
  std::stable_sort(kept.begin(), kept.end(), [](const PrinterDevice& a, const PrinterDevice& b) {
    const bool an = a.device_class == "network";
    const bool bn = b.device_class == "network";
    if (an != bn) {
      return an;
    }
    return printer_device_label(a) < printer_device_label(b);
  });
  return kept;
}

std::string printer_device_label(const PrinterDevice& device) {
  std::string label = device.info;
  if (label.empty() || label == "Unknown") {
    label = device.make_model;
  }
  if (label.empty() || label == "Unknown") {
    label = device.uri;
  }
  return label;
}

std::vector<PrinterDriver> drivers_for_make(const std::vector<PrinterDriver>& drivers, const std::string& make) {
  std::vector<PrinterDriver> out;
  const std::string wanted = lower_copy(make);
  for (const auto& driver : drivers) {
    if (wanted.empty() || lower_copy(driver.make) == wanted) {
      out.push_back(driver);
    }
  }
  std::stable_sort(out.begin(), out.end(), [](const PrinterDriver& a, const PrinterDriver& b) {
    return lower_copy(a.make_model) < lower_copy(b.make_model);
  });
  return out;
}

std::vector<std::string> driver_makes(const std::vector<PrinterDriver>& drivers) {
  std::set<std::string> lowered;
  std::vector<std::string> makes;
  for (const auto& driver : drivers) {
    if (!driver.make.empty() && lowered.insert(lower_copy(driver.make)).second) {
      makes.push_back(driver.make);
    }
  }
  std::sort(makes.begin(), makes.end(),
            [](const std::string& a, const std::string& b) { return lower_copy(a) < lower_copy(b); });
  return makes;
}

std::string printer_make_guess(const PrinterDevice& device) {
  const std::string id = device.device_id;
  const char* keys[] = {"MFG:", "MANUFACTURER:"};
  for (const char* key : keys) {
    const auto at = lower_copy(id).find(lower_copy(key));
    if (at != std::string::npos) {
      const auto begin = at + std::string(key).size();
      const auto end = id.find(';', begin);
      return id.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
    }
  }
  const std::string model = device.make_model.empty() ? device.info : device.make_model;
  const auto space = model.find(' ');
  const std::string first = model.substr(0, space);
  if (first.empty() || first == "Unknown") {
    return {};
  }
  return first;
}

std::string media_label(const std::string& pwg) {
  struct Known {
    const char* key;
    const char* label;
  };
  const Known known[] = {{"na_letter_8.5x11in", "US Letter"},     {"na_legal_8.5x14in", "US Legal"},
                         {"iso_a4_210x297mm", "A4"},              {"iso_a5_148x210mm", "A5"},
                         {"iso_a3_297x420mm", "A3"},              {"na_ledger_11x17in", "Tabloid (11 × 17 in)"},
                         {"na_executive_7.25x10.5in", "Executive"}, {"na_index-4x6_4x6in", "4 × 6 in"},
                         {"na_number-10_4.125x9.5in", "Envelope #10"}, {"iso_dl_110x220mm", "Envelope DL"},
                         {"jis_b5_182x257mm", "JIS B5"}};
  for (const auto& item : known) {
    if (pwg == item.key) {
      return item.label;
    }
  }
  // class_name_size: show the name and the size.
  const auto first = pwg.find('_');
  const auto last = pwg.rfind('_');
  if (first != std::string::npos && last != std::string::npos && last > first) {
    std::string name = pwg.substr(first + 1, last - first - 1);
    std::replace(name.begin(), name.end(), '-', ' ');
    if (!name.empty()) {
      name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    }
    return name + " (" + pwg.substr(last + 1) + ")";
  }
  return pwg;
}

std::string sides_label(const std::string& sides) {
  if (sides == "one-sided") {
    return "Off (one-sided)";
  }
  if (sides == "two-sided-long-edge") {
    return "Long edge (portrait)";
  }
  if (sides == "two-sided-short-edge") {
    return "Short edge (landscape)";
  }
  return sides;
}

std::string color_mode_label(const std::string& mode) {
  if (mode == "color") {
    return "Color";
  }
  if (mode == "monochrome") {
    return "Black and white";
  }
  if (mode == "auto") {
    return "Automatic";
  }
  if (mode == "bi-level") {
    return "Black and white, no gray";
  }
  if (mode == "auto-monochrome") {
    return "Automatic black and white";
  }
  if (mode == "process-monochrome") {
    return "Process black and white";
  }
  return mode;
}

std::string quality_label(int quality) {
  switch (quality) {
    case 3:
      return "Draft";
    case 4:
      return "Normal";
    case 5:
      return "High";
    default:
      return "Printer default";
  }
}

}  // namespace lcos
