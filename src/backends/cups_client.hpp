// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_CUPS_CLIENT_HPP
#define LCOS_CUPS_CLIENT_HPP

#include "logic/printers.hpp"

#include <string>
#include <vector>

namespace lcos {

// CUPS over IPP. A missing cupsd is reported on the snapshot; calls do not throw.
class CupsClient {
 public:
  PrinterSnapshot snapshot(const std::string& jobs_for, bool sample) const;
  std::string set_default(const std::string& name);
  std::string set_paused(const std::string& name, bool paused);
  std::string print_test_page(const std::string& name);
  std::string remove_printer(const std::string& name);
  std::string cancel_job(const std::string& printer, int job_id);

  // CUPS-Get-Devices. Blocks for up to timeout seconds while the backends
  // look; call it from a worker thread. Safe to call from any thread.
  std::vector<PrinterDevice> devices(int timeout, std::string* error) const;
  // CUPS-Get-PPDs. Also blocks; call it from a worker thread.
  std::vector<PrinterDriver> drivers(std::string* error) const;
  // CUPS-Add-Modify-Printer for a new queue, enabled and accepting jobs.
  std::string add_printer(const NewPrinter& printer);
  std::string options(const std::string& name, PrinterOptions& out) const;
  // Saves media, sides, color mode, and quality as the queue's job defaults.
  std::string set_options(const std::string& name, const PrinterOptions& options);
};

}  // namespace lcos

#endif
