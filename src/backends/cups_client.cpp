// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/cups_client.hpp"

#include <cups/adminutil.h>
#include <cups/cups.h>
#include <cups/ipp.h>
#include <cups/ppd.h>

#include <netinet/in.h>
#include <sys/socket.h>

#include "logic/sample.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <unistd.h>
#include <vector>

namespace lcos {
namespace {

const char* refuse_password(const char*, http_t*, const char*, const char*, void*) { return nullptr; }

http_t* connect_cups(std::string* error) {
  // The password callback is per thread in libcups, so every thread that
  // talks to CUPS (the Add Printer search runs on a worker) sets its own
  // (CODE-REVIEW #22).
  thread_local bool password_set = false;
  if (!password_set) {
    cupsSetPasswordCB2(refuse_password, nullptr);
    password_set = true;
  }
  http_t* http = httpConnect2(cupsServer(), ippPort(), nullptr, AF_UNSPEC, cupsEncryption(), 1, 2000,
                              nullptr);
  if (http == nullptr) {
    if (error != nullptr) {
      *error = "CUPS is not running.";
    }
  }
  return http;
}

std::string printer_uri(const std::string& name) {
  char uri[HTTP_MAX_URI];
  httpAssembleURIf(HTTP_URI_CODING_ALL, uri, sizeof(uri), "ipp", nullptr, cupsServer(), ippPort(),
                   "/printers/%s", name.c_str());
  return uri;
}

// CUPS's own text for "not allowed" is "Forbidden"; say what it means.
std::string plain_cups_error(const char* text, const char* fallback) {
  const ipp_status_t status = cupsLastError();
  if (status == IPP_STATUS_ERROR_FORBIDDEN || status == IPP_STATUS_ERROR_NOT_AUTHORIZED ||
      status == IPP_STATUS_ERROR_NOT_AUTHENTICATED ||
      (text != nullptr && (std::strcmp(text, "Forbidden") == 0 || std::strcmp(text, "Unauthorized") == 0))) {
    return "Your account is not allowed to change printers. Ask an administrator to add you to the "
           "printer administrators (the lpadmin group).";
  }
  return text != nullptr && text[0] != '\0' ? text : fallback;
}

std::string ipp_admin(http_t* http, ipp_op_t op, const std::string& name, int job_id) {
  ipp_t* request = ippNewRequest(op);
  const std::string uri = printer_uri(name);
  ippAddString(request, IPP_TAG_OPERATION, IPP_TAG_URI, "printer-uri", nullptr, uri.c_str());
  ippAddString(request, IPP_TAG_OPERATION, IPP_TAG_NAME, "requesting-user-name", nullptr, cupsUser());
  if (job_id > 0) {
    ippAddInteger(request, IPP_TAG_OPERATION, IPP_TAG_INTEGER, "job-id", job_id);
  }
  const char* resource = op == IPP_OP_CANCEL_JOB ? "/jobs/" : "/admin/";
  ipp_t* response = cupsDoRequest(http, request, resource);
  const ipp_status_t status = cupsLastError();
  std::string message;
  if (response == nullptr || status >= IPP_STATUS_ERROR_BAD_REQUEST) {
    message = plain_cups_error(cupsLastErrorString(), "CUPS refused that request.");
  }
  if (response != nullptr) {
    ippDelete(response);
  }
  return message;
}

PrinterSnapshot sample_snapshot(const std::string& jobs_for) {
  PrinterSnapshot snapshot;
  snapshot.available = true;
  PrinterRecord office;
  office.name = "Office";
  office.detail = "Ready";
  office.ipp_state = 3;
  office.is_default = true;
  PrinterRecord label;
  label.name = "Label";
  label.detail = "Paused";
  label.ipp_state = 5;
  label.reasons = "paused";
  label.paused = true;
  snapshot.printers.push_back(office);
  snapshot.printers.push_back(label);
  if (jobs_for.empty() || jobs_for == "Office") {
    PrintJob job;
    job.id = 12;
    job.printer = "Office";
    job.title = "Notes";
    job.user = "lcos";
    job.state = 5;
    snapshot.jobs.push_back(job);
  }
  return snapshot;
}

std::string request_error(ipp_t* response, const char* fallback) {
  const ipp_status_t status = cupsLastError();
  std::string message;
  if (response == nullptr || status >= IPP_STATUS_ERROR_BAD_REQUEST) {
    message = plain_cups_error(cupsLastErrorString(), fallback);
  }
  return message;
}

// --- Printer defaults through the PPD (TEST-PASS H1) -----------------------
//
// A queue with a PPD (driverless queues get a generated one) takes its
// defaults from the PPD's *Default lines; that is what the GTK print dialog
// and LibreOffice read. Writing IPP "*-default" options as well leaves two
// conflicting defaults. So for PPD queues the choice is written into the
// PPD (as lpadmin -o PageSize=A4 does) and any stored *-default duplicate
// is removed; only options the PPD cannot express stay IPP defaults.

std::string ppd_choice(ppd_file_t* ppd, const char* keyword, std::initializer_list<const char*> wanted) {
  ppd_option_t* option = ppdFindOption(ppd, keyword);
  if (option == nullptr) {
    return {};
  }
  for (const char* choice : wanted) {
    if (ppdFindChoice(option, choice) != nullptr) {
      return choice;
    }
  }
  return {};
}

std::string ppd_page_size(ppd_file_t* ppd, const std::string& media) {
  if (const pwg_media_t* pwg = pwgMediaForPWG(media.c_str())) {
    if (pwg->ppd != nullptr && !ppd_choice(ppd, "PageSize", {pwg->ppd}).empty()) {
      return pwg->ppd;
    }
  }
  for (int index = 0; index < ppd->num_sizes; ++index) {
    const ppd_size_t& size = ppd->sizes[index];
    const pwg_media_t* pwg = pwgMediaForSize(PWG_FROM_POINTS(size.width), PWG_FROM_POINTS(size.length));
    if (pwg != nullptr && media == pwg->pwg && !ppd_choice(ppd, "PageSize", {size.name}).empty()) {
      return size.name;
    }
  }
  return {};
}

// PPD keyword -> new default choice.
std::map<std::string, std::string> ppd_defaults_for(ppd_file_t* ppd, const PrinterOptions& options,
                                                    std::vector<std::string>* ipp_only) {
  std::map<std::string, std::string> out;
  if (!options.media.empty()) {
    const std::string size = ppd_page_size(ppd, options.media);
    if (!size.empty()) {
      out["PageSize"] = size;
      if (ppdFindOption(ppd, "PageRegion") != nullptr) {
        out["PageRegion"] = size;
      }
      out["ImageableArea"] = size;
      out["PaperDimension"] = size;
    } else {
      ipp_only->push_back("media");
    }
  }
  if (!options.sides.empty()) {
    std::string choice;
    if (options.sides == "one-sided") {
      choice = ppd_choice(ppd, "Duplex", {"None"});
    } else if (options.sides == "two-sided-long-edge") {
      choice = ppd_choice(ppd, "Duplex", {"DuplexNoTumble"});
    } else if (options.sides == "two-sided-short-edge") {
      choice = ppd_choice(ppd, "Duplex", {"DuplexTumble"});
    }
    if (!choice.empty()) {
      out["Duplex"] = choice;
    } else if (ppdFindOption(ppd, "Duplex") != nullptr || options.sides != "one-sided") {
      ipp_only->push_back("sides");
    }
  }
  if (!options.color_mode.empty() && options.color_mode != "auto") {
    std::string choice;
    if (options.color_mode == "monochrome") {
      choice = ppd_choice(ppd, "ColorModel", {"Gray", "KGray", "Grayscale", "Mono", "Black"});
    } else if (options.color_mode == "color") {
      choice = ppd_choice(ppd, "ColorModel", {"RGB", "CMYK", "Color", "RGBW"});
    }
    if (!choice.empty()) {
      out["ColorModel"] = choice;
    } else {
      ipp_only->push_back("print-color-mode");
    }
  } else if (options.color_mode == "auto") {
    ipp_only->push_back("print-color-mode");
  }
  if (options.quality >= 3 && options.quality <= 5) {
    const char* names[] = {"Draft", "Normal", "High"};
    const std::string choice = ppd_choice(ppd, "cupsPrintQuality", {names[options.quality - 3]});
    if (!choice.empty()) {
      out["cupsPrintQuality"] = choice;
    } else {
      ipp_only->push_back("print-quality");
    }
  }
  return out;
}

// Rewrites the "*DefaultKeyword: choice" lines of a PPD.
std::string rewrite_ppd_defaults(const std::string& text, const std::map<std::string, std::string>& defaults) {
  std::istringstream in(text);
  std::ostringstream out;
  std::string line;
  while (std::getline(in, line)) {
    bool replaced = false;
    for (const auto& item : defaults) {
      const std::string key = "*Default" + item.first + ":";
      if (line.compare(0, key.size(), key) == 0) {
        out << key << " " << item.second << "\n";
        replaced = true;
        break;
      }
    }
    if (!replaced) {
      out << line << "\n";
    }
  }
  return out.str();
}

void device_found(const char* device_class, const char* device_id, const char* device_info,
                  const char* device_make_and_model, const char* device_uri, const char* device_location,
                  void* user) {
  auto* out = static_cast<std::vector<PrinterDevice>*>(user);
  PrinterDevice device;
  device.device_class = device_class != nullptr ? device_class : "";
  device.device_id = device_id != nullptr ? device_id : "";
  device.info = device_info != nullptr ? device_info : "";
  device.make_model = device_make_and_model != nullptr ? device_make_and_model : "";
  device.uri = device_uri != nullptr ? device_uri : "";
  device.location = device_location != nullptr ? device_location : "";
  out->push_back(std::move(device));
}

std::string attribute_text(ipp_t* response, const char* name) {
  ipp_attribute_t* attr = ippFindAttribute(response, name, IPP_TAG_ZERO);
  if (attr == nullptr) {
    return {};
  }
  const char* value = ippGetString(attr, 0, nullptr);
  return value != nullptr ? value : "";
}

std::vector<std::string> attribute_texts(ipp_t* response, const char* name) {
  std::vector<std::string> values;
  ipp_attribute_t* attr = ippFindAttribute(response, name, IPP_TAG_ZERO);
  for (int index = 0; attr != nullptr && index < ippGetCount(attr); ++index) {
    if (const char* value = ippGetString(attr, index, nullptr)) {
      values.emplace_back(value);
    }
  }
  return values;
}

PrinterOptions sample_options(const std::string& name) {
  PrinterOptions options;
  options.media = "na_letter_8.5x11in";
  options.sides = name == "Office" ? "two-sided-long-edge" : "one-sided";
  options.color_mode = "color";
  options.quality = 4;
  options.media_supported = {"na_letter_8.5x11in", "na_legal_8.5x14in", "iso_a4_210x297mm", "iso_a5_148x210mm"};
  options.sides_supported = {"one-sided", "two-sided-long-edge", "two-sided-short-edge"};
  options.color_supported = {"auto", "monochrome", "color"};
  options.quality_supported = {3, 4, 5};
  options.is_default = name == "Office";
  return options;
}

}  // namespace

std::vector<PrinterDevice> CupsClient::devices(int timeout, std::string* error) const {
  std::vector<PrinterDevice> found;
  if (settings_sample()) {
    found.push_back({"ipp://office-laser.local/ipp/print", "Office Laser (IPP Everywhere)",
                     "Brother HL-L2350DW", "network", "MFG:Brother;MDL:HL-L2350DW;", ""});
    found.push_back({"dnssd://Front%20Desk%20Inkjet._ipp._tcp.local/", "Front Desk Inkjet", "HP OfficeJet 8015",
                     "network", "MFG:HP;MDL:OfficeJet 8015;", "Lobby"});
    found.push_back({"usb://Lunduke/Label%20Writer?serial=0001", "Label Writer USB", "Lunduke Label Writer",
                     "direct", "MFG:Lunduke;MDL:Label Writer;", ""});
    return sort_printer_devices(found);
  }
  http_t* http = connect_cups(error);
  if (http == nullptr) {
    return found;
  }
  const ipp_status_t status = cupsGetDevices(http, timeout, CUPS_INCLUDE_ALL, CUPS_EXCLUDE_NONE, device_found,
                                             &found);
  if (status >= IPP_STATUS_ERROR_BAD_REQUEST && error != nullptr) {
    const char* text = cupsLastErrorString();
    *error = text != nullptr && text[0] != '\0' ? text : "CUPS could not look for printers.";
  }
  httpClose(http);
  return sort_printer_devices(found);
}

std::vector<PrinterDriver> CupsClient::drivers(std::string* error) const {
  std::vector<PrinterDriver> out;
  if (settings_sample()) {
    out.push_back({"drv:///sample.drv/generic.ppd", "Generic", "Generic PostScript Printer"});
    out.push_back({"drv:///sample.drv/laserjet.ppd", "HP", "HP LaserJet Series PCL 4/5"});
    out.push_back({"drv:///sample.drv/deskjet.ppd", "HP", "HP DeskJet Series"});
    out.push_back({"drv:///sample.drv/zebra.ppd", "Zebra", "Zebra ZPL Label Printer"});
    return out;
  }
  http_t* http = connect_cups(error);
  if (http == nullptr) {
    return out;
  }
  ipp_t* request = ippNewRequest(IPP_OP_CUPS_GET_PPDS);
  ippAddString(request, IPP_TAG_OPERATION, IPP_TAG_NAME, "requesting-user-name", nullptr, cupsUser());
  const char* wanted[] = {"ppd-name", "ppd-make", "ppd-make-and-model"};
  ippAddStrings(request, IPP_TAG_OPERATION, IPP_TAG_KEYWORD, "requested-attributes", 3, nullptr, wanted);
  ipp_t* response = cupsDoRequest(http, request, "/");
  const std::string failed = request_error(response, "CUPS did not list its drivers.");
  if (!failed.empty() && error != nullptr) {
    *error = failed;
  }
  if (response != nullptr) {
    PrinterDriver driver;
    bool any = false;
    for (ipp_attribute_t* attr = ippFirstAttribute(response); attr != nullptr;
         attr = ippNextAttribute(response)) {
      if (ippGetGroupTag(attr) != IPP_TAG_PRINTER) {
        if (any && !driver.name.empty()) {
          out.push_back(driver);
        }
        driver = PrinterDriver();
        any = false;
        continue;
      }
      const char* name = ippGetName(attr);
      const char* value = ippGetString(attr, 0, nullptr);
      if (name == nullptr || value == nullptr) {
        continue;
      }
      any = true;
      if (std::strcmp(name, "ppd-name") == 0) {
        driver.name = value;
      } else if (std::strcmp(name, "ppd-make") == 0) {
        driver.make = value;
      } else if (std::strcmp(name, "ppd-make-and-model") == 0) {
        driver.make_model = value;
      }
    }
    if (any && !driver.name.empty()) {
      out.push_back(driver);
    }
    ippDelete(response);
  }
  httpClose(http);
  return out;
}

std::string CupsClient::add_printer(const NewPrinter& printer) {
  std::string error = printer_queue_error(printer.name);
  if (error.empty()) {
    error = printer_uri_error(printer.uri);
  }
  if (error.empty() && printer.driver == kDriverless && !printer_uri_driverless(printer.uri)) {
    error = "Driverless printing needs an IPP address (ipp://, ipps://, or a DNS-SD IPP printer). "
            "Choose a driver for this printer.";
  }
  if (!error.empty() || settings_sample()) {
    return error;
  }
  http_t* http = connect_cups(&error);
  if (http == nullptr) {
    return error;
  }
  ipp_t* request = ippNewRequest(IPP_OP_CUPS_ADD_MODIFY_PRINTER);
  const std::string uri = printer_uri(printer.name);
  ippAddString(request, IPP_TAG_OPERATION, IPP_TAG_URI, "printer-uri", nullptr, uri.c_str());
  ippAddString(request, IPP_TAG_OPERATION, IPP_TAG_NAME, "requesting-user-name", nullptr, cupsUser());
  ippAddString(request, IPP_TAG_PRINTER, IPP_TAG_URI, "device-uri", nullptr, printer.uri.c_str());
  ippAddString(request, IPP_TAG_PRINTER, IPP_TAG_NAME, "ppd-name", nullptr, printer.driver.c_str());
  if (!printer.info.empty()) {
    ippAddString(request, IPP_TAG_PRINTER, IPP_TAG_TEXT, "printer-info", nullptr, printer.info.c_str());
  }
  if (!printer.location.empty()) {
    ippAddString(request, IPP_TAG_PRINTER, IPP_TAG_TEXT, "printer-location", nullptr, printer.location.c_str());
  }
  ippAddBoolean(request, IPP_TAG_PRINTER, "printer-is-accepting-jobs", 1);
  // New printers are not shared on the network unless asked (TEST-PASS M7).
  ippAddBoolean(request, IPP_TAG_PRINTER, "printer-is-shared", printer.shared ? 1 : 0);
  ippAddInteger(request, IPP_TAG_PRINTER, IPP_TAG_ENUM, "printer-state", IPP_PSTATE_IDLE);
  ipp_t* response = cupsDoRequest(http, request, "/admin/");
  error = request_error(response, "CUPS did not add that printer.");
  if (response != nullptr) {
    ippDelete(response);
  }
  if (error.empty() && printer.set_default) {
    error = ipp_admin(http, IPP_OP_CUPS_SET_DEFAULT, printer.name, 0);
  }
  httpClose(http);
  return error;
}

std::string CupsClient::options(const std::string& name, PrinterOptions& out) const {
  out = PrinterOptions();
  if (settings_sample()) {
    out = sample_options(name);
    return {};
  }
  std::string error;
  http_t* http = connect_cups(&error);
  if (http == nullptr) {
    return error;
  }
  ipp_t* request = ippNewRequest(IPP_OP_GET_PRINTER_ATTRIBUTES);
  const std::string uri = printer_uri(name);
  ippAddString(request, IPP_TAG_OPERATION, IPP_TAG_URI, "printer-uri", nullptr, uri.c_str());
  ippAddString(request, IPP_TAG_OPERATION, IPP_TAG_NAME, "requesting-user-name", nullptr, cupsUser());
  const char* wanted[] = {"media-default",      "media-supported",           "sides-default",
                          "sides-supported",    "print-color-mode-default",  "print-color-mode-supported",
                          "print-quality-default", "print-quality-supported"};
  ippAddStrings(request, IPP_TAG_OPERATION, IPP_TAG_KEYWORD, "requested-attributes",
                static_cast<int>(sizeof(wanted) / sizeof(wanted[0])), nullptr, wanted);
  ipp_t* response = cupsDoRequest(http, request, "/");
  error = request_error(response, "CUPS did not report that printer's options.");
  if (response != nullptr) {
    out.media = attribute_text(response, "media-default");
    out.media_supported = attribute_texts(response, "media-supported");
    out.sides = attribute_text(response, "sides-default");
    out.sides_supported = attribute_texts(response, "sides-supported");
    out.color_mode = attribute_text(response, "print-color-mode-default");
    out.color_supported = attribute_texts(response, "print-color-mode-supported");
    if (ipp_attribute_t* attr = ippFindAttribute(response, "print-quality-default", IPP_TAG_ENUM)) {
      out.quality = ippGetInteger(attr, 0);
    }
    if (ipp_attribute_t* attr = ippFindAttribute(response, "print-quality-supported", IPP_TAG_ENUM)) {
      for (int index = 0; index < ippGetCount(attr); ++index) {
        out.quality_supported.push_back(ippGetInteger(attr, index));
      }
    }
    ippDelete(response);
  }
  cups_dest_t* dest = cupsGetNamedDest(http, nullptr, nullptr);
  if (dest != nullptr) {
    out.is_default = dest->name != nullptr && name == dest->name;
    cupsFreeDests(1, dest);
  }
  httpClose(http);
  return error;
}

std::string CupsClient::set_options(const std::string& name, const PrinterOptions& options) {
  if (settings_sample()) {
    return {};
  }
  std::string error;
  http_t* http = connect_cups(&error);
  if (http == nullptr) {
    return error;
  }
  // Which options go to the PPD and which stay IPP defaults.
  std::vector<std::string> ipp_only = {"media", "sides", "print-color-mode", "print-quality"};
  std::string new_ppd;
  {
    char ppd_path[1024] = "";
    time_t modtime = 0;
    if (cupsGetPPD3(http, name.c_str(), &modtime, ppd_path, sizeof(ppd_path)) == HTTP_STATUS_OK) {
      if (ppd_file_t* ppd = ppdOpenFile(ppd_path)) {
        ipp_only.clear();
        const auto defaults = ppd_defaults_for(ppd, options, &ipp_only);
        ppdClose(ppd);
        std::ifstream in(ppd_path, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        new_ppd = rewrite_ppd_defaults(text.str(), defaults);
      }
      unlink(ppd_path);
    }
  }
  const auto in_ipp = [&](const char* option) {
    return std::find(ipp_only.begin(), ipp_only.end(), option) != ipp_only.end();
  };
  ipp_t* request = ippNewRequest(IPP_OP_CUPS_ADD_MODIFY_PRINTER);
  const std::string uri = printer_uri(name);
  ippAddString(request, IPP_TAG_OPERATION, IPP_TAG_URI, "printer-uri", nullptr, uri.c_str());
  ippAddString(request, IPP_TAG_OPERATION, IPP_TAG_NAME, "requesting-user-name", nullptr, cupsUser());
  const auto keyword = [&](const char* option, const std::string& value) {
    const std::string attr = std::string(option) + "-default";
    if (in_ipp(option)) {
      if (!value.empty()) {
        ippAddString(request, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, attr.c_str(), nullptr, value.c_str());
      }
    } else {
      // The PPD now holds it; drop the stored duplicate.
      ippAddOutOfBand(request, IPP_TAG_PRINTER, IPP_TAG_DELETEATTR, attr.c_str());
    }
  };
  keyword("media", options.media);
  keyword("sides", options.sides);
  keyword("print-color-mode", options.color_mode);
  // cupsd does not derive print-quality-default from the PPD, so the IPP
  // default is kept next to the PPD's cupsPrintQuality (no duplicate).
  if (options.quality >= 3 && options.quality <= 5) {
    ippAddInteger(request, IPP_TAG_PRINTER, IPP_TAG_ENUM, "print-quality-default", options.quality);
  }
  ipp_t* response = nullptr;
  if (!new_ppd.empty()) {
    char upload[] = "/tmp/lcos-ppd-XXXXXX";
    const int fd = mkstemp(upload);
    if (fd < 0 || write(fd, new_ppd.data(), new_ppd.size()) != static_cast<ssize_t>(new_ppd.size())) {
      if (fd >= 0) {
        close(fd);
        unlink(upload);
      }
      ippDelete(request);
      httpClose(http);
      return "Could not save the printer's settings file.";
    }
    close(fd);
    response = cupsDoFileRequest(http, request, "/admin/", upload);
    unlink(upload);
  } else {
    response = cupsDoRequest(http, request, "/admin/");
  }
  error = request_error(response, "CUPS did not save those options.");
  if (response != nullptr) {
    ippDelete(response);
  }
  httpClose(http);
  return error;
}

PrinterSnapshot CupsClient::snapshot(const std::string& jobs_for, bool sample) const {
  if (sample) {
    return sample_snapshot(jobs_for);
  }
  PrinterSnapshot snapshot;
  std::string error;
  http_t* http = connect_cups(&error);
  if (http == nullptr) {
    snapshot.error = error.empty() ? "CUPS is not running." : error;
    return snapshot;
  }
  cups_dest_t* dests = nullptr;
  const int count = cupsGetDests2(http, &dests);
  snapshot.available = true;
  for (int index = 0; index < count; ++index) {
    if (dests[index].instance != nullptr) {
      continue;
    }
    PrinterRecord printer;
    printer.name = dests[index].name != nullptr ? dests[index].name : "";
    printer.is_default = dests[index].is_default != 0;
    const char* info =
        cupsGetOption("printer-info", dests[index].num_options, dests[index].options);
    const char* state =
        cupsGetOption("printer-state", dests[index].num_options, dests[index].options);
    const char* reasons =
        cupsGetOption("printer-state-reasons", dests[index].num_options, dests[index].options);
    printer.detail = info != nullptr ? info : "";
    printer.reasons = reasons != nullptr ? reasons : "";
    if (state != nullptr) {
      printer.ipp_state = std::atoi(state);
    }
    printer.paused = printer_reasons_paused(printer.reasons);
    if (!printer.name.empty()) {
      snapshot.printers.push_back(std::move(printer));
    }
  }
  cupsFreeDests(count, dests);
  if (!jobs_for.empty()) {
    cups_job_t* jobs = nullptr;
    const int job_count = cupsGetJobs2(http, &jobs, jobs_for.c_str(), 0, CUPS_WHICHJOBS_ACTIVE);
    for (int index = 0; index < job_count; ++index) {
      PrintJob job;
      job.id = jobs[index].id;
      job.printer = printer_name_decode(jobs[index].dest != nullptr ? jobs[index].dest : jobs_for);
      job.title = jobs[index].title != nullptr ? jobs[index].title : "Print job";
      job.user = jobs[index].user != nullptr ? jobs[index].user : "";
      job.state = static_cast<int>(jobs[index].state);
      snapshot.jobs.push_back(std::move(job));
    }
    cupsFreeJobs(job_count, jobs);
  }
  httpClose(http);
  return snapshot;
}

std::string CupsClient::set_default(const std::string& name) {
  std::string error;
  http_t* http = connect_cups(&error);
  if (http == nullptr) {
    return error;
  }
  error = ipp_admin(http, IPP_OP_CUPS_SET_DEFAULT, name, 0);
  httpClose(http);
  return error;
}

std::string CupsClient::set_paused(const std::string& name, bool paused) {
  std::string error;
  http_t* http = connect_cups(&error);
  if (http == nullptr) {
    return error;
  }
  error = ipp_admin(http, paused ? IPP_OP_PAUSE_PRINTER : IPP_OP_RESUME_PRINTER, name, 0);
  httpClose(http);
  return error;
}

std::string CupsClient::print_test_page(const std::string& name) {
  std::string error;
  http_t* http = connect_cups(&error);
  if (http == nullptr) {
    return error;
  }
  // CUPS's own test page (alignment, colour, margins), as lp and
  // system-config-printer send it (CODE-REVIEW #23).
  struct TestPage {
    const char* path;
    const char* format;
  };
  for (const TestPage& page : {TestPage{"/usr/share/cups/data/testprint", "application/vnd.cups-banner"},
                               TestPage{"/usr/share/cups/data/default-testpage.pdf", "application/pdf"}}) {
    if (access(page.path, R_OK) != 0) {
      continue;
    }
    cups_option_t* opts = nullptr;
    int count = cupsAddOption("document-format", page.format, 0, &opts);
    const int job = cupsPrintFile2(http, name.c_str(), page.path, "Test Page", count, opts);
    cupsFreeOptions(count, opts);
    if (job == 0) {
      error = plain_cups_error(cupsLastErrorString(), "CUPS did not accept the test page.");
    }
    httpClose(http);
    return error;
  }
  char path[] = "/tmp/lcos-testpage-XXXXXX";
  const int fd = mkstemp(path);
  if (fd < 0) {
    httpClose(http);
    return "Could not write a test page.";
  }
  const char* body =
      "LCOS Command Center\n\nThis is a printer test page.\nIf you can read this, the queue accepted the job.\n";
  if (write(fd, body, std::strlen(body)) < 0) {
    close(fd);
    unlink(path);
    httpClose(http);
    return "Could not write a test page.";
  }
  close(fd);
  const int job = cupsPrintFile2(http, name.c_str(), path, "LCOS test page", 0, nullptr);
  unlink(path);
  if (job == 0) {
    error = plain_cups_error(cupsLastErrorString(), "CUPS did not accept the test page.");
  }
  httpClose(http);
  return error;
}

std::string CupsClient::remove_printer(const std::string& name) {
  std::string error;
  http_t* http = connect_cups(&error);
  if (http == nullptr) {
    return error;
  }
  error = ipp_admin(http, IPP_OP_CUPS_DELETE_PRINTER, name, 0);
  httpClose(http);
  return error;
}

std::string CupsClient::cancel_job(const std::string& printer, int job_id) {
  std::string error;
  http_t* http = connect_cups(&error);
  if (http == nullptr) {
    return error;
  }
  const ipp_status_t status = cupsCancelJob2(http, printer.c_str(), job_id, 0);
  if (status >= IPP_STATUS_ERROR_BAD_REQUEST) {
    const char* text = cupsLastErrorString();
    error = text != nullptr && text[0] != '\0' ? text : "CUPS did not cancel that job.";
  }
  httpClose(http);
  return error;
}

}  // namespace lcos
