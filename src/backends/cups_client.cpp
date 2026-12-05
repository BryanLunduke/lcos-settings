// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/cups_client.hpp"

#include <cups/adminutil.h>
#include <cups/cups.h>
#include <cups/ipp.h>

#include <netinet/in.h>
#include <sys/socket.h>

#include "logic/sample.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <unistd.h>
#include <vector>

namespace lcos {
namespace {

const char* refuse_password(const char*, http_t*, const char*, const char*, void*) { return nullptr; }

http_t* connect_cups(std::string* error) {
  static bool password_set = false;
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
    const char* text = cupsLastErrorString();
    message = text != nullptr && text[0] != '\0' ? text : "CUPS refused that request.";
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
    const char* text = cupsLastErrorString();
    message = text != nullptr && text[0] != '\0' ? text : fallback;
  }
  return message;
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
  ipp_t* request = ippNewRequest(IPP_OP_CUPS_ADD_MODIFY_PRINTER);
  const std::string uri = printer_uri(name);
  ippAddString(request, IPP_TAG_OPERATION, IPP_TAG_URI, "printer-uri", nullptr, uri.c_str());
  ippAddString(request, IPP_TAG_OPERATION, IPP_TAG_NAME, "requesting-user-name", nullptr, cupsUser());
  if (!options.media.empty()) {
    ippAddString(request, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "media-default", nullptr, options.media.c_str());
  }
  if (!options.sides.empty()) {
    ippAddString(request, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "sides-default", nullptr, options.sides.c_str());
  }
  if (!options.color_mode.empty()) {
    ippAddString(request, IPP_TAG_PRINTER, IPP_TAG_KEYWORD, "print-color-mode-default", nullptr,
                 options.color_mode.c_str());
  }
  if (options.quality >= 3 && options.quality <= 5) {
    ippAddInteger(request, IPP_TAG_PRINTER, IPP_TAG_ENUM, "print-quality-default", options.quality);
  }
  ipp_t* response = cupsDoRequest(http, request, "/admin/");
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
      job.printer = jobs[index].dest != nullptr ? jobs[index].dest : jobs_for;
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
    const char* text = cupsLastErrorString();
    error = text != nullptr && text[0] != '\0' ? text : "CUPS did not accept the test page.";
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
